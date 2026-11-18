#pragma once

#include "ImportAssistantAssetState.h"

namespace ImportAssistant
{
enum class EUpdateOutcome : uint8 { Succeeded, Failed, Cancelled, NotExecuted };

struct FUpdateItemResult
{
    FRowPtr Row;
    EUpdateOutcome Outcome = EUpdateOutcome::Failed;
    bool bStartedImport = false;
    TArray<TWeakObjectPtr<UPackage>> Packages;
    TArray<TWeakObjectPtr<UPackage>> UnattributedPackages;
    TArray<TStrongObjectPtr<UObject>> RetainedObjects;
};

struct FUpdateBatchResult
{
    TArray<FUpdateItemResult> Items;
    bool bCancelled = false;
    bool HasStartedImport() const;
    bool IsCompleteSuccess() const;
};
}
