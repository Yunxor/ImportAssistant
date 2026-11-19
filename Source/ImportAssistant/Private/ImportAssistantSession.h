#pragma once

#include "ImportAssistantBatchResult.h"
#include "ImportAssistantWorkspace.h"
#include "HAL/FileManager.h"

namespace ImportAssistant
{
struct FImportSaveEntry
{
    FString PackageName;
    FString Filename;
    FString Batches;
    FWorkspaceFileState Workspace;
    uint64 Revision = 0;
};

class FImportAssistantSession
{
public:
    explicit FImportAssistantSession(TSharedRef<IImportWorkspace> InWorkspace = CreateImportWorkspace());
    void BeginBatch(const FReimportPlan& Plan);
    void CompleteBatch(const FUpdateBatchResult& Result);
    void BeginNewImport(const TArray<UObject*>& Dependencies);
    void CompleteNewImport(const FString& SourceFile, const TArray<UObject*>& Objects,
        const TArray<TWeakObjectPtr<UPackage>>& ChangedPackages, bool bSuccess);
    const TArray<FRowPtr>& GetNewImportRows() const { return NewImportRows; }
    bool HasPending() const;
    bool IsSaveBlocked() const { return !BlockReason.IsEmpty(); }
    const FString& GetBlockReason() const { return BlockReason; }
    FString GetSummary() const;
    TArray<FImportSaveEntry> InspectPending(FString& Error);
    FString CheckoutFiles(const TArray<FString>& Files);
    bool SavePending(FString& Report, const TArray<FImportSaveEntry>* ApprovedEntries = nullptr);
    TSharedRef<IImportWorkspace> GetWorkspace() const { return Workspace; }
    FString GetAssetSaveStatus(const FSoftObjectPath& Path) const;

private:
    struct FPendingPackage
    {
        TStrongObjectPtr<UPackage> Package;
        TArray<TStrongObjectPtr<UObject>> Objects;
        FString Filename;
        FString DiskFingerprint;
        TArray<TPair<FString, FFileStatData>> DiskFiles;
        TSet<int32> Batches;
        TSet<FSoftObjectPath> Owners;
        bool bAttributable = true;
    };
    void TrackPackage(UPackage* Package, bool bAttributable);
    TMap<FName, FPendingPackage> Pending;
    TMap<FSoftObjectPath, FString> SavedAssets;
    TArray<FRowPtr> AffectedRows;
    TSet<FSoftObjectPath> SuccessfulAssets;
    TSet<FName> NewBatchPackages;
    TSet<FName> NewImportDependencies;
    TArray<FRowPtr> NewImportRows;
    TSharedRef<IImportWorkspace> Workspace;
    FPackageRevisionTracker Revisions;
    FString BlockReason;
    int32 Batch = 0;
};
TSharedRef<FImportAssistantSession> GetImportAssistantSession();
void ShutdownImportAssistantSession();
}
