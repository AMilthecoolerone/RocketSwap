#include "backend/GameClose.h"

#include <windows.h>
#include <tlhelp32.h>
#include <algorithm>
#include <set>
#include <vector>

namespace rs::backend {
namespace {
bool GameIds(std::vector<DWORD>& ids) {
    ids.clear();
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W entry{sizeof(entry)};
    if (!Process32FirstW(snapshot, &entry)) { CloseHandle(snapshot); return false; }
    do {
        if (_wcsicmp(entry.szExeFile, L"RocketLeague.exe") == 0) ids.push_back(entry.th32ProcessID);
    } while (Process32NextW(snapshot, &entry));
    CloseHandle(snapshot);
    return true;
}
struct CloseTargets {
    std::vector<DWORD> ids;
    std::set<HWND> notified;
};
BOOL CALLBACK CloseWindow(HWND window, LPARAM data) {
    auto& targets = *reinterpret_cast<CloseTargets*>(data);
    DWORD pid = 0; GetWindowThreadProcessId(window, &pid);
    if (std::find(targets.ids.begin(), targets.ids.end(), pid) != targets.ids.end() &&
        !targets.notified.contains(window) && PostMessageW(window, WM_CLOSE, 0, 0))
        targets.notified.insert(window);
    return TRUE;
}
}

std::pair<bool, std::string> RequestRocketLeagueClose() {
    CloseTargets targets;
    if (!GameIds(targets.ids)) return {false, "Windows could not check whether Rocket League is running. Retry Close."};
    if (targets.ids.empty()) return {true, {}};
    std::vector<HANDLE> processes;
    struct Handles { std::vector<HANDLE>& handles; ~Handles() { for (HANDLE handle : handles) CloseHandle(handle); } } guard{processes};
    for (DWORD pid : targets.ids) {
        HANDLE process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!process) {
            if (GetLastError() == ERROR_INVALID_PARAMETER) continue; // Exited during discovery.
            return {false, "Windows denied access to Rocket League. Close it from the game, then retry Close."};
        }
        wchar_t path[32768]{}; DWORD length = static_cast<DWORD>(std::size(path));
        if (!QueryFullProcessImageNameW(process, 0, path, &length)) { CloseHandle(process); return {false, "Rocket League could not be identified safely. Retry Close."}; }
        const wchar_t* name = wcsrchr(path, L'\\'); name = name ? name + 1 : path;
        if (_wcsicmp(name, L"RocketLeague.exe") != 0) { CloseHandle(process); return {false, "The game process changed. Retry Close."}; }
        processes.push_back(process);
    }
    const ULONGLONG deadline = GetTickCount64() + 30000;
    while (true) {
        // Only windows belonging to the originally verified process handles
        // are eligible. Never send a close message after a PID has been reused.
        std::vector<DWORD> active;
        for (HANDLE process : processes) {
            const DWORD wait = WaitForSingleObject(process, 0);
            if (wait == WAIT_FAILED) return {false, "Windows could not confirm game exit. No session restoration was started."};
            if (wait == WAIT_TIMEOUT) active.push_back(GetProcessId(process));
        }
        if (active.empty()) {
            std::vector<DWORD> remaining;
            if (!GameIds(remaining)) return {false, "Windows could not confirm game exit. Retry Close."};
            if (!remaining.empty()) return {false, "Another Rocket League process started. Retry Close before restoring the session."};
            return {true, {}};
        }
        targets.ids = std::move(active);
        EnumWindows(CloseWindow, reinterpret_cast<LPARAM>(&targets));
        if (GetTickCount64() >= deadline)
            return {false, "Rocket League did not exit. Close it from the game menu, then retry Close. Its active session was left intact."};
        Sleep(100);
    }
}
}  // namespace rs::backend
