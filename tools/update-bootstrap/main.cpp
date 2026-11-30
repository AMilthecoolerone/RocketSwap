#include <windows.h>
#include <shellapi.h>

#include <filesystem>
#include <string>
#include <vector>

#include "UpdateLocks.h"

namespace {

constexpr wchar_t kTitle[] = L"RocketSwap update";

std::wstring Quote(const std::wstring& value) {
    std::wstring result = L"\"";
    for (const wchar_t c : value) result += c == L'\"' ? L"\\\"" : std::wstring(1, c);
    return result + L"\"";
}

int Ask(const std::wstring& text, UINT type) {
    return MessageBoxW(nullptr, text.c_str(), kTitle, type | MB_SETFOREGROUND | MB_TOPMOST);
}

bool AppRunning(const std::filesystem::path& app) {
    std::vector<rs::update::RunningProcess> processes;
    DWORD error = ERROR_SUCCESS;
    if (!rs::update::ListProcesses(processes, error)) return false;
    for (const auto& process : processes)
        if (rs::update::SameText(process.image.wstring(), app.wstring())) return true;
    return false;
}

// Reopens the installed RocketSwap so a stopped update never leaves the user
// with nothing open. Skipped when the updater already started it.
void ReopenRocketSwap(const std::filesystem::path& installDirectory) {
    const auto app = installDirectory / L"RocketSwap.exe";
    std::error_code error;
    if (!std::filesystem::is_regular_file(app, error) || AppRunning(app)) return;
    SHELLEXECUTEINFOW execute{};
    execute.cbSize = sizeof(execute);
    execute.lpVerb = L"open";
    execute.lpFile = app.c_str();
    execute.lpDirectory = installDirectory.c_str();
    execute.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&execute))
        Ask(L"RocketSwap could not reopen. Open RocketSwap.exe from " + installDirectory.wstring() + L".",
            MB_OK | MB_ICONWARNING);
}

// Waits for the app that requested the update to exit. Returns false when the
// user stops the update because it is still running.
bool WaitForParent(DWORD parentId) {
    const HANDLE parent = OpenProcess(SYNCHRONIZE, FALSE, parentId);
    if (!parent) {
        Sleep(1500);
        return true;
    }
    bool exited = false;
    while (!exited) {
        exited = WaitForSingleObject(parent, 60'000) == WAIT_OBJECT_0;
        if (!exited && Ask(L"RocketSwap is taking longer than expected to close, so the update has not started.\n\n"
                           L"Select Retry to keep waiting, or Cancel to stop the update and keep your current version.",
                           MB_RETRYCANCEL | MB_ICONWARNING) != IDRETRY)
            break;
    }
    CloseHandle(parent);
    return exited;
}

// Waits until every file the updater will replace can be opened exclusively.
// The legacy updater stops on the first locked file and cannot retry.
// RocketSwap's own cleanup helpers keep running briefly after the app closes
// (the title watcher can need about 25 seconds), so wait up to a minute before
// asking the user.
bool WaitForFreeInstall(const std::filesystem::path& installDirectory,
                        const std::vector<std::filesystem::path>& files) {
    std::filesystem::path hint;
    while (true) {
        std::optional<rs::update::Blocker> blocker;
        const auto deadline = GetTickCount64() + 60'000;
        do {
            blocker = rs::update::FindBlocker(installDirectory, files, &hint);
            if (!blocker) return true;
            Sleep(250);
        } while (GetTickCount64() < deadline);
        if (Ask(rs::update::BlockerMessage(*blocker), MB_RETRYCANCEL | MB_ICONWARNING) != IDRETRY)
            return false;
    }
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    DWORD parentId = 0;
    std::filesystem::path updater;
    std::filesystem::path installDirectory;
    std::filesystem::path zip;
    for (int i = 1; argv && i + 1 < argc; ++i) {
        if (wcscmp(argv[i], L"--parent") == 0) parentId = wcstoul(argv[++i], nullptr, 10);
        else if (wcscmp(argv[i], L"--updater") == 0) updater = argv[++i];
        else if (wcscmp(argv[i], L"--install-dir") == 0) installDirectory = argv[++i];
        else if (wcscmp(argv[i], L"--zip") == 0) zip = argv[++i];
    }
    if (argv) LocalFree(argv);
    if (!parentId || updater.empty() || updater.extension() != L".exe" ||
        !std::filesystem::exists(updater) || installDirectory.empty() ||
        zip.empty() || zip.extension() != L".zip" || !std::filesystem::exists(zip))
        return 2;
    // Keep the path the app passed (process image paths use the same form);
    // only drop a trailing separator so prefix checks line up.
    installDirectory = installDirectory.lexically_normal();
    if (!installDirectory.has_filename() && installDirectory.has_parent_path() &&
        installDirectory != installDirectory.root_path())
        installDirectory = installDirectory.parent_path();

    if (!WaitForParent(parentId)) return 3;

    std::vector<std::filesystem::path> files;
    if (!rs::update::PackageFiles(zip, files))
        files = {std::filesystem::path(L"assets") / L"tools" / L"save-data" / L"RocketSwap.SaveDataBridge.exe"};
    if (!WaitForFreeInstall(installDirectory, files)) {
        ReopenRocketSwap(installDirectory);
        return 6;
    }

    const std::wstring parameters = L"--install-dir " + Quote(installDirectory.wstring()) +
                                    L" --zip " + Quote(zip.wstring()) + L" --auto-start";
    SHELLEXECUTEINFOW execute{};
    execute.cbSize = sizeof(execute);
    execute.fMask = SEE_MASK_NOCLOSEPROCESS;
    execute.lpVerb = L"open";
    execute.lpFile = updater.c_str();
    execute.lpParameters = parameters.c_str();
    const std::filesystem::path updaterDirectory = updater.parent_path();
    execute.lpDirectory = updaterDirectory.c_str();
    execute.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&execute) || !execute.hProcess) {
        const DWORD error = GetLastError();
        Ask(L"The RocketSwap updater could not start (Windows error " + std::to_wstring(error) +
            L"). Nothing was changed, and RocketSwap will reopen on your current version.",
            MB_OK | MB_ICONWARNING);
        ReopenRocketSwap(installDirectory);
        return 4;
    }
    WaitForSingleObject(execute.hProcess, INFINITE);
    DWORD updaterExit = 1;
    GetExitCodeProcess(execute.hProcess, &updaterExit);
    CloseHandle(execute.hProcess);
    if (updaterExit == 0) return 0;
    Ask(L"The update did not finish (updater exit code " + std::to_wstring(updaterExit) +
        L"). Some files may not have been replaced.\n\n"
        L"RocketSwap will reopen. If anything looks wrong, use Settings > Repair, or download the "
        L"latest RocketSwap release again and replace this folder.",
        MB_OK | MB_ICONWARNING);
    ReopenRocketSwap(installDirectory);
    return 5;
}
