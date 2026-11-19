#include "ImportAssistantImportPipeline.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/PackageName.h"
#include "Nodes/InterchangeFactoryBaseNode.h"

TArray<FImportAssistantImportTarget> UImportAssistantImportPipeline::CollectTargets(UInterchangeBaseNodeContainer* Container)
{
    TArray<FImportAssistantImportTarget> Result;
    Container->IterateNodesOfType<UInterchangeFactoryBaseNode>([&Result](const FString& Uid, UInterchangeFactoryBaseNode* Node)
    {
        UClass* Class = Node->GetObjectClass();
        FSoftObjectPath Reference;
        if (!Node->IsEnabled() || !Class || (Node->GetCustomReferenceObject(Reference) && !Reference.IsNull())) { return; }
        auto& Target = Result.AddDefaulted_GetRef();
        Target.NodeUid = Uid;
        Target.AssetName = Node->GetAssetName();
        Node->GetCustomSubPath(Target.SubPath);
        Target.ClassPath = Class->GetPathName();
    });
    Result.Sort([](const auto& A, const auto& B) { return A.ClassPath == B.ClassPath ? A.NodeUid < B.NodeUid : A.ClassPath < B.ClassPath; });
    return Result;
}

bool UImportAssistantImportPipeline::ValidateTargets(const FString& Destination, const TArray<FImportAssistantImportTarget>& Targets, FString& Error)
{
    Error.Reset();
    FText Reason;
    FString Filename;
    if (!FPackageName::IsValidLongPackageName(Destination / TEXT("Asset"), false, &Reason) ||
        !FPackageName::TryConvertLongPackageNameToFilename(Destination / TEXT("Asset"), Filename) ||
        Destination.StartsWith(TEXT("/Engine")) || Destination.StartsWith(TEXT("/Script")) || Destination.StartsWith(TEXT("/Temp")))
    {
        Error = TEXT("请选择 /Game 或已挂载的可写内容目录：") + Destination; return false;
    }
    if (Targets.IsEmpty()) { Error = TEXT("当前选项没有生成可新增的资产，请检查 FBX 内容与导入类型。"); return false; }
    auto& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    TSet<FName> Names;
    for (const auto& Target : Targets)
    {
        const FString Package = Destination / Target.SubPath / Target.AssetName;
        const FString ObjectPath = Package + TEXT(".") + Target.AssetName;
        if (Target.AssetName.IsEmpty() || Target.AssetName.Contains(TEXT("/")) || Target.SubPath.StartsWith(TEXT("/")) ||
            !FPackageName::IsValidLongPackageName(Package, false, &Reason) || !FPackageName::IsValidObjectPath(ObjectPath, &Reason))
        {
            Error = TEXT("资产名称或子目录无效：") + ObjectPath + TEXT("\n") + Reason.ToString(); return false;
        }
        if (Names.Contains(FName(Package))) { Error = TEXT("清单中存在重名：") + Package; return false; }
        Names.Add(FName(Package));
        TArray<FAssetData> Existing;
        Registry.GetAssetsByPackageName(FName(Package), Existing);
        if (!Existing.IsEmpty() || FindPackage(nullptr, *Package) || FPackageName::DoesPackageExist(Package))
        {
            Error = TEXT("新增不能覆盖已有资产或未保存包，请修改名称：") + Package; return false;
        }
    }
    return true;
}

bool UImportAssistantImportPipeline::ApplyTargets(UInterchangeBaseNodeContainer* Container, const FString& Destination,
    const TArray<FImportAssistantImportTarget>& Targets, FString& Error)
{
    const auto Actual = CollectTargets(Container);
    if (Actual.Num() != Targets.Num()) { Error = TEXT("导入产物发生变化，请重新预览。"); return false; }
    TMap<FString, FString> ReviewedClasses;
    for (const auto& Target : Targets) { ReviewedClasses.Add(Target.NodeUid, Target.ClassPath); }
    for (const auto& Item : Actual)
    {
        const FString* ReviewedClass = ReviewedClasses.Find(Item.NodeUid);
        if (!ReviewedClass || *ReviewedClass != Item.ClassPath)
        {
            Error = TEXT("导入产物发生变化，请重新预览：") + Item.AssetName; return false;
        }
    }
    if (!ValidateTargets(Destination, Targets, Error)) { return false; }
    for (const auto& Target : Targets)
    {
        auto* Node = Cast<UInterchangeFactoryBaseNode>(Container->GetFactoryNode(Target.NodeUid));
        Node->SetAssetName(Target.AssetName);
        Node->SetDisplayLabel(Target.AssetName);
        Node->SetCustomSubPath(Target.SubPath);
    }
    return true;
}

void UImportAssistantImportPipeline::ExecutePipeline(UInterchangeBaseNodeContainer* Container,
    const TArray<UInterchangeSourceData*>& Sources, const FString& Destination)
{
    Super::ExecutePipeline(Container, Sources, Destination);
    if (!bApplyReviewedTargets || IsReimportContext()) { return; }
    FString Error;
    if (!ApplyTargets(Container, Destination, Targets, Error))
    {
        AddMessage<UInterchangeResultError_Generic>()->Text = FText::FromString(Error);
        Container->IterateNodesOfType<UInterchangeFactoryBaseNode>([](const FString&, UInterchangeFactoryBaseNode* Node) { Node->SetEnabled(false); });
    }
}
