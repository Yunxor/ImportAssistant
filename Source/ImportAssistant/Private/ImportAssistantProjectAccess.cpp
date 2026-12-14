#include "ImportAssistantProjectAccess.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include "Windows/WindowsHWrapper.h"

namespace ImportAssistant
{
FImportProjectAccess::~FImportProjectAccess()
{
    if (Handle) { CloseHandle(Handle); }
}

bool FImportProjectAccess::Acquire(const FString& ProjectFile, bool bStandalone, FString& Error)
{
    const FString Directory = FPaths::GetPath(FPaths::ConvertRelativePathToFull(ProjectFile)) / TEXT("Saved/ImportAssistant");
    IFileManager::Get().MakeDirectory(*Directory, true);
    const FString Filename = Directory / TEXT("Workspace.lock");
    HANDLE Opened = CreateFileW(*Filename, bStandalone ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ,
        bStandalone ? 0 : FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (Opened == INVALID_HANDLE_VALUE)
    {
        Error = TEXT("无法取得工程访问锁，请关闭该工程的普通编辑器、独立工具和后台 UE 任务：") + Filename;
        return false;
    }
    Handle = Opened;
    return true;
}

bool CheckImportEditorProcesses(const FString& ProjectFile, FString& Error)
{
    const FString FullProject = FPaths::ConvertRelativePathToFull(ProjectFile).Replace(TEXT("\\"), TEXT("/")).ToLower();
    // ProcessCommandLineInformation 直接读取目标命令行，既不注入也不写入其他进程；无法读取则拒绝独立启动。
    using FQueryProcess = LONG (NTAPI*)(HANDLE, ULONG, void*, ULONG, ULONG*);
    const auto Query = reinterpret_cast<FQueryProcess>(FPlatformProcess::GetDllExport(GetModuleHandleW(L"ntdll.dll"), TEXT("NtQueryInformationProcess")));
    struct FUnicodeString { USHORT Length, MaximumLength; wchar_t* Buffer; };
    for (FPlatformProcess::FProcEnumerator It; It.MoveNext();)
    {
        const auto Info = It.GetCurrent();
        if (Info.GetPID() == FPlatformProcess::GetCurrentProcessId() || !Info.GetName().StartsWith(TEXT("UnrealEditor"))) { continue; }
        HANDLE Process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, false, Info.GetPID());
        ULONG Size = 0;
        if (Process && Query) { Query(Process, 60, nullptr, 0, &Size); }
        TArray<uint8> Data;
        Data.SetNumUninitialized(Size);
        const bool bRead = Process && Query && Size > 0 && Query(Process, 60, Data.GetData(), Size, &Size) >= 0;
        if (Process) { CloseHandle(Process); }
        if (!bRead) { Error = TEXT("无法确认后台 UE 进程所属工程，请先关闭其他 UE 进程"); return false; }
        const auto* Line = reinterpret_cast<const FUnicodeString*>(Data.GetData());
        FString Command(Line->Length / sizeof(wchar_t), Line->Buffer);
        Command.ReplaceInline(TEXT("\\"), TEXT("/"));
        if (Command.ToLower().Contains(FullProject))
        {
            Error = FString::Printf(TEXT("该工程仍有 UE 进程运行（PID %u），请先正常退出。"), Info.GetPID()); return false;
        }
    }
    return true;
}
}
