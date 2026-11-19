#pragma once

#include "InterchangeGenericAssetsPipeline.h"
#include "ImportAssistantImportPipeline.generated.h"

USTRUCT()
struct FImportAssistantImportTarget
{
    GENERATED_BODY()
    UPROPERTY() FString NodeUid;
    UPROPERTY() FString AssetName;
    UPROPERTY() FString SubPath;
    UPROPERTY() FString ClassPath;
};

// 使用官方管线生成依赖，只在资产创建前应用已审阅的名称；重导入时保留引擎原有行为。
UCLASS()
class UImportAssistantImportPipeline : public UInterchangeGenericAssetsPipeline
{
    GENERATED_BODY()
public:
    UPROPERTY() TArray<FImportAssistantImportTarget> Targets;
    UPROPERTY() bool bApplyReviewedTargets = false;
    static TArray<FImportAssistantImportTarget> CollectTargets(UInterchangeBaseNodeContainer* Container);
    static bool ValidateTargets(const FString& Destination, const TArray<FImportAssistantImportTarget>& Targets, FString& Error);
    static bool ApplyTargets(UInterchangeBaseNodeContainer* Container, const FString& Destination,
        const TArray<FImportAssistantImportTarget>& Targets, FString& Error);
protected:
    virtual void ExecutePipeline(UInterchangeBaseNodeContainer* Container, const TArray<UInterchangeSourceData*>& Sources, const FString& Destination) override;
};
