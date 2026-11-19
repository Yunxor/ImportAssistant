#include "ImportAssistantNewImport.h"

#include "ImportAssistantSession.h"
#include "Animation/Skeleton.h"
#include "Editor.h"
#include "InterchangeGenericAnimationPipeline.h"
#include "InterchangeGenericMeshPipeline.h"
#include "Misc/Paths.h"
#include "Misc/ScopedSlowTask.h"
#include "Misc/ScopeLock.h"
#include "PhysicsEngine/PhysicsAsset.h"

namespace ImportAssistant
{
FNewImportJob::FNewImportJob(const FString& InFilename, TSharedRef<FImportAssistantSession> InSession)
    : Filename(InFilename), Session(InSession), Pipeline(NewObject<UImportAssistantImportPipeline>())
{
    FInterchangePipelineContextParams Context;
    Context.ContextType = EInterchangePipelineContext::AssetImport;
    Pipeline->AdjustSettingsForContext(Context);
}

FNewImportJob::~FNewImportJob()
{
    UPackage::PackageMarkedDirtyEvent.Remove(DirtyHandle);
}

bool FNewImportJob::LoadSource(FString& Error)
{
    const auto CurrentStat = IFileManager::Get().GetStatData(*Filename);
    if (!CurrentStat.bIsValid || !FPaths::GetExtension(Filename).Equals(TEXT("fbx"), ESearchCase::IgnoreCase))
    {
        Error = TEXT("FBX 文件不存在或扩展名无效：") + Filename; return false;
    }
    if (Translated && CurrentStat.FileSize == SourceStat.FileSize && CurrentStat.ModificationTime == SourceStat.ModificationTime) { return true; }
    FScopedSlowTask SlowTask(1, FText::FromString(TEXT("读取 FBX 内容…")));
    SlowTask.MakeDialog();
    Source.Reset(UInterchangeManager::CreateSourceData(Filename));
    UE::Interchange::FScopedTranslator Translator(Source.Get());
    if (!Translator.GetTranslator()) { Error = TEXT("没有可用的官方 FBX Interchange 翻译器，请检查 Interchange 插件及 FBX 开关。"); return false; }
    TStrongObjectPtr<UInterchangeResultsContainer> Messages(NewObject<UInterchangeResultsContainer>());
    Translator.GetTranslator()->SetResultsContainer(Messages.Get());
    Translated.Reset(NewObject<UInterchangeBaseNodeContainer>());
    if (!Translator.GetTranslator()->Translate(*Translated))
    {
        Translated.Reset(); Error = TEXT("FBX 内容解析失败。");
        for (auto* Message : Messages->GetResults()) { Error += TEXT("\n") + Message->GetText().ToString(); }
        return false;
    }
    SourceStat = CurrentStat;
    Pipeline->FilterPropertiesFromTranslatedData(Translated.Get());
    return true;
}

bool FNewImportJob::Preview(FString& Report)
{
    bPreviewCurrent = false;
    if (GEditor && GEditor->PlayWorld) { Report = TEXT("请先结束 PIE，再新增导入。"); return false; }
    if (UInterchangeManager::IsImporting()) { Report = TEXT("请等待正在进行的 UE 导入完成。"); return false; }
    if (!LoadSource(Report)) { return false; }
    auto* Shared = Pipeline->CommonSkeletalMeshesAndAnimationsProperties.Get();
    if (!Pipeline->MeshPipeline->bImportStaticMeshes && !Pipeline->MeshPipeline->bImportSkeletalMeshes && !Pipeline->AnimationPipeline->bImportAnimations)
    {
        Report = TEXT("请至少勾选一种导入内容。"); return false;
    }
    Shared->bImportOnlyAnimations = !Pipeline->MeshPipeline->bImportStaticMeshes && !Pipeline->MeshPipeline->bImportSkeletalMeshes &&
        Pipeline->AnimationPipeline->bImportAnimations;
    if (Pipeline->AnimationPipeline->bImportAnimations && !Pipeline->MeshPipeline->bImportSkeletalMeshes && !Shared->IsSkeletonValid())
    {
        Report = TEXT("单独导入 AnimSequence 必须选择现有 Skeleton；如需新建骨架，请同时导入 SkeletalMesh。"); return false;
    }
    TOptional<FText> Reason;
    if (!Pipeline->IsSettingsAreValid(Reason)) { Report = Reason.IsSet() ? Reason->ToString() : TEXT("官方导入参数校验失败。"); return false; }
    TStrongObjectPtr<UImportAssistantImportPipeline> PreviewPipeline(DuplicateObject(Pipeline.Get(), GetTransientPackage()));
    TStrongObjectPtr<UInterchangeBaseNodeContainer> Container(DuplicateObject(Translated.Get(), GetTransientPackage()));
    TStrongObjectPtr<UInterchangeResultsContainer> Messages(NewObject<UInterchangeResultsContainer>());
    PreviewPipeline->SetResultsContainer(Messages.Get());
    PreviewPipeline->ScriptedExecutePipeline(Container.Get(), {Source.Get()}, Destination);
    Report.Reset();
    bool bError = false;
    for (auto* Message : Messages->GetResults())
    {
        Report += Message->GetText().ToString() + TEXT("\n");
        bError |= Message->GetResultType() == EInterchangeResultType::Error;
    }
    if (bError) { return false; }
    auto NewTargets = UImportAssistantImportPipeline::CollectTargets(Container.Get());
    for (auto& Target : NewTargets)
    {
        if (auto* Previous = Targets.FindByPredicate([&Target](const auto& Item) { return Item.NodeUid == Target.NodeUid; }))
        {
            Target.AssetName = Previous->AssetName;
        }
    }
    Targets = MoveTemp(NewTargets);
    Dependencies.Reset();
    if (UPhysicsAsset* Physics = Pipeline->MeshPipeline->PhysicsAsset.LoadSynchronous()) { Dependencies.Emplace(Physics); }
    if (USkeleton* Skeleton = Shared->Skeleton.LoadSynchronous())
    {
        Dependencies.Emplace(Skeleton);
        Report += TEXT("使用现有 Skeleton：") + Skeleton->GetPathName() + TEXT("\n导入可能修改其骨骼或曲线数据，将纳入待保存清单。") +
            (Skeleton->GetPackage()->IsDirty() ? TEXT("当前已有未保存修改。\n") : TEXT("\n"));
    }
    Report += FString::Printf(TEXT("预览 %d 个新资产；可修改下方名称与子目录。点击“导入”仅创建内存资产，之后手动保存。"), Targets.Num());
    bPreviewCurrent = !Targets.IsEmpty();
    return bPreviewCurrent;
}

bool FNewImportJob::Start(FString& Error)
{
    if (!bPreviewCurrent || bImported || Result) { Error = TEXT("请先生成最新资产清单。"); return false; }
    if (Session->IsSaveBlocked()) { Error = Session->GetBlockReason(); return false; }
    if ((GEditor && GEditor->PlayWorld) || UInterchangeManager::IsImporting()) { Error = TEXT("PIE 或其他导入正在运行，请结束后重试。"); return false; }
    const auto CurrentStat = IFileManager::Get().GetStatData(*Filename);
    if (!CurrentStat.bIsValid || CurrentStat.FileSize != SourceStat.FileSize || CurrentStat.ModificationTime != SourceStat.ModificationTime)
    {
        InvalidatePreview(); Error = TEXT("FBX 在预览后已变化，请重新生成清单。"); return false;
    }
    if (!UImportAssistantImportPipeline::ValidateTargets(Destination, Targets, Error)) { return false; }
    TArray<UObject*> Existing;
    for (const auto& Object : Dependencies) { Existing.Add(Object.Get()); }
    Session->BeginNewImport(Existing);
    DirtyHandle = UPackage::PackageMarkedDirtyEvent.AddLambda([this](UPackage* Package, bool)
    {
        FScopeLock Lock(&DirtyMutex);
        if (Package != GetTransientPackage() && !Package->HasAnyFlags(RF_Transient)) { ChangedPackages.Add(Package); }
    });
    Pipeline->Targets = Targets;
    Pipeline->bApplyReviewedTargets = true;
    FImportAssetParameters Parameters;
    Parameters.bIsAutomated = true;
    Parameters.bReplaceExisting = false;
    Parameters.OverridePipelines.Add(FSoftObjectPath(Pipeline.Get()));
    Result = UInterchangeManager::GetInterchangeManager().ImportAssetAsync(Destination, Source.Get(), Parameters);
    Error = TEXT("正在导入；完成前请保留此窗口。资产不会自动保存。");
    return true;
}

bool FNewImportJob::Poll(FString& Report)
{
    if (!Result || Result->GetStatus() == UE::Interchange::FImportResult::EStatus::InProgress) { return false; }
    UPackage::PackageMarkedDirtyEvent.Remove(DirtyHandle);
    DirtyHandle.Reset();
    Report.Reset();
    const auto& Objects = Result->GetImportedObjects();
    bool bSuccess = !Objects.IsEmpty() && Result->GetStatus() == UE::Interchange::FImportResult::EStatus::Done;
    for (auto* Message : Result->GetResults()->GetResults())
    {
        Report += Message->GetText().ToString() + TEXT("\n");
        bSuccess &= Message->GetResultType() != EInterchangeResultType::Error;
    }
    for (const auto& Target : Targets)
    {
        const FString Package = Destination / Target.SubPath / Target.AssetName;
        const bool bCreated = Objects.ContainsByPredicate([&Package](const UObject* Object) { return Object->GetPackage()->GetName() == Package; });
        if (!bCreated) { bSuccess = false; Report += TEXT("未完成：") + Package + TEXT("\n"); }
    }
    TArray<TWeakObjectPtr<UPackage>> Changed;
    { FScopeLock Lock(&DirtyMutex); Changed = ChangedPackages.Array(); }
    Session->CompleteNewImport(Filename, Objects, Changed, bSuccess);
    bSuccess &= !Session->IsSaveBlocked();
    for (auto* Object : Objects) { Report += TEXT("新增：") + Object->GetPathName() + TEXT("\n"); }
    Report += bSuccess ? TEXT("导入完成，尚未保存。关闭本窗口后使用“保存待保存资产…”。") :
        TEXT("导入未完整成功，请查看以上诊断。已经产生的内存修改不会自动回滚。\n") + Session->GetSummary();
    bImported = true;
    bPreviewCurrent = false;
    Result.Reset();
    return true;
}
}
