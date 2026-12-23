#include <windows.h>
#include "ui/ConsoleLog.h"
#include <tlhelp32.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "app/Application.h"
#include "app/InstanceHandoff.h"
#include "app/Uninstall.h"

namespace {



DWORD RestartParentId(const wchar_t* commandLine) {
    if (commandLine == nullptr) return 0;
    const std::wstring command(commandLine);
    constexpr wchar_t marker[] = L"--wait-for-pid ";
    const size_t start = command.find(marker);
    if (start == std::wstring::npos) return 0;
    const wchar_t* value = command.c_str() + start + (sizeof(marker) / sizeof(marker[0])) - 1;
    wchar_t* end = nullptr;
    const unsigned long parsed = std::wcstoul(value, &end, 10);
    return end == value ? 0 : static_cast<DWORD>(parsed);
}

void ClearRocketSwapProxy() {
    // The helper may legitimately outlive an app restart while the game is
    // open. Recover only an abandoned endpoint, never an active session.
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W entry{sizeof(entry)};
    bool helperRunning = false;
    for (BOOL more = Process32FirstW(snapshot, &entry); more;
         more = Process32NextW(snapshot, &entry)) {
        if (_wcsicmp(entry.szExeFile, L"RocketSwap.NameSpoofBridge.exe") == 0) {
            helperRunning = true;
            break;
        }
    }
    CloseHandle(snapshot);
    if (helperRunning) return;
    HKEY key{};
    constexpr wchar_t path[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings";
    if (RegOpenKeyExW(HKEY_CURRENT_USER, path, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &key) != ERROR_SUCCESS)
        return;
    wchar_t server[256]{};
    DWORD type = 0, bytes = sizeof(server);
    const bool owned = RegQueryValueExW(key, L"ProxyServer", nullptr, &type,
                                        reinterpret_cast<BYTE*>(server), &bytes) == ERROR_SUCCESS &&
                       (type == REG_SZ || type == REG_EXPAND_SZ) &&
                       (_wcsicmp(server, L"127.0.0.1:8866") == 0 ||
                        _wcsicmp(server, L"localhost:8866") == 0);
    if (owned) {
        const DWORD disabled = 0;
        RegSetValueExW(key, L"ProxyEnable", 0, REG_DWORD,
                       reinterpret_cast<const BYTE*>(&disabled), sizeof(disabled));
        RegDeleteValueW(key, L"ProxyServer");
    }
    RegCloseKey(key);
    if (!owned) return;
    using InternetSetOptionFn = BOOL(WINAPI*)(void*, DWORD, LPVOID, DWORD);
    if (HMODULE wininet = LoadLibraryW(L"wininet.dll")) {
        if (auto refresh = reinterpret_cast<InternetSetOptionFn>(
                GetProcAddress(wininet, "InternetSetOptionW"))) {
            refresh(nullptr, 39 /* INTERNET_OPTION_SETTINGS_CHANGED */, nullptr, 0);
            refresh(nullptr, 37 /* INTERNET_OPTION_REFRESH */, nullptr, 0);
        }
        FreeLibrary(wininet);
    }
}

wchar_t crashNoticePath[32768]{};
wchar_t crashDetailsPath[32768]{};
void RecordPreviewCrash(EXCEPTION_POINTERS* info) {
    if(!crashDetailsPath[0])return;
    // Bounded local metadata only: no stack, memory dump, full path or tokens.
    DWORD code=0;unsigned long long offset=0;char module[256]="unknown";
    if(info && info->ExceptionRecord) {
        code=info->ExceptionRecord->ExceptionCode;
        MEMORY_BASIC_INFORMATION memory{};wchar_t path[32768]{};
        const auto address=info->ExceptionRecord->ExceptionAddress;
        if(VirtualQuery(address,&memory,sizeof(memory)) &&
           GetModuleFileNameW(static_cast<HMODULE>(memory.AllocationBase),path,32768)) {
            const wchar_t* name=wcsrchr(path,L'\\');name=name?name+1:path;
            if(WideCharToMultiByte(CP_UTF8,0,name,-1,module,sizeof(module),nullptr,nullptr))
                offset=reinterpret_cast<ULONG_PTR>(address)-reinterpret_cast<ULONG_PTR>(memory.AllocationBase);
        }
    }
    SYSTEMTIME time{};GetSystemTime(&time);char record[768]{};
    const int count=sprintf_s(record,
        "{\"format\":1,\"recordedAtUtc\":\"%04u-%02u-%02uT%02u:%02u:%02uZ\","
        "\"exceptionCode\":\"0x%08lX\",\"module\":\"%s\",\"moduleOffset\":\"0x%llX\","
        "\"build\":\"" __DATE__ " " __TIME__ "\"}\n",
        time.wYear,time.wMonth,time.wDay,time.wHour,time.wMinute,time.wSecond,code,module,offset);
    if(count<=0)return;
    HANDLE file=CreateFileW(crashDetailsPath,GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file!=INVALID_HANDLE_VALUE){DWORD written;WriteFile(file,record,static_cast<DWORD>(count),&written,nullptr);CloseHandle(file);}
}
void PrepareCrashNotice() {
    wchar_t local[32768]{};
    DWORD size=GetEnvironmentVariableW(L"LOCALAPPDATA",local,32768);
    if(!size || size>=32768-64) return;
    std::wstring directory=std::wstring(local)+L"\\RocketSwapRS";
    CreateDirectoryW(directory.c_str(),nullptr);
    swprintf_s(crashNoticePath,L"%s\\previous-session.failed",directory.c_str());
    swprintf_s(crashDetailsPath,L"%s\\last-crash-details.json",directory.c_str());
    if(GetFileAttributesW(crashNoticePath)!=INVALID_FILE_ATTRIBUTES) {
        rs::ui::LogError("Application","RocketSwap closed unexpectedly during the previous session. Retry the last action; use Settings > Repair if it happens again. [RS-C01]");
        DeleteFileW(crashNoticePath);
    }
}
LONG WINAPI UnhandledCrash(EXCEPTION_POINTERS* info) {
    RecordPreviewCrash(info);
    // Retain a one-byte notice for the next launch. The preview separately
    // records only an exception code and module-relative function offset.
    if(crashNoticePath[0]) {
        HANDLE file=CreateFileW(crashNoticePath,GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file!=INVALID_HANDLE_VALUE) { DWORD written; const char marker='1'; WriteFile(file,&marker,1,&written,nullptr); CloseHandle(file); }
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

}  // namespace

int APIENTRY wWinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ LPWSTR commandLine, _In_ int) {
    const DWORD restartParent = RestartParentId(commandLine);
    std::wstring handoffError;
    if (!rs::app::WaitForPreviousInstance(restartParent, 120000, handoffError)) {
        MessageBoxW(nullptr, handoffError.c_str(), L"RocketSwap version switch", MB_OK | MB_ICONINFORMATION);
        return 1;
    }
    // Live preset codes remain available when Rocket League is already open.
    // Individual file-changing features retain their own closed-game guards.
    const HANDLE singleInstance = CreateMutexW(
        nullptr, FALSE, L"Local\\RocketSwapRS.Application.SingleInstance");
    if (singleInstance == nullptr) return 1;
    bool ownsMutex = false;
    const DWORD initialWait = WaitForSingleObject(singleInstance, 0);
    if (initialWait == WAIT_OBJECT_0 || initialWait == WAIT_ABANDONED) {
        ownsMutex = true;
    } else {
        // Another instance currently owns the mutex. It may either be open
        // (activate its window) or finishing background shutdown (wait for it
        // to release the mutex so our launch proceeds instead of silently
        // doing nothing).
        for (int attempt = 0; attempt < 150; ++attempt) {
            if (HWND existing = FindWindowW(L"RocketSwapShell", nullptr); existing != nullptr) {
                if (IsIconic(existing)) ShowWindow(existing, SW_RESTORE);
                ShowWindow(existing, SW_SHOW);
                SetForegroundWindow(existing);
                CloseHandle(singleInstance);
                return 0;
            }
            const DWORD wait = WaitForSingleObject(singleInstance, 100);
            if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) {
                ownsMutex = true;
                break;
            }
        }
        if (!ownsMutex) {
            CloseHandle(singleInstance);
            return 0;
        }
    }
    // A second app invocation must only activate the existing window. It used
    // to disable that instance's live name proxy before checking this mutex.
    ClearRocketSwapProxy();
    PrepareCrashNotice();
    SetUnhandledExceptionFilter(UnhandledCrash);
    int result;
    {
        rs::app::Application application;
        result = application.Run();
    }
    ReleaseMutex(singleInstance);
    CloseHandle(singleInstance);
    using rs::app::uninstall::Choice;
    if (result == static_cast<int>(Choice::AppOnly) || result == static_cast<int>(Choice::Full)) {
        wchar_t path[32768]{};
        const auto n = GetModuleFileNameW(nullptr, path, 32768);
        if (n && n < 32768) {
            const auto root = std::filesystem::path(path).parent_path();
            STARTUPINFOW startup{};
            startup.cb = sizeof(startup);
            PROCESS_INFORMATION child{};
            std::wstring command = result == static_cast<int>(Choice::Full)
                ? L"Uninstall.exe --review-full" : L"Uninstall.exe --review-app";
            if (CreateProcessW((root / L"Uninstall.exe").c_str(), command.data(), nullptr, nullptr, FALSE,
                               0, nullptr, root.c_str(), &startup, &child)) {
                CloseHandle(child.hThread);
                CloseHandle(child.hProcess);
                return 0;
            }
        }
        MessageBoxW(nullptr, L"Cannot start Uninstall.exe. Check the RocketSwap installation folder.",
                    L"Uninstall RocketSwap", MB_OK | MB_ICONERROR);
        return 1;
    }
    return result;
}
