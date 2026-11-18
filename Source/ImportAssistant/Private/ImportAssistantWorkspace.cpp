#include "ImportAssistantWorkspace.h"

#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlState.h"
#include "SourceControlOperations.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace ImportAssistant
{
class FImportWorkspace : public IImportWorkspace
{
public:
    virtual FWorkspaceFileState Inspect(const FString& Filename) override
    {
        FWorkspaceFileState Result;
        auto& Module = ISourceControlModule::Get();
        const bool bExists = IFileManager::Get().FileExists(*Filename);
        bool bWritable = !bExists || !IFileManager::Get().IsReadOnly(*Filename);
        for (const TCHAR* Extension : {TEXT("uexp"), TEXT("ubulk")})
        {
            const FString Sidecar = FPaths::ChangeExtension(Filename, Extension);
            bWritable &= !IFileManager::Get().FileExists(*Sidecar) || !IFileManager::Get().IsReadOnly(*Sidecar);
        }
        if (!Module.IsEnabled())
        {
            Result.bCanSave = bWritable;
            Result.Description = TEXT("未启用版本管理");
            if (!bWritable) { Result.Error = TEXT("文件只读，请先连接版本管理并手动签出"); }
            return Result;
        }
        auto& Provider = Module.GetProvider();
        Result.Description = Provider.GetName().ToString();
        if (!Provider.IsAvailable()) { Result.Error = TEXT("版本管理未连接，请打开版本管理设置"); return Result; }
        auto State = Provider.GetState(Filename, EStateCacheUsage::ForceUpdate);
        if (!State || State->IsUnknown()) { Result.Error = TEXT("无法确认文件版本管理状态"); return Result; }
        Result.Description += TEXT("：") + State->GetDisplayName().ToString();
        if (State->IsDeleted() || State->IsConflicted() || (State->IsSourceControlled() && !State->IsCurrent()))
        {
            Result.Error = TEXT("文件已删除、存在冲突或不是工作区最新版本"); return Result;
        }
        if (State->IsCheckedOutOther()) { Result.Error = TEXT("文件已由其他用户签出"); return Result; }
        Result.bNeedsCheckout = State->IsSourceControlled() && Provider.UsesCheckout() && !State->IsCheckedOut() && !State->IsAdded();
        Result.bCanCheckout = Result.bNeedsCheckout && State->CanCheckout();
        Result.bCanSave = !Result.bNeedsCheckout && bWritable;
        if (Result.bNeedsCheckout) { Result.Error = TEXT("需要先手动签出"); }
        else if (!bWritable) { Result.Error = TEXT("文件只读，不修改文件属性"); }
        return Result;
    }

    virtual bool Checkout(const FString& Filename, FString& Error) override
    {
        auto State = Inspect(Filename);
        if (!State.bNeedsCheckout) { Error = State.Error; return State.bCanSave; }
        if (!State.bCanCheckout) { Error = State.Error; return false; }
        auto& Provider = ISourceControlModule::Get().GetProvider();
        const bool bSuccess = Provider.Execute(ISourceControlOperation::Create<FCheckOut>(), Filename) == ECommandResult::Succeeded;
        auto Updated = Inspect(Filename);
        Error = bSuccess ? Updated.Error : TEXT("Provider 签出失败：") + Filename;
        return bSuccess && Updated.bCanSave;
    }

    virtual bool Save(UPackage* Package, const FString& Filename, FString& Error) override
    {
        // 直接保存已确认的单个包，不能使用会隐式签出的 SavePackages/SaveAll。
        FSavePackageArgs Args;
        Args.TopLevelFlags = RF_Public | RF_Standalone;
        const bool bSaved = UPackage::SavePackage(Package, nullptr, *Filename, Args);
        if (!bSaved) { Error = TEXT("保存失败：") + Filename; }
        return bSaved;
    }
};

TSharedRef<IImportWorkspace> CreateImportWorkspace() { return MakeShared<FImportWorkspace>(); }
void OpenImportSourceControlSettings()
{
    ISourceControlModule::Get().ShowLoginDialog(FSourceControlLoginClosed(), ELoginWindowMode::Modal, EOnLoginWindowStartup::PreserveProvider);
}
}
