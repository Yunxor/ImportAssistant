#include "ImportAssistantStandalone.h"

#include "Editor.h"
#include "Features/IModularFeatures.h"
#include "Interfaces/IMainFrameModule.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CommandLine.h"
#include "HAL/IConsoleManager.h"
#include "Settings/EditorLoadingSavingSettings.h"
#include "SImportAssistantWindow.h"
#include "Subsystems/AssetEditorSubsystem.h"

namespace ImportAssistant
{
FImportStandaloneHost::FImportStandaloneHost()
{
    if (auto* Restore = IConsoleManager::Get().FindConsoleVariable(TEXT("Mainframe.ShowRestoreAssetsPromptOnStartup")))
    {
        Restore->Set(0, ECVF_SetByCommandline);
    }
    auto* Settings = GetMutableDefault<UEditorLoadingSavingSettings>();
    Settings->bMonitorContentDirectories = false;
    Settings->bAutoSaveEnable = false;
    Settings->LoadLevelAtStartup = ELoadLevelAtStartup::None;
    Settings->RestoreOpenAssetTabsOnRestart = ERestoreOpenAssetTabsMethod::NeverRestore;
    GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->SetAutoRestoreAndDisableSavingOverride(false);
    StartupMap = FEditorDelegates::OnEditorLoadDefaultStartupMap.AddLambda([](FCanLoadMap& Result) { Result.SetFalse(); });
    IModularFeatures::Get().RegisterModularFeature(GetModularFeatureName(), this);
    FrameCreated = FModuleManager::LoadModuleChecked<IMainFrameModule>(TEXT("MainFrame")).OnMainFrameCreationFinished().AddRaw(
        this, &FImportStandaloneHost::OnMainFrameCreated);
}

FImportStandaloneHost::~FImportStandaloneHost()
{
    FEditorDelegates::OnEditorLoadDefaultStartupMap.Remove(StartupMap);
    if (auto* Module = FModuleManager::GetModulePtr<IMainFrameModule>(TEXT("MainFrame"))) { Module->OnMainFrameCreationFinished().Remove(FrameCreated); }
    IModularFeatures::Get().UnregisterModularFeature(GetModularFeatureName(), this);
    ReleaseContent();
}

FMainFrameWindowOverrides FImportStandaloneHost::GetDesiredWindowConfiguration() const
{
    FMainFrameWindowOverrides Result;
    Result.WindowTitle = FText::FromString(TEXT("FBX 资产导入助手 — 独立工具模式"));
    Result.WindowSize = FVector2D(1500, 900);
    Result.CenterRules = EAutoCenter::PreferredWorkArea;
    Result.bEmbedTitleAreaContent = false;
    return Result;
}

TSharedRef<SWidget> FImportStandaloneHost::CreateMainFrameContentWidget() const
{
    Content = SNew(SImportAssistantWindow).Standalone(true);
    return Content.ToSharedRef();
}

void FImportStandaloneHost::OnMainFrameCreated(TSharedPtr<SWindow> Window, bool bOverride)
{
    if (!bOverride || !Content || !Window)
    {
        RequestEngineExit(TEXT("导入助手未能接管主窗口，拒绝继续运行")); return;
    }
    MainWindow = Window;
    WindowClosed = Window->GetOnWindowClosedEvent().AddRaw(this, &FImportStandaloneHost::OnWindowClosed);
    // 独立模式不能进入 MainFrame 默认 SaveAll 退出路径，防止失败批次被原生退出保存窗口绕过。
    Window->SetRequestDestroyWindowOverride(FRequestDestroyWindowOverride::CreateRaw(this, &FImportStandaloneHost::RequestClose));
    UE_LOG(LogTemp, Display, TEXT("ImportAssistantStandalone Ready: main frame replaced; auto-save and auto-reimport disabled."));
}

void FImportStandaloneHost::OnWindowClosed(const TSharedRef<SWindow>& Window)
{
    bClosing = true;
    ReleaseContent();
}

void FImportStandaloneHost::ReleaseContent()
{
    if (const auto Window = MainWindow.Pin())
    {
        Window->GetOnWindowClosedEvent().Remove(WindowClosed);
        Window->SetRequestDestroyWindowOverride(FRequestDestroyWindowOverride());
        // 主窗口与宿主都持有控件，必须同时解除，才能在 UObject 退出前完成析构和委托解绑。
        Window->SetContent(SNullWidget::NullWidget);
    }
    MainWindow.Reset();
    Content.Reset();
}

void FImportStandaloneHost::RequestClose(const TSharedRef<SWindow>& Window)
{
    if (bClosing || !Content->ConfirmStandaloneClose()) { return; }
    bClosing = true;
    Window->SetRequestDestroyWindowOverride(FRequestDestroyWindowOverride());
    Window->RequestDestroyWindow();
    RequestEngineExit(TEXT("导入助手用户关闭"));
}
}
