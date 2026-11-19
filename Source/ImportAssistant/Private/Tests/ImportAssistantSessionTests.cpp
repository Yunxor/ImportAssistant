#include "ImportAssistantSession.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "ImportAssistantDialogs.h"
#include "ImportAssistantProjectAccess.h"
#include "ImportAssistantStandalone.h"
#include "ISourceControlModule.h"
#include "Curves/CurveFloat.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "SImportAssistantWindow.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Misc/CommandLine.h"
#include "Settings/EditorLoadingSavingSettings.h"
#include "Widgets/SWindow.h"

using namespace ImportAssistant;

namespace
{
class FTestWorkspace : public IImportWorkspace
{
public:
    int32 Saves = 0, Checkouts = 0;
    int32 FailOnSave = 0;
    bool bNeedsCheckout = false, bLocked = false, bConnected = true;
    virtual FWorkspaceFileState Inspect(const FString&) override
    {
        FWorkspaceFileState State;
        State.bNeedsCheckout = bNeedsCheckout;
        State.bCanCheckout = bConnected && bNeedsCheckout && !bLocked;
        State.bCanSave = bConnected && !bNeedsCheckout && !bLocked;
        State.Error = !bConnected ? TEXT("未连接") : bLocked ? TEXT("他人锁定") : bNeedsCheckout ? TEXT("未签出") : TEXT("");
        return State;
    }
    virtual bool Checkout(const FString&, FString& Error) override
    {
        ++Checkouts;
        if (!bConnected || bLocked) { Error = TEXT("签出失败"); return false; }
        bNeedsCheckout = false; return true;
    }
    virtual bool Save(UPackage* Package, const FString&, FString& Error) override
    {
        ++Saves;
        if (Saves == FailOnSave) { Error = TEXT("模拟写入失败"); return false; }
        Package->SetDirtyFlag(false); return true;
    }
};

struct FSessionFixture
{
    TSharedRef<FTestWorkspace> Workspace = MakeShared<FTestWorkspace>();
    FImportAssistantSession Session{Workspace};
    TArray<TStrongObjectPtr<UCurveFloat>> Objects;
    TArray<FRowPtr> Rows;
    FString Root = TEXT("/Game/__ImportAssistantSession_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);

    FSessionFixture(int32 Count = 2, const FString& RootOverride = FString())
    {
        if (!RootOverride.IsEmpty()) { Root = RootOverride; }
        for (int32 Id = 0; Id < Count; ++Id)
        {
            const FString Name = FString::Printf(TEXT("Asset%d"), Id);
            auto* Object = NewObject<UCurveFloat>(CreatePackage(*(Root / Name)), *Name, RF_Public | RF_Standalone);
            Objects.Emplace(Object);
            Object->GetPackage()->SetDirtyFlag(false);
            auto Record = MakeShared<FAssetRecord, ESPMode::ThreadSafe>();
            Record->PackageName = Object->GetPackage()->GetName();
            Record->ObjectPath = FSoftObjectPath(Object);
            auto Row = MakeShared<FMatchRow>();
            Row->Asset = Record; Rows.Add(Row);
        }
    }
    ~FSessionFixture()
    {
        for (const auto& Object : Objects)
        {
            Object->GetPackage()->SetDirtyFlag(false);
            Object->ClearFlags(RF_Public | RF_Standalone);
            Object->SetFlags(RF_Transient);
        }
    }
    void Complete(EUpdateOutcome Outcome = EUpdateOutcome::Succeeded, bool bStarted = true)
    {
        FReimportPlan Plan;
        for (int32 Id = 0; Id < Objects.Num(); ++Id)
        {
            auto& Item = Plan.Items.Add(Rows[Id]->Asset->ObjectPath);
            Item.Row = Rows[Id]; Item.Object.Reset(Objects[Id].Get()); Item.Packages.Add(Objects[Id]->GetPackage());
        }
        Session.BeginBatch(Plan);
        FUpdateBatchResult Result;
        for (int32 Id = 0; Id < Objects.Num(); ++Id)
        {
            if (bStarted) { Objects[Id]->MarkPackageDirty(); }
            auto& Item = Result.Items.AddDefaulted_GetRef();
            Item.Row = Rows[Id]; Item.Outcome = Outcome; Item.bStartedImport = bStarted;
            Item.Packages.Add(Objects[Id]->GetPackage());
        }
        Session.CompleteBatch(Result);
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FImportSessionAccumulateTest, "ImportAssistant.Session.AccumulateAndSave", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FImportSessionAccumulateTest::RunTest(const FString&)
{
    FSessionFixture Fixture;
    Fixture.Complete(); Fixture.Complete();
    FString Error;
    auto Entries = Fixture.Session.InspectPending(Error);
    TestEqual(TEXT("连续批次按包去重"), Entries.Num(), 2);
    TestTrue(TEXT("连续批次来源保留"), Entries[0].Batches.Contains(TEXT("1")) && Entries[0].Batches.Contains(TEXT("2")));
    TestEqual(TEXT("确认前没有保存"), Fixture.Workspace->Saves, 0);
    TestTrue(TEXT("明确调用后保存"), Fixture.Session.SavePending(Error, &Entries));
    TestEqual(TEXT("每个包只保存一次"), Fixture.Workspace->Saves, 2);
    TestFalse(TEXT("成功后无待保存内容"), Fixture.Session.HasPending());
    TestTrue(TEXT("保存后行状态可导出"), Fixture.Rows[0]->Status.StartsWith(TEXT("已保存")));
    TestEqual(TEXT("不自动签出"), Fixture.Workspace->Checkouts, 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FImportSessionFailureTest, "ImportAssistant.Session.FailureAndCancellation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FImportSessionFailureTest::RunTest(const FString&)
{
    for (const auto Outcome : {EUpdateOutcome::Failed, EUpdateOutcome::Cancelled, EUpdateOutcome::NotExecuted})
    {
        FSessionFixture Fixture;
        Fixture.Complete(); Fixture.Complete(Outcome);
        FString Error;
        TestTrue(TEXT("后批失败锁定累计全部待保存内容"), Fixture.Session.IsSaveBlocked());
        TestFalse(TEXT("失败锁定不能写入"), Fixture.Session.SavePending(Error));
        TestEqual(TEXT("失败后保存调用为零"), Fixture.Workspace->Saves, 0);
        Fixture.Complete();
        TestTrue(TEXT("后续成功不能清除失败锁"), Fixture.Session.IsSaveBlocked());
    }
    FSessionFixture CancelledBeforeImport;
    CancelledBeforeImport.Complete(EUpdateOutcome::Cancelled, false);
    TestFalse(TEXT("未开始导入的取消不锁定"), CancelledBeforeImport.Session.IsSaveBlocked());
    TestFalse(TEXT("未开始也没有新增待保存包"), CancelledBeforeImport.Session.HasPending());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FImportSessionPartialTest, "ImportAssistant.Session.PartialSaveRetry", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FImportSessionPartialTest::RunTest(const FString&)
{
    FSessionFixture Fixture(3);
    Fixture.Complete(); Fixture.Workspace->FailOnSave = 2;
    FString Error;
    TestFalse(TEXT("中途保存失败立即停止"), Fixture.Session.SavePending(Error));
    TestEqual(TEXT("只尝试到失败包"), Fixture.Workspace->Saves, 2);
    TestTrue(TEXT("明确报告已写入及失败"), Error.Contains(TEXT("已保存")) && Error.Contains(TEXT("保存失败")));
    TestEqual(TEXT("只保留未保存包"), Fixture.Session.InspectPending(Error).Num(), 2);
    Fixture.Workspace->FailOnSave = 0;
    TestTrue(TEXT("修复后可重试剩余包"), Fixture.Session.SavePending(Error));
    TestEqual(TEXT("重试不重新保存已成功包"), Fixture.Workspace->Saves, 4);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FImportSessionWorkspaceTest, "ImportAssistant.Session.ManualCheckout", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FImportSessionWorkspaceTest::RunTest(const FString&)
{
    FSessionFixture Fixture(1);
    Fixture.Complete(); Fixture.Workspace->bNeedsCheckout = true;
    FString Error;
    TestFalse(TEXT("未签出禁止写入"), Fixture.Session.SavePending(Error));
    TestEqual(TEXT("保存不隐式签出"), Fixture.Workspace->Checkouts, 0);
    auto Entries = Fixture.Session.InspectPending(Error);
    Fixture.Workspace->bLocked = true;
    TestTrue(TEXT("他人锁定签出失败被报告"), Fixture.Session.CheckoutFiles({Entries[0].Filename}).Contains(TEXT("签出失败")));
    Fixture.Workspace->bLocked = false; Fixture.Workspace->bConnected = false;
    TestFalse(TEXT("未连接禁止保存"), Fixture.Session.SavePending(Error));
    Fixture.Workspace->bConnected = true;
    Fixture.Session.CheckoutFiles({Entries[0].Filename});
    TestTrue(TEXT("显式签出后才允许保存"), Fixture.Session.SavePending(Error));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FImportSessionRevisionTest, "ImportAssistant.Session.ConfirmationChanges", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FImportSessionRevisionTest::RunTest(const FString&)
{
    FSessionFixture Fixture(1);
    Fixture.Complete();
    FString Error;
    const auto Approved = Fixture.Session.InspectPending(Error);
    Fixture.Objects[0]->MarkPackageDirty();
    TestFalse(TEXT("确认期间再次修改拒绝旧清单"), Fixture.Session.SavePending(Error, &Approved));
    TestEqual(TEXT("旧确认不写入"), Fixture.Workspace->Saves, 0);
    TestTrue(TEXT("重新检查可保存"), Fixture.Session.SavePending(Error));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FImportProjectLockTest, "ImportAssistant.Standalone.ProjectLock", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FImportProjectLockTest::RunTest(const FString&)
{
    const FString Project = FPaths::ProjectSavedDir() / TEXT("ImportAssistantTests/Locks") / FGuid::NewGuid().ToString(EGuidFormats::Digits) / TEXT("Test.uproject");
    FString Error;
    {
        FImportProjectAccess EditorA, EditorB, Tool;
        TestTrue(TEXT("普通编辑器取得共享锁"), EditorA.Acquire(Project, false, Error));
        TestTrue(TEXT("普通编辑器可共享"), EditorB.Acquire(Project, false, Error));
        TestFalse(TEXT("普通编辑器存在时拒绝独立模式"), Tool.Acquire(Project, true, Error));
    }
    {
        FImportProjectAccess Tool, OtherTool, Editor;
        TestTrue(TEXT("共享句柄释放后独占成功"), Tool.Acquire(Project, true, Error));
        TestFalse(TEXT("独立工具不能重复启动"), OtherTool.Acquire(Project, true, Error));
        TestFalse(TEXT("独立工具存在时拒绝普通编辑器"), Editor.Acquire(Project, false, Error));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FImportDialogNoAutoSaveTest, "ImportAssistant.Standalone.UnattendedDialogs", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FImportDialogNoAutoSaveTest::RunTest(const FString&)
{
    if (FApp::IsUnattended())
    {
        TestTrue(TEXT("无交互模式不能暗中确认保存"), ShowImportActionDialog(TEXT("测试"), TEXT("不得自动保存"), TEXT("保存")) == EImportDialogChoice::Cancel);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FImportSessionDiskTest, "ImportAssistant.Session.DiskAndOwnership", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FImportSessionDiskTest::RunTest(const FString&)
{
    const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("ImportAssistantTests/SessionDisk"));
    IFileManager::Get().MakeDirectory(*Directory, true);
    const FString Mount = TEXT("/ImportAssistantSessionDisk/");
    FPackageName::RegisterMountPoint(Mount, Directory + TEXT("/"));
    {
        FSessionFixture Fixture(1, Mount + FGuid::NewGuid().ToString(EGuidFormats::Digits));
        Fixture.Complete();
        const FString File = FPackageName::LongPackageNameToFilename(Fixture.Objects[0]->GetPackage()->GetName(), FPackageName::GetAssetPackageExtension());
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
        TestTrue(TEXT("在 Saved 下模拟外部修改，不写入生产资产"), FFileHelper::SaveStringToFile(TEXT("外部文件变更"), *File));
        FString Error;
        TestFalse(TEXT("磁盘版本变化拒绝保存"), Fixture.Session.SavePending(Error));
        TestTrue(TEXT("报告磁盘冲突"), Error.Contains(TEXT("磁盘版本发生变化")));
        TestEqual(TEXT("发现冲突后不调用写入"), Fixture.Workspace->Saves, 0);
    }
    FPackageName::UnRegisterMountPoint(Mount, Directory + TEXT("/"));
    {
        FSessionFixture Fixture(1);
        Fixture.Complete();
        FUpdateBatchResult Result;
        auto& Item = Result.Items.AddDefaulted_GetRef();
        Item.bStartedImport = true; Item.Outcome = EUpdateOutcome::Succeeded;
        Item.UnattributedPackages.Add(Fixture.Objects[0]->GetPackage());
        Fixture.Session.CompleteBatch(Result);
        FString Error;
        TestFalse(TEXT("不明归属包不扩大保存范围"), Fixture.Session.SavePending(Error));
        TestTrue(TEXT("明确报告无法归属"), Error.Contains(TEXT("无法确认包归属")));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FImportSessionCancelLastTest, "ImportAssistant.Session.CancelLastAndSavedHistory", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FImportSessionCancelLastTest::RunTest(const FString&)
{
    FSessionFixture Fixture(1);
    Fixture.Complete();
    FString Error;
    TestTrue(TEXT("先保存历史成功批次"), Fixture.Session.SavePending(Error));
    Fixture.Complete();
    FUpdateBatchResult Result;
    Result.bCancelled = true;
    auto& Item = Result.Items.AddDefaulted_GetRef();
    Item.bStartedImport = true; Item.Outcome = EUpdateOutcome::Succeeded;
    Fixture.Session.CompleteBatch(Result);
    TestTrue(TEXT("最后一个项目完成后收到取消也锁定"), Fixture.Session.IsSaveBlocked());
    TestEqual(TEXT("此前保存次数不受后续失败影响"), Fixture.Workspace->Saves, 1);
    TestFalse(TEXT("不能再次保存累计未保存内容"), Fixture.Session.SavePending(Error));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FImportStandaloneHostTest, "ImportAssistant.Standalone.HostState", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FImportStandaloneHostTest::RunTest(const FString&)
{
    const auto Embedded = SNew(SImportAssistantWindow).LoadSavedSettings(false);
    const auto Standalone = SNew(SImportAssistantWindow).LoadSavedSettings(false).Standalone(true);
    Embedded->SlatePrepass(); Standalone->SlatePrepass();
    TestTrue(TEXT("两种宿主复用同一界面且可关闭"), Embedded->CanClose() && Standalone->CanClose());
    TestTrue(TEXT("没有待保存更新时独立模式关闭不产生弹窗或保存"), Standalone->ConfirmStandaloneClose());
    if (FParse::Param(FCommandLine::Get(), TEXT("ImportAssistantStandalone")))
    {
        const auto Window = FGlobalTabmanager::Get()->GetRootWindow();
        TestTrue(TEXT("独立模式由主窗口 Provider 接管"), Window.IsValid() && Window->GetTitle().ToString().Contains(TEXT("独立工具模式")));
        TestFalse(TEXT("不恢复 Level Editor 主页签"), FGlobalTabmanager::Get()->FindExistingLiveTab(FName(TEXT("LevelEditor"))).IsValid());
        const auto* Settings = GetDefault<UEditorLoadingSavingSettings>();
        TestTrue(TEXT("不启动自动重导入及自动保存"), !Settings->bMonitorContentDirectories && !Settings->bAutoSaveEnable);
        TestTrue(TEXT("不启动 PIE"), GEditor && !GEditor->PlayWorld);
        TestTrue(TEXT("不加载启动地图"), Settings->LoadLevelAtStartup == ELoadLevelAtStartup::None);
        UE_LOG(LogTemp, Display, TEXT("ImportAssistant 独立宿主冒烟断言通过"));
    }
    return true;
}

namespace ImportAssistant
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FImportStandaloneLifetimeTest, "ImportAssistant.Standalone.ContentLifetime", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FImportStandaloneLifetimeTest::RunTest(const FString&)
{
    // 宿主会设置独立模式选项，因此仅在已隔离配置的独立进程中创建测试宿主。
    if (!FParse::Param(FCommandLine::Get(), TEXT("ImportAssistantStandalone")))
    {
        AddInfo(TEXT("控件生命周期用例需在独立宿主回归中执行。")); return true;
    }
    const auto Window = SNew(SWindow);
    TWeakPtr<SWidget> Content;
    {
        FImportStandaloneHost Host;
        Window->SetContent(Host.CreateMainFrameContentWidget());
        Content = Host.Content;
        Host.OnMainFrameCreated(Window, true);
        TestTrue(TEXT("关闭前主窗口持有助手控件"), Content.IsValid());
        Window->NotifyWindowBeingDestroyed();
        TestFalse(TEXT("窗口关闭时立即释放助手控件，不等待模块卸载"), Content.IsValid());
        TestTrue(TEXT("关闭后窗口解除内容引用"), Window->GetContent() == SNullWidget::NullWidget);
        TestFalse(TEXT("关闭后解除宿主回调"), Window->GetOnWindowClosedEvent().IsBoundToObject(&Host));
        Window->NotifyWindowBeingDestroyed();
        TestFalse(TEXT("重复关闭通知不会重新持有控件"), Content.IsValid());
    }
    {
        FImportStandaloneHost Host;
        Window->SetContent(Host.CreateMainFrameContentWidget());
        Content = Host.Content;
        Host.OnMainFrameCreated(Window, true);
    }
    TestFalse(TEXT("引擎退出前释放宿主时也解除窗口对控件的引用"), Content.IsValid());
    TestTrue(TEXT("宿主提前释放后窗口为空"), Window->GetContent() == SNullWidget::NullWidget);
    Window->NotifyWindowBeingDestroyed();
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FImportSessionRealSaveTest, "ImportAssistant.Session.RealSaveAndReload", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FImportSessionRealSaveTest::RunTest(const FString&)
{
    // 真实落盘仅限 Saved 下的专用挂载点；强制禁用真实版本控制，绝不签出生产文件。
    FScopedDisableSourceControl DisableSourceControl;
    const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("ImportAssistantTests/RealSave"));
    IFileManager::Get().MakeDirectory(*Directory, true);
    const FString Mount = TEXT("/ImportAssistantRealSave/");
    const FString Root = Mount + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString ObjectPath = Root / TEXT("Curve.Curve");
    FPackageName::RegisterMountPoint(Mount, Directory + TEXT("/"));
    {
        UCurveFloat* Object = NewObject<UCurveFloat>(CreatePackage(*(Root / TEXT("Curve"))), TEXT("Curve"), RF_Public | RF_Standalone);
        Object->FloatCurve.AddKey(0.0f, 7.0f);
        auto Record = MakeShared<FAssetRecord, ESPMode::ThreadSafe>();
        Record->PackageName = Object->GetPackage()->GetName(); Record->ObjectPath = FSoftObjectPath(Object);
        auto Row = MakeShared<FMatchRow>(); Row->Asset = Record;
        FImportAssistantSession Session;
        FReimportPlan Plan;
        auto& Item = Plan.Items.Add(Record->ObjectPath);
        Item.Row = Row; Item.Object.Reset(Object); Item.Packages.Add(Object->GetPackage());
        Session.BeginBatch(Plan);
        Object->MarkPackageDirty();
        FUpdateBatchResult Result;
        auto& Done = Result.Items.AddDefaulted_GetRef();
        Done.Row = Row; Done.bStartedImport = true; Done.Outcome = EUpdateOutcome::Succeeded; Done.Packages.Add(Object->GetPackage());
        Session.CompleteBatch(Result);
        FString Error;
        const auto Entries = Session.InspectPending(Error);
        TestTrue(TEXT("真实工作区预检只允许 Saved 下测试文件"), Error.IsEmpty() && Entries.Num() == 1 && Entries[0].Filename.StartsWith(Directory));
        TestTrue(TEXT("明确授权后生产保存实现可写入测试包"), Session.SavePending(Error, &Entries));
        TestTrue(TEXT("测试资产文件存在"), IFileManager::Get().FileExists(*FPackageName::LongPackageNameToFilename(Record->PackageName, FPackageName::GetAssetPackageExtension())));
        Object->ClearFlags(RF_Public | RF_Standalone);
    }
    CollectGarbage(RF_NoFlags);
    UCurveFloat* Reloaded = LoadObject<UCurveFloat>(nullptr, *ObjectPath);
    if (TestNotNull(TEXT("退出内存会话后可从磁盘重新读取"), Reloaded))
    {
        TestEqual(TEXT("曲线更新值已落盘"), Reloaded->FloatCurve.Eval(0), 7.0f);
        Reloaded->ClearFlags(RF_Public | RF_Standalone);
        Reloaded->SetFlags(RF_Transient);
        Reloaded->GetPackage()->SetDirtyFlag(false);
    }
    FPackageName::UnRegisterMountPoint(Mount, Directory + TEXT("/"));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FImportNewSessionFailureTest, "ImportAssistant.NewImport.PartialFailureAndDependencies", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FImportNewSessionFailureTest::RunTest(const FString&)
{
    FSessionFixture Fixture(2);
    Fixture.Session.BeginNewImport({Fixture.Objects[0].Get()});
    Fixture.Session.CompleteNewImport(TEXT("Test.fbx"), {}, {}, false);
    TestFalse(TEXT("未产生修改的失败不阻断保存"), Fixture.Session.HasPending());
    Fixture.Session.BeginNewImport({Fixture.Objects[0].Get()});
    Fixture.Objects[0]->MarkPackageDirty(); Fixture.Objects[1]->MarkPackageDirty();
    Fixture.Session.CompleteNewImport(TEXT("Test.fbx"), {Fixture.Objects[1].Get()},
        {Fixture.Objects[0]->GetPackage(), Fixture.Objects[1]->GetPackage()}, false);
    FString Error;
    TestEqual(TEXT("失败仍保留新产物和被修改依赖"), Fixture.Session.InspectPending(Error).Num(), 2);
    TestTrue(TEXT("部分创建禁止保存"), Fixture.Session.IsSaveBlocked());
    TestFalse(TEXT("失败状态不会写盘"), Fixture.Session.SavePending(Error));
    TestEqual(TEXT("未调用工作区保存"), Fixture.Workspace->Saves, 0);
    FSessionFixture Unknown(2);
    Unknown.Session.BeginNewImport({});
    Unknown.Objects[0]->MarkPackageDirty(); Unknown.Objects[1]->MarkPackageDirty();
    Unknown.Session.CompleteNewImport(TEXT("Test.fbx"), {Unknown.Objects[0].Get()}, {Unknown.Objects[1]->GetPackage()}, true);
    TestTrue(TEXT("未知脏包不自动归为新增依赖"), Unknown.Session.IsSaveBlocked());
    return true;
}
#endif
