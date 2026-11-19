#include "ImportAssistantNewImport.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "ImportAssistantAssetAccess.h"
#include "ImportAssistantReimportQueue.h"
#include "ImportAssistantSession.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AssetCompilingManager.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "InterchangeGenericAnimationPipeline.h"
#include "InterchangeGenericMaterialPipeline.h"
#include "InterchangeGenericMeshPipeline.h"
#include "InterchangeSkeletonFactoryNode.h"
#include "InterchangeStaticMeshFactoryNode.h"
#include "ISourceControlModule.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "SImportAssistantWindow.h"
#include "Widgets/SWindow.h"
#include "Framework/Application/SlateApplication.h"

using namespace ImportAssistant;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FImportNewWindowTest, "ImportAssistant.NewImport.SharedWindowAndCancel", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FImportNewWindowTest::RunTest(const FString&)
{
    const FString File = FPaths::ConvertRelativePathToFull(FPaths::EngineContentDir() / TEXT("FbxEditorAutomation/BlenderCube.fbx"));
    for (bool bStandalone : {false, true})
    {
        auto Host = SNew(SImportAssistantWindow).LoadSavedSettings(false).Standalone(bStandalone);
        Host->Session = MakeShared<FImportAssistantSession>();
        Host->Files.Add(File);
        Host->RebuildGroups(false);
        TestEqual(TEXT("零匹配 FBX 仍保留独立分组"), Host->Groups.Num(), 1);
        TestTrue(TEXT("两端均可新增"), Host->CanNewImport());
        Host->bPreparingUpdate = true;
        TestFalse(TEXT("新增配置期间禁止重复进入"), Host->CanNewImport());
        TestFalse(TEXT("新增配置期间阻止宿主关闭"), Host->CanClose());
        TWeakPtr<SWidget> WeakWidget;
        {
            auto Job = MakeShared<FNewImportJob>(File, Host->Session.ToSharedRef());
            auto Window = SNew(SWindow);
            auto Widget = CreateNewImportWidget(Job, Window);
            Window->SetContent(Widget);
            Widget->SlatePrepass();
            WeakWidget = Widget;
            TestTrue(TEXT("官方参数面板可以构建布局"), Widget->GetDesiredSize().X > 0);
            TestFalse(TEXT("配置或取消不修改资产"), Host->Session->HasPending());
            Window->SetContent(SNullWidget::NullWidget);
        }
        TestFalse(TEXT("取消后释放参数面板及 UObject 持有者"), WeakWidget.IsValid());
        Host->bPreparingUpdate = false;
        TestTrue(TEXT("取消后宿主恢复可关闭"), Host->CanClose());
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FImportNewNamesTest, "ImportAssistant.NewImport.NamesAndCollisions", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FImportNewNamesTest::RunTest(const FString&)
{
    TStrongObjectPtr<UInterchangeBaseNodeContainer> Container(NewObject<UInterchangeBaseNodeContainer>());
    auto* Skeleton = NewObject<UInterchangeSkeletonFactoryNode>(Container.Get());
    Skeleton->InitializeSkeletonNode(TEXT("SkeletonUid"), TEXT("Default_Skeleton"), TEXT("Skeleton"), Container.Get());
    auto* Mesh = NewObject<UInterchangeStaticMeshFactoryNode>(Container.Get());
    Mesh->InitializeStaticMeshNode(TEXT("MeshUid"), TEXT("DefaultMesh"), TEXT("StaticMesh"), Container.Get());
    Mesh->AddFactoryDependencyUid(Skeleton->GetUniqueID());
    auto Targets = UImportAssistantImportPipeline::CollectTargets(Container.Get());
    if (!TestEqual(TEXT("预览列出两个资产"), Targets.Num(), 2)) { return false; }
    const FString Destination = TEXT("/Game/__NewImport_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    Targets[0].AssetName = TEXT("NamedAssetA"); Targets[1].AssetName = TEXT("NamedAssetB");
    FString Error;
    TestTrue(TEXT("创建前应用自定义名称"), UImportAssistantImportPipeline::ApplyTargets(Container.Get(), Destination, Targets, Error));
    TestEqual(TEXT("依赖 UID 保留"), Mesh->GetFactoryDependenciesCount(), 1);
    TestTrue(TEXT("依赖仍指向同一个 Skeleton 节点"), Mesh->GetFactoryDependencies().Contains(Skeleton->GetUniqueID()));
    const auto* SkeletonTarget = Targets.FindByPredicate([](const auto& Target) { return Target.NodeUid == TEXT("SkeletonUid"); });
    TestEqual(TEXT("Skeleton 名称真正写入节点"), Skeleton->GetAssetName(), SkeletonTarget->AssetName);
    auto Changed = Targets; Changed[0].NodeUid = TEXT("UnexpectedUid");
    TestFalse(TEXT("预览后内容变化不能导入未确认产物"), UImportAssistantImportPipeline::ApplyTargets(Container.Get(), Destination, Changed, Error));
    auto Duplicates = Targets; Duplicates[1].AssetName = Duplicates[0].AssetName;
    TestFalse(TEXT("同批重名拒绝"), UImportAssistantImportPipeline::ValidateTargets(Destination, Duplicates, Error));
    auto Invalid = Targets; Invalid[0].AssetName = TEXT("Bad/Name");
    TestFalse(TEXT("名称不能夹带路径"), UImportAssistantImportPipeline::ValidateTargets(Destination, Invalid, Error));
    TestFalse(TEXT("不能写入引擎内容"), UImportAssistantImportPipeline::ValidateTargets(TEXT("/Engine/Test"), Targets, Error));
    TStrongObjectPtr<UPackage> Existing(CreatePackage(*(Destination / Targets[0].AssetName)));
    TestFalse(TEXT("未保存包也不能覆盖"), UImportAssistantImportPipeline::ValidateTargets(Destination, Targets, Error));
    Existing->SetDirtyFlag(false);
    Existing->SetFlags(RF_Transient);
    return true;
}

namespace
{
class FNewImportIntegrationCommand : public IAutomationLatentCommand
{
public:
    FNewImportIntegrationCommand(FAutomationTestBase* InTest, bool bInSkeletal)
        : Test(InTest), bSkeletal(bInSkeletal), Session(MakeShared<FImportAssistantSession>())
    {
        const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
        Mount = TEXT("/ImportAssistantNew_") + Id + TEXT("/");
        Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("ImportAssistantTests/NewImport") / Id) + TEXT("/");
        IFileManager::Get().MakeDirectory(*Directory, true);
        FPackageName::RegisterMountPoint(Mount, Directory);
        SourceFile = FPaths::ConvertRelativePathToFull(FPaths::EngineContentDir() / TEXT("FbxEditorAutomation") /
            (bSkeletal ? TEXT("AnimatedCharacter.fbx") : TEXT("BlenderCube.fbx")));
    }
    virtual ~FNewImportIntegrationCommand()
    {
        if (ImportWindow) { ImportWindow->RequestDestroyWindow(); }
        for (const FString& Path : ObjectPaths)
        {
            if (UObject* Object = FindObject<UObject>(nullptr, *Path))
            {
                Object->ClearFlags(RF_Public | RF_Standalone); Object->GetPackage()->SetDirtyFlag(false);
            }
        }
        FPackageName::UnRegisterMountPoint(Mount, Directory);
    }
    virtual bool Update() override
    {
        FString Report;
        if (Stage == 0 || Stage == 2)
        {
            Job = MakeShared<FNewImportJob>(SourceFile, Session.ToSharedRef());
            Job->Destination = Mount.LeftChop(1);
            auto* P = Job->GetPipeline();
            P->MeshPipeline->bImportStaticMeshes = !bSkeletal;
            P->MeshPipeline->bImportSkeletalMeshes = bSkeletal && Stage == 0;
            P->MeshPipeline->bCreatePhysicsAsset = bSkeletal && Stage == 0;
            P->AnimationPipeline->bImportAnimations = bSkeletal;
            P->MaterialPipeline->bImportMaterials = false;
            if (Stage == 2)
            {
                Test->TestFalse(TEXT("纯动画未选骨架时不能预览"), Job->Preview(Report));
                P->CommonSkeletalMeshesAndAnimationsProperties->Skeleton = Skeleton.Get();
            }
            if (!Test->TestTrue(TEXT("真实 FBX 生成预览：") + Report, Job->Preview(Report))) { Test->AddError(Report); return true; }
            Test->TestFalse(TEXT("预览不产生待保存内容"), Session->HasPending());
            int32 Index = 0;
            for (auto& Target : Job->Targets)
            {
                Target.AssetName = FPackageName::ObjectPathToObjectName(Target.ClassPath) + FString::Printf(TEXT("_Named_%d_%d"), Stage, Index++);
                ObjectPaths.Add(Job->Destination / Target.SubPath / Target.AssetName + TEXT(".") + Target.AssetName);
            }
            if (!Test->TestTrue(TEXT("启动真实导入"), Job->Start(Report))) { Test->AddError(Report); return true; }
            WindowClosed = MakeShared<bool>(false);
            ImportWindow = ShowNewImportDialog(Job.ToSharedRef(), FSimpleDelegate::CreateLambda([Closed = WindowClosed] { *Closed = true; }));
            if (!Test->TestTrue(TEXT("非阻塞模态窗口打开后立即返回引擎循环"), ImportWindow.IsValid())) { return true; }
            ImportWindow->RequestDestroyWindow();
            Test->TestFalse(TEXT("正在导入不能关闭窗口"), *WindowClosed);
            Started = FPlatformTime::Seconds();
            ++Stage;
            return false;
        }
        if (Stage == 1 || Stage == 3)
        {
            if (!Job->HasImported() && !Job->Poll(Report))
            {
                if (FPlatformTime::Seconds() - Started > 180)
                {
                    Test->AddError(TEXT("真实导入超时"));
                    Started = FPlatformTime::Seconds();
                }
                return false;
            }
            Test->AddInfo(Report);
            ImportWindow->RequestDestroyWindow();
            ImportWindow.Reset();
            if (!Test->TestFalse(TEXT("成功导入未锁定保存"), Session->IsSaveBlocked())) { return true; }
            Test->TestTrue(TEXT("新增进入待保存会话"), Session->HasPending());
            auto Entries = Session->InspectPending(Report);
            if (!Test->TestTrue(TEXT("待保存清单可审阅：") + Report, Report.IsEmpty())) { return true; }
            for (const auto& Entry : Entries)
            {
                Test->TestTrue(TEXT("仅测试目录落盘"), Entry.Filename.StartsWith(Directory));
                if (Stage == 1) { Test->TestFalse(TEXT("导入没有自动写盘"), IFileManager::Get().FileExists(*Entry.Filename)); }
            }
            for (const auto& Row : Session->GetNewImportRows())
            {
                UObject* Object = Row->Asset->ObjectPath.ResolveObject();
                Test->TestTrue(TEXT("产物包含有效网格或动画数据"), Object && HasValidImportedData(Object));
                Test->TestTrue(TEXT("保留同源重导入元数据"), Object && ValidateReimportSupport(Object, 0, Report));
                if (USkeleton* Related = GetRelatedSkeleton(Object))
                {
                    if (!Skeleton) { Skeleton.Reset(Related); }
                    Test->TestEqual(TEXT("网格和动画共享指定骨架"), Related, Skeleton.Get());
                    Test->TestTrue(TEXT("Skeleton 使用自定义名称"), Related->GetName().StartsWith(TEXT("Skeleton_Named_")));
                }
            }
            if (!Test->TestTrue(TEXT("手动保存真实产物：") + Report, Session->SavePending(Report, &Entries))) { return true; }
            if (bSkeletal && Stage == 1) { Stage = 2; return false; }
            const auto Rows = Session->GetNewImportRows();
            for (const auto& Row : Rows) { Row->bSelected = true; }
            auto Plan = BuildReimportPlan(Rows);
            if (!Test->TestTrue(TEXT("新资产可准备重导入：") + Plan->Error, Plan->Error.IsEmpty())) { return true; }
            Session->BeginBatch(*Plan);
            Queue.Start(Rows, Plan);
            Stage = 4;
            return false;
        }
        if (Stage == 4)
        {
            Queue.Tick();
            if (Queue.IsRunning()) { return false; }
            Session->CompleteBatch(Queue.GetBatchResult());
            Test->TestTrue(TEXT("新建资产后续同源重导入成功"), Queue.GetBatchResult().IsCompleteSuccess());
            if (!Session->SavePending(Report)) { Test->AddError(Report); return true; }
            Job.Reset(); Session.Reset(); Skeleton.Reset();
            for (const FString& Path : ObjectPaths)
            {
                if (UObject* Object = FindObject<UObject>(nullptr, *Path)) { Object->ClearFlags(RF_Public | RF_Standalone); }
            }
            Stage = 5;
            return false;
        }
        CollectGarbage(RF_NoFlags);
        Test->TestTrue(TEXT("完成后可关闭并触发释放回调"), *WindowClosed);
        for (const FString& Path : ObjectPaths)
        {
            UObject* Object = LoadObject<UObject>(nullptr, *Path);
            Test->TestNotNull(TEXT("保存后从磁盘重读：") + Path, Object);
        }
        return true;
    }
private:
    FScopedDisableSourceControl DisableSourceControl;
    FAutomationTestBase* Test;
    bool bSkeletal;
    int32 Stage = 0;
    double Started = 0;
    FString Mount, Directory, SourceFile;
    TArray<FString> ObjectPaths;
    TSharedPtr<FImportAssistantSession> Session;
    TSharedPtr<FNewImportJob> Job;
    TStrongObjectPtr<USkeleton> Skeleton;
    TSharedPtr<SWindow> ImportWindow;
    TSharedRef<bool> WindowClosed = MakeShared<bool>(false);
    FReimportQueue Queue;
};
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FImportNewIntegrationTest, "ImportAssistant.NewImport.RealFbx", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FImportNewIntegrationTest::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
    Names.Add(TEXT("StaticMesh")); Commands.Add(TEXT("StaticMesh"));
    Names.Add(TEXT("SkeletalMeshAndAnimation")); Commands.Add(TEXT("Skeletal"));
}
bool FImportNewIntegrationTest::RunTest(const FString& Parameters)
{
    ADD_LATENT_AUTOMATION_COMMAND(FNewImportIntegrationCommand(this, Parameters == TEXT("Skeletal")));
    return true;
}
#endif
