#include "Modules/ModuleManager.h"

#include "Editor.h"
#include "Framework/Docking/TabManager.h"
#include "Interfaces/IPluginManager.h"
#include "SImportAssistantWindow.h"
#include "ToolMenus.h"
#include "ImportAssistantProjectAccess.h"
#include "ImportAssistantSession.h"
#include "ImportAssistantStandalone.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/MessageDialog.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Widgets/Docking/SDockTab.h"

class FImportAssistantModule : public IModuleInterface
{
public:
    virtual void StartupModule() override
    {
        if (IsRunningCommandlet()) { return; }
        const bool bStandalone = FParse::Param(FCommandLine::Get(), TEXT("ImportAssistantStandalone"));
        FString Error;
        Access = MakeUnique<ImportAssistant::FImportProjectAccess>();
        if ((bStandalone && !ImportAssistant::CheckImportEditorProcesses(FPaths::GetProjectFilePath(), Error)) ||
            !Access->Acquire(FPaths::GetProjectFilePath(), bStandalone, Error))
        {
            FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error));
            RequestEngineExit(TEXT("ImportAssistant 工程访问冲突")); return;
        }
        PreviousAppStyle = FAppStyle::GetAppStyleSetName();
        IconStyle = MakeUnique<FSlateStyleSet>(TEXT("ImportAssistant.Style"));
        IconStyle->SetParentStyleName(PreviousAppStyle);
        IconStyle->SetContentRoot(IPluginManager::Get().FindPlugin(TEXT("ImportAssistant"))->GetBaseDir() / TEXT("Resources"));
        const FString IconPath = IconStyle->RootToContentDir(TEXT("Icon.svg"));
        IconStyle->Set(TEXT("ImportAssistant.Open"), new FSlateVectorImageBrush(IconPath, FVector2f(16, 16)));
        IconStyle->Set(TEXT("AppIcon"), new FSlateVectorImageBrush(IconPath, FVector2f(24, 24)));
        IconStyle->Set(TEXT("AppIcon.Small"), new FSlateVectorImageBrush(IconPath, FVector2f(24, 24)));
        IconStyle->Set(TEXT("AppIconPadding"), FMargin(4, 4, 0, 0));
        IconStyle->Set(TEXT("AppIconPadding.Small"), FMargin(4, 4, 0, 0));
        FSlateStyleRegistry::RegisterSlateStyle(*IconStyle);
        EditorPreExit = FEditorDelegates::OnEditorPreExit.AddRaw(this, &FImportAssistantModule::ReleaseEditorResources);
        if (bStandalone)
        {
            if (!FParse::Param(FCommandLine::Get(), TEXT("ImportAssistantIsolatedConfig")) ||
                !FPaths::ProjectSavedDir().Contains(TEXT("Saved_ImportAssistant/")) ||
                FParse::Param(FCommandLine::Get(), TEXT("PIE")) || FParse::Param(FCommandLine::Get(), TEXT("immersive")))
            {
                FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(TEXT("请通过插件启动器启动独立模式，禁止 PIE/immersive。")));
                RequestEngineExit(TEXT("ImportAssistant 独立模式启动参数错误")); return;
            }
            // 独立进程的标题栏从应用样式取图标，其余样式继承编辑器；普通编辑器仅使用菜单和页签图标。
            FAppStyle::SetAppStyleSetName(IconStyle->GetStyleSetName());
            StandaloneHost = MakeUnique<ImportAssistant::FImportStandaloneHost>();
            return;
        }
        FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TEXT("ImportAssistant"), FOnSpawnTab::CreateRaw(this, &FImportAssistantModule::SpawnTab))
            .SetDisplayName(FText::FromString(TEXT("FBX 资产导入助手"))).SetMenuType(ETabSpawnerMenuType::Hidden)
            .SetIcon(FSlateIcon(IconStyle->GetStyleSetName(), TEXT("ImportAssistant.Open")));
        UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FImportAssistantModule::RegisterMenu));
    }

    virtual void ShutdownModule() override
    {
        if (IsRunningCommandlet()) { return; }
        FEditorDelegates::OnEditorPreExit.Remove(EditorPreExit);
        ReleaseEditorResources();
        UToolMenus::UnRegisterStartupCallback(this);
        UToolMenus::UnregisterOwner(this);
        FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TEXT("ImportAssistant"));
        if (IconStyle)
        {
            if (FAppStyle::GetAppStyleSetName() == IconStyle->GetStyleSetName()) { FAppStyle::SetAppStyleSetName(PreviousAppStyle); }
            FSlateStyleRegistry::UnRegisterSlateStyle(*IconStyle);
            IconStyle.Reset();
        }
        Access.Reset();
    }

    virtual bool SupportsDynamicReloading() override { return false; }

private:
    void ReleaseEditorResources()
    {
        // 模块卸载晚于 UObject 清理；引擎直接退出时也要提前释放界面及会话中的对象引用。
        StandaloneHost.Reset();
        if (const auto Tab = OpenTab.Pin())
        {
            Tab->SetContent(SNullWidget::NullWidget);
            Tab->RequestCloseTab();
        }
        OpenTab.Reset();
        ImportAssistant::ShutdownImportAssistantSession();
    }

    void RegisterMenu()
    {
        FToolMenuOwnerScoped Owner(this);
        UToolMenu* MainMenu = UToolMenus::Get()->ExtendMenu(TEXT("LevelEditor.MainMenu"));
        MainMenu->FindOrAddSection(NAME_None).AddSubMenu(TEXT("FBX"), FText::FromString(TEXT("FBX 工具")),
            FText::FromString(TEXT("FBX 资产工具")), FNewToolMenuChoice());
        UToolMenu* Menu = UToolMenus::Get()->RegisterMenu(TEXT("LevelEditor.MainMenu.FBX"));
        Menu->FindOrAddSection(TEXT("ImportAssistant")).AddMenuEntry(TEXT("OpenImportAssistant"), FText::FromString(TEXT("资产导入助手")),
            FText::FromString(TEXT("检索同源 FBX 动画、静态模型和骨骼模型并选择性更新")),
            FSlateIcon(IconStyle->GetStyleSetName(), TEXT("ImportAssistant.Open")), FUIAction(FExecuteAction::CreateLambda([]
            {
                FGlobalTabmanager::Get()->TryInvokeTab(FName(TEXT("ImportAssistant")));
            })));
    }

    TSharedRef<SDockTab> SpawnTab(const FSpawnTabArgs&)
    {
        TSharedRef<SImportAssistantWindow> Window = SNew(SImportAssistantWindow);
        TSharedRef<SDockTab> Tab = SNew(SDockTab).TabRole(ETabRole::NomadTab)[Window];
        Tab->SetCanCloseTab(SDockTab::FCanCloseTab::CreateLambda([Weak = TWeakPtr<SImportAssistantWindow>(Window)]
        {
            const auto Pinned = Weak.Pin();
            return !Pinned || Pinned->CanClose();
        }));
        OpenTab = Tab;
        return Tab;
    }

    TUniquePtr<ImportAssistant::FImportProjectAccess> Access;
    TUniquePtr<FSlateStyleSet> IconStyle;
    FName PreviousAppStyle;
    TUniquePtr<ImportAssistant::FImportStandaloneHost> StandaloneHost;
    TWeakPtr<SDockTab> OpenTab;
    FDelegateHandle EditorPreExit;
};

IMPLEMENT_MODULE(FImportAssistantModule, ImportAssistant)
