#pragma once

#include "ImportAssistantImportPipeline.h"
#include "InterchangeManager.h"
#include "HAL/FileManager.h"

namespace ImportAssistant
{
class FImportAssistantSession;

// 一次窗口只导入一个源文件，翻译预览与实际导入均交给官方模块。
class FNewImportJob
{
public:
    explicit FNewImportJob(const FString& InFilename, TSharedRef<FImportAssistantSession> InSession);
    ~FNewImportJob();
    bool Preview(FString& Report);
    bool Start(FString& Error);
    bool Poll(FString& Report);
    bool IsRunning() const { return Result.IsValid(); }
    bool HasImported() const { return bImported; }
    void InvalidatePreview() { bPreviewCurrent = false; }
    bool HasPreview() const { return bPreviewCurrent; }
    UImportAssistantImportPipeline* GetPipeline() const { return Pipeline.Get(); }
    const FString& GetFilename() const { return Filename; }
    FString Destination = TEXT("/Game");
    TArray<FImportAssistantImportTarget> Targets;

private:
    bool LoadSource(FString& Error);
    FString Filename;
    FFileStatData SourceStat;
    TSharedRef<FImportAssistantSession> Session;
    TStrongObjectPtr<UImportAssistantImportPipeline> Pipeline;
    TStrongObjectPtr<UInterchangeSourceData> Source;
    TStrongObjectPtr<UInterchangeBaseNodeContainer> Translated;
    UE::Interchange::FAssetImportResultPtr Result;
    TSet<TWeakObjectPtr<UPackage>> ChangedPackages;
    FCriticalSection DirtyMutex;
    TArray<TStrongObjectPtr<UObject>> Dependencies;
    FDelegateHandle DirtyHandle;
    bool bPreviewCurrent = false;
    bool bImported = false;
};
TSharedRef<SWidget> CreateNewImportWidget(TSharedRef<FNewImportJob> Job, TSharedRef<SWindow> Window);
TSharedPtr<SWindow> ShowNewImportDialog(TSharedRef<FNewImportJob> Job, FSimpleDelegate OnClosed);
}
