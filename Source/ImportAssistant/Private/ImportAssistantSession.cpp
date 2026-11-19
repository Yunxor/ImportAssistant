#include "ImportAssistantSession.h"

#include "AssetCompilingManager.h"
#include "ImportAssistantAssetAccess.h"
#include "ImportAssistantMatcher.h"
#include "Editor/EditorPerProjectUserSettings.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"

namespace ImportAssistant
{
namespace
{
TSharedPtr<FImportAssistantSession> SharedSession;
FString Fingerprint(const FString& Filename)
{
    FString Result;
    for (const FString& File : {Filename, FPaths::ChangeExtension(Filename, TEXT("uexp")), FPaths::ChangeExtension(Filename, TEXT("ubulk"))})
    {
        if (!IFileManager::Get().FileExists(*File)) { Result += TEXT("absent"); continue; }
        const FMD5Hash Hash = FMD5Hash::HashFile(*File);
        if (!Hash.IsValid()) { return {}; }
        Result += LexToString(Hash);
    }
    return Result;
}
}

FImportAssistantSession::FImportAssistantSession(TSharedRef<IImportWorkspace> InWorkspace) : Workspace(MoveTemp(InWorkspace)) {}

void FImportAssistantSession::TrackPackage(UPackage* Package, bool bAttributable)
{
    if (!Package || Package == GetTransientPackage()) { return; }
    const FName Key = Package->GetFName();
    if (auto* Existing = Pending.Find(Key))
    {
        Existing->Batches.Add(Batch);
        Existing->bAttributable &= bAttributable;
        // 同包可能在后续导入中创建新的资产对象，不能只保留第一次预检时的对象集合。
        ForEachObjectWithPackage(Package, [Existing](UObject* Object)
        {
            if (Object->IsAsset() && !Existing->Objects.ContainsByPredicate([Object](const auto& Ref) { return Ref.Get() == Object; }))
            {
                Existing->Objects.Emplace(Object);
            }
            return true;
        }, EGetObjectsFlags::None);
        return;
    }
    auto& Entry = Pending.Add(Key);
    Entry.Package.Reset(Package);
    Revisions.Watch(Package);
    Entry.bAttributable = bAttributable && !Package->ContainsMap() && FPackageName::IsValidLongPackageName(Package->GetName());
    Entry.bAttributable &= FPackageName::TryConvertLongPackageNameToFilename(Package->GetName(), Entry.Filename, FPackageName::GetAssetPackageExtension());
    if (Entry.Filename.IsEmpty()) { Entry.bAttributable = false; return; }
    Entry.Filename = FPaths::ConvertRelativePathToFull(Entry.Filename);
    Entry.DiskFingerprint = Fingerprint(Entry.Filename);
    for (const FString& File : {Entry.Filename, FPaths::ChangeExtension(Entry.Filename, TEXT("uexp")), FPaths::ChangeExtension(Entry.Filename, TEXT("ubulk"))})
    {
        Entry.DiskFiles.Emplace(File, IFileManager::Get().GetStatData(*File));
    }
    Entry.Batches.Add(Batch);
    ForEachObjectWithPackage(Package, [&Entry](UObject* Object)
    {
        if (Object->IsAsset()) { Entry.Objects.Emplace(Object); }
        return true;
    }, EGetObjectsFlags::None);
}

void FImportAssistantSession::BeginBatch(const FReimportPlan& Plan)
{
    ++Batch;
    NewBatchPackages.Reset();
    for (const auto& Pair : Plan.Items)
    {
        SavedAssets.Remove(Pair.Key);
        AffectedRows.AddUnique(Pair.Value.Row);
        for (const auto& Package : Pair.Value.Packages)
        {
            if (Package.IsValid() && !Pending.Contains(Package->GetFName())) { NewBatchPackages.Add(Package->GetFName()); }
            TrackPackage(Package.Get(), true);
            if (Package.IsValid())
            {
                if (auto* Entry = Pending.Find(Package->GetFName())) { Entry->Owners.Add(Pair.Key); }
            }
        }
    }
}

void FImportAssistantSession::CompleteBatch(const FUpdateBatchResult& Result)
{
    TSet<FName> StartedPackages;
    for (const auto& Item : Result.Items)
    {
        if (!Item.bStartedImport) { continue; }
        if (Item.Outcome == EUpdateOutcome::Succeeded && Item.Row) { SuccessfulAssets.Add(Item.Row->Asset->ObjectPath); }
        for (const auto& Package : Item.Packages)
        {
            TrackPackage(Package.Get(), true);
            if (Package.IsValid())
            {
                StartedPackages.Add(Package->GetFName());
                if (auto* Entry = Pending.Find(Package->GetFName()); Entry && Item.Row) { Entry->Owners.Add(Item.Row->Asset->ObjectPath); }
            }
        }
        for (const auto& Package : Item.UnattributedPackages)
        {
            TrackPackage(Package.Get(), false);
            if (Package.IsValid()) { StartedPackages.Add(Package->GetFName()); }
        }
    }
    // 预检中加载的原有脏依赖不能因缺文件/未执行被误认为成功更新的待保存内容。
    for (FName Package : NewBatchPackages) { if (!StartedPackages.Contains(Package)) { Pending.Remove(Package); } }
    NewBatchPackages.Reset();
    if (Result.HasStartedImport() && !Result.IsCompleteSuccess())
    {
        BlockReason = TEXT("累计未保存的更新中有导入失败、取消或未完成的内容；禁止保存全部待保存内容。请丢弃内存修改并重新打开工程/独立工具。");
    }
    for (auto It = Pending.CreateIterator(); It; ++It)
    {
        if (!It.Value().Package->IsDirty()) { It.RemoveCurrent(); }
    }
}

bool FImportAssistantSession::HasPending() const { return !Pending.IsEmpty() || IsSaveBlocked(); }

void FImportAssistantSession::BeginNewImport(const TArray<UObject*>& Dependencies)
{
    ++Batch;
    NewImportDependencies.Reset();
    NewBatchPackages.Reset();
    for (UObject* Object : Dependencies)
    {
        UPackage* Package = Object->GetPackage();
        if (!Pending.Contains(Package->GetFName())) { NewBatchPackages.Add(Package->GetFName()); }
        NewImportDependencies.Add(Package->GetFName());
        TrackPackage(Package, true);
    }
}

void FImportAssistantSession::CompleteNewImport(const FString& SourceFile, const TArray<UObject*>& Objects,
    const TArray<TWeakObjectPtr<UPackage>>& ChangedPackages, bool bSuccess)
{
    TSet<FName> Attributed = NewImportDependencies;
    TSet<FName> Changed;
    TSet<FSoftObjectPath> Owners;
    for (UObject* Object : Objects)
    {
        Attributed.Add(Object->GetPackage()->GetFName());
        TrackPackage(Object->GetPackage(), true);
        if (!IsSupportedFbxAsset(Object)) { continue; }
        auto Row = MakeShared<FMatchRow>();
        Row->File = SourceFile;
        Row->Asset = MakeRecord(FAssetData(Object), GetDefault<UEditorPerProjectUserSettings>()->DataSourceFolder.Path);
        Row->SourceIndex = Row->Asset->Sources.IsEmpty() ? INDEX_NONE : 0;
        Row->Reason = EMatchReason::Exact;
        Row->Status = bSuccess ? TEXT("新增成功，尚未保存") : TEXT("新增未完整完成，禁止保存");
        Row->ReasonTooltip = TEXT("由当前 FBX 新增导入；保留本次结果，不受检索目录与类型筛选影响。");
        NewImportRows.Add(Row);
        AffectedRows.Add(Row);
        Owners.Add(Row->Asset->ObjectPath);
        if (bSuccess) { SuccessfulAssets.Add(Row->Asset->ObjectPath); }
    }
    bool bUnattributed = false;
    for (const auto& Weak : ChangedPackages)
    {
        if (UPackage* Package = Weak.Get(); Package && Package->IsDirty())
        {
            const bool bKnown = Attributed.Contains(Package->GetFName());
            Changed.Add(Package->GetFName());
            TrackPackage(Package, bKnown);
            bUnattributed |= !bKnown;
        }
    }
    for (FName Name : NewBatchPackages) { if (!Changed.Contains(Name)) { Pending.Remove(Name); } }
    for (auto& Pair : Pending) { if (Pair.Value.Batches.Contains(Batch)) { Pair.Value.Owners.Append(Owners); } }
    if ((!bSuccess && (!Objects.IsEmpty() || !Changed.IsEmpty())) || bUnattributed)
    {
        BlockReason = TEXT("新增导入未完整成功或存在无法归属的修改；禁止保存累计待保存内容。请检查日志并重新打开工程/独立工具。");
    }
    for (auto It = Pending.CreateIterator(); It; ++It) { if (!It.Value().Package->IsDirty()) { It.RemoveCurrent(); } }
    NewBatchPackages.Reset();
    NewImportDependencies.Reset();
}

FString FImportAssistantSession::GetSummary() const
{
    return IsSaveBlocked() ? BlockReason : FString::Printf(TEXT("待保存 %d 个包（含关联依赖）；导入和更新不自动保存或签出。"), Pending.Num());
}

TArray<FImportSaveEntry> FImportAssistantSession::InspectPending(FString& Error)
{
    Error = BlockReason;
    TArray<FImportSaveEntry> Result;
    TArray<UObject*> CompileObjects;
    TSet<FName> ChangedOnDisk;
    for (auto& Pair : Pending)
    {
        auto& Entry = Pair.Value;
        // 先核对磁盘，再补齐包对象；不能先载入外部改坏的包，再报告版本变化。
        if (Entry.DiskFingerprint.IsEmpty() || Fingerprint(Entry.Filename) != Entry.DiskFingerprint)
        {
            ChangedOnDisk.Add(Pair.Key); continue;
        }
        Entry.Package->FullyLoad();
        ForEachObjectWithPackage(Entry.Package.Get(), [&Entry](UObject* Object)
        {
            if (Object->IsAsset() && !Entry.Objects.ContainsByPredicate([Object](const auto& Ref) { return Ref.Get() == Object; }))
            {
                Entry.Objects.Emplace(Object);
            }
            return true;
        }, EGetObjectsFlags::None);
        for (const auto& Object : Entry.Objects) { CompileObjects.Add(Object.Get()); }
    }
    FAssetCompilingManager::Get().FinishCompilationForObjects(CompileObjects);
    for (const auto& Pair : Pending)
    {
        const auto& PendingEntry = Pair.Value;
        if (!PendingEntry.Package->IsDirty()) { continue; }
        FImportSaveEntry& Entry = Result.AddDefaulted_GetRef();
        Entry.PackageName = Pair.Key.ToString();
        Entry.Revision = Revisions.Get(PendingEntry.Package.Get());
        Entry.Filename = PendingEntry.Filename;
        TArray<int32> Batches = PendingEntry.Batches.Array();
        Batches.Sort();
        for (int32 Id : Batches) { Entry.Batches += FString::Printf(TEXT("%d "), Id); }
        if (!Entry.Filename.IsEmpty()) { Entry.Workspace = Workspace->Inspect(Entry.Filename); }
        if (PendingEntry.Package->GetFName() != Pair.Key) { Error += TEXT("\n包已改名，请重新打开工程后再执行：") + Entry.PackageName; }
        if (!PendingEntry.bAttributable) { Error += TEXT("\n无法确认包归属，禁止保存：") + Entry.PackageName; }
        if (ChangedOnDisk.Contains(Pair.Key)) { Error += TEXT("\n磁盘版本发生变化：") + Entry.Filename; }
        if (!Entry.Workspace.bCanSave) { Error += TEXT("\n") + Entry.Filename + TEXT("：") + Entry.Workspace.Error; }
    }
    Result.Sort([this](const FImportSaveEntry& A, const FImportSaveEntry& B)
    {
        const auto IsTarget = [this](const FString& Name)
        {
            return AffectedRows.ContainsByPredicate([&Name](const auto& Row) { return Row->Asset->PackageName == Name; });
        };
        const bool bA = IsTarget(A.PackageName), bB = IsTarget(B.PackageName);
        return bA != bB ? !bA : A.PackageName < B.PackageName;
    });
    return Result;
}

FString FImportAssistantSession::CheckoutFiles(const TArray<FString>& Files)
{
    FString Report;
    for (const FString& File : Files)
    {
        FString Error;
        const bool bSuccess = Workspace->Checkout(File, Error);
        Report += (bSuccess ? TEXT("已就绪：") : TEXT("签出失败：")) + File + TEXT(" ") + Error + TEXT("\n");
    }
    return Report;
}

bool FImportAssistantSession::SavePending(FString& Report, const TArray<FImportSaveEntry>* ApprovedEntries)
{
    // 确认后再完整预检；任何一项未通过时，不开始写入任何包。
    auto Entries = InspectPending(Report);
    if (!Report.IsEmpty()) { return false; }
    if (ApprovedEntries && (ApprovedEntries->Num() != Entries.Num() || Entries.ContainsByPredicate([ApprovedEntries](const FImportSaveEntry& Entry)
        {
            const auto* Approved = ApprovedEntries->FindByPredicate([&Entry](const FImportSaveEntry& Item) { return Item.PackageName == Entry.PackageName; });
            return !Approved || Approved->Revision != Entry.Revision;
        })))
    {
        Report = TEXT("确认期间待保存清单或包内容发生变化，请重新审阅。"); return false;
    }
    TSet<FSoftObjectPath> SavedOwners;
    bool bSuccess = true;
    for (const auto& Entry : Entries)
    {
        auto& PendingEntry = Pending.FindChecked(FName(Entry.PackageName));
        FString Error;
        const bool bDiskChanged = PendingEntry.DiskFiles.ContainsByPredicate([](const auto& Baseline)
        {
            const auto Current = IFileManager::Get().GetStatData(*Baseline.Key);
            return Current.bIsValid != Baseline.Value.bIsValid || Current.FileSize != Baseline.Value.FileSize || Current.ModificationTime != Baseline.Value.ModificationTime;
        });
        const auto State = Workspace->Inspect(Entry.Filename);
        if (bDiskChanged || !State.bCanSave || Revisions.Get(PendingEntry.Package.Get()) != Entry.Revision)
        {
            Report += TEXT("保存期间状态发生变化，后续未执行：") + Entry.PackageName + TEXT(" ") + State.Error + TEXT("\n");
            bSuccess = false; break;
        }
        if (!Workspace->Save(PendingEntry.Package.Get(), Entry.Filename, Error))
        {
            Report += TEXT("保存失败，后续未执行：") + Entry.PackageName + TEXT(" ") + Error + TEXT("\n"); bSuccess = false; break;
        }
        SavedOwners.Append(PendingEntry.Owners);
        Report += TEXT("已保存：") + Entry.PackageName + TEXT("\n");
        Pending.Remove(FName(Entry.PackageName));
    }
    for (const FRowPtr& Row : AffectedRows)
    {
        const auto Path = Row->Asset->ObjectPath;
        if (!SuccessfulAssets.Contains(Path)) { continue; }
        bool bRemaining = false;
        for (const auto& Pair : Pending) { if (Pair.Value.Owners.Contains(Path)) { bRemaining = true; break; } }
        if (SavedOwners.Contains(Path) && !bRemaining)
        {
            SavedAssets.Add(Path, TEXT("已保存目标及本次确认的关联包"));
            Row->Status = SavedAssets.FindChecked(Path);
        }
        else if (SavedOwners.Contains(Path))
        {
            Row->Status = TEXT("部分包已保存，关联包仍未保存；请查看保存报告并重试");
        }
    }
    for (auto It = Pending.CreateIterator(); It; ++It) { if (!It.Value().Package->IsDirty()) { It.RemoveCurrent(); } }
    if (Pending.IsEmpty()) { AffectedRows.Reset(); SuccessfulAssets.Reset(); }
    if (!bSuccess)
    {
        for (const auto& Pair : Pending) { Report += TEXT("未保存：") + Pair.Key.ToString() + TEXT("\n"); }
    }
    if (Report.IsEmpty()) { Report = TEXT("没有需要保存的脏包。"); }
    return bSuccess;
}

FString FImportAssistantSession::GetAssetSaveStatus(const FSoftObjectPath& Path) const { return SavedAssets.FindRef(Path); }
TSharedRef<FImportAssistantSession> GetImportAssistantSession()
{
    if (!SharedSession) { SharedSession = MakeShared<FImportAssistantSession>(); }
    return SharedSession.ToSharedRef();
}
void ShutdownImportAssistantSession() { SharedSession.Reset(); }
}
