#pragma once

#include "CoreMinimal.h"

class UPackage;

namespace ImportAssistant
{
struct FWorkspaceFileState
{
    FString Description;
    FString Error;
    bool bNeedsCheckout = false;
    bool bCanCheckout = false;
    bool bCanSave = false;
};

// 同一接口用于生产 Provider 和独立测试替身，不实现新的版本管理协议。
class IImportWorkspace
{
public:
    virtual ~IImportWorkspace() = default;
    virtual FWorkspaceFileState Inspect(const FString& Filename) = 0;
    virtual bool Checkout(const FString& Filename, FString& Error) = 0;
    virtual bool Save(UPackage* Package, const FString& Filename, FString& Error) = 0;
};
TSharedRef<IImportWorkspace> CreateImportWorkspace();
void OpenImportSourceControlSettings();
}
