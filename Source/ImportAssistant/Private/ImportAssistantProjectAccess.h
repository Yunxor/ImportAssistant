#pragma once

#include "CoreMinimal.h"

namespace ImportAssistant
{
// 句柄生命周期覆盖整个进程会话；普通编辑器共享读锁，独立工具独占读写锁。
class FImportProjectAccess
{
public:
    ~FImportProjectAccess();
    bool Acquire(const FString& ProjectFile, bool bStandalone, FString& Error);
private:
    void* Handle = nullptr;
};
bool CheckImportEditorProcesses(const FString& ProjectFile, FString& Error);
}
