#include "Removal.h"
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <algorithm>
#include <stdexcept>
#include <set>
#include <string>
#include <vector>

namespace rs::app::uninstall {
namespace fs = std::filesystem;
namespace {

constexpr const wchar_t* files[] = {
    L"Rocket Swap.exe", L"RocketSwap.ControllerHost.exe", L"RocketSwap.UpdateBootstrap.exe",
    L"updater.exe",
#include "RocketSwapAssets.inc"
};

bool RemoveShortcut(const fs::path& exe) {
    PWSTR desktop = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &desktop))) return false;
    const auto shortcut = fs::path(desktop) / L"Rocket Swap.lnk";
    CoTaskMemFree(desktop);
    if (!Plain(shortcut, false)) return true;
    Microsoft::WRL::ComPtr<IShellLinkW> link;
    Microsoft::WRL::ComPtr<IPersistFile> file;
    wchar_t target[32768]{};
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) ||
        FAILED(link.As(&file)) || FAILED(file->Load(shortcut.c_str(), STGM_READ)) ||
        FAILED(link->GetPath(target, static_cast<int>(std::size(target)), nullptr, SLGP_RAWPATH))) return false;
    file.Reset();
    link.Reset();
    return _wcsicmp(target, exe.c_str()) != 0 || DeleteFileW(shortcut.c_str()) != FALSE;
}

} // namespace

bool RemoveFiles(const fs::path& executable, bool backup) {
    if (!Installation(executable)) return false;
    auto root = executable.parent_path();
    // Deep helper paths can exceed MAX_PATH in a custom install folder.
    if (root.native().size() >= 3 && root.native()[1] == L':')
        root = L"\\\\?\\" + root.make_preferred().wstring();
    std::set<fs::path> directories;
    // Validate the entire list before deleting anything. Never enumerate or
    // recursively remove a user-selected folder, even if it is named RocketSwapApp.
    for (const auto* name : files) {
        const fs::path relative(name);
        if (relative.has_root_path()) return false;
        auto current = root;
        for (const auto& part : relative.parent_path()) {
            if (part == L".." || part == L".") return false;
            current /= part;
            if (!directories.insert(current).second) continue;
            const auto attr = GetFileAttributesW(current.c_str());
            if (attr != INVALID_FILE_ATTRIBUTES &&
                ((attr & FILE_ATTRIBUTE_REPARSE_POINT) || !(attr & FILE_ATTRIBUTE_DIRECTORY))) return false;
            if (attr == INVALID_FILE_ATTRIBUTES && GetLastError() != ERROR_FILE_NOT_FOUND &&
                GetLastError() != ERROR_PATH_NOT_FOUND) return false;
        }
    }
    // Hold each file by handle. A locked file must stop the uninstall before
    // the first deletion, and a renamed path must never redirect a deletion.
    struct Handles {
        std::vector<HANDLE> items;
        ~Handles() { for (HANDLE h : items) CloseHandle(h); }
    };
    {
        Handles pending;
        pending.items.reserve(std::size(files) + 1);
        auto prepare = [&](const fs::path& file, bool required) {
            HANDLE h = CreateFileW(file.c_str(), DELETE | FILE_READ_ATTRIBUTES,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                   FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (h == INVALID_HANDLE_VALUE) {
                const auto error = GetLastError();
                return !required && (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND);
            }
            pending.items.push_back(h);
            BY_HANDLE_FILE_INFORMATION info{};
            return GetFileInformationByHandle(h, &info) &&
                !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_READONLY));
        };
        for (const auto* name : files)
            if (!prepare((root / name).make_preferred(), false)) return false;
        if (backup && !prepare(root / "Uninstall.exe", false)) return false;
        if (!prepare(executable, true)) return false;
        FILE_DISPOSITION_INFO disposition{TRUE};
        for (HANDLE h : pending.items)
            if (!SetFileInformationByHandle(h, FileDispositionInfo, &disposition, sizeof(disposition))) return false;
    }
    for (auto i = directories.rbegin(); i != directories.rend(); ++i)
        RemoveDirectoryW(i->c_str()); // Only succeeds for empty directories.
    if (backup || !_wcsicmp(root.filename().c_str(), L"RocketSwapApp")) RemoveDirectoryW(root.c_str());
    return true;
}

static bool RecycleData(const fs::path& path, const fs::path& root) {
    if (path.filename() != L"RocketSwapRS" || !Plain(path, true)) return false;
    for (auto p = root; p != p.root_path(); p = p.parent_path())
        if (!_wcsicmp(p.c_str(), path.c_str())) return false;
    for (auto p = path; p != p.root_path(); p = p.parent_path())
        if (!Plain(p, true)) return false;
    for (const auto& item : fs::recursive_directory_iterator(path)) {
        const auto attr = GetFileAttributesW(item.path().c_str());
        if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    }
    Microsoft::WRL::ComPtr<IFileOperation> operation;
    Microsoft::WRL::ComPtr<IShellItem> item;
    BOOL aborted = TRUE;
    return SUCCEEDED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&operation))) &&
        SUCCEEDED(operation->SetOperationFlags(FOFX_RECYCLEONDELETE | FOF_NOERRORUI | FOF_SILENT |
                                               FOF_NOCONFIRMATION | FOFX_EARLYFAILURE)) &&
        SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item))) &&
        SUCCEEDED(operation->DeleteItem(item.Get(), nullptr)) && SUCCEEDED(operation->PerformOperations()) &&
        SUCCEEDED(operation->GetAnyOperationsAborted(&aborted)) && !aborted && !fs::exists(path);
}

bool Cleanup(const Plan& plan, bool full) {
    const auto exe = plan.root / L"RocketSwap.exe";
    bool ok = RemoveShortcut(exe);
    if (full) {
        for (const auto& backup : plan.backups)
            if (!RemoveFiles(backup / L"RocketSwap.exe", true)) ok = false;
        for (const auto& data : plan.data) {
            try { if (!RecycleData(data, plan.root)) ok = false; }
            catch (...) { ok = false; }
        }
        constexpr wchar_t setup[] = L"Software\\RocketSwap\\Setup";
        wchar_t saved[32768]{};
        DWORD length = sizeof(saved);
        if (RegGetValueW(HKEY_CURRENT_USER, setup, L"InstallLocation", RRF_RT_REG_SZ, nullptr, saved, &length) == ERROR_SUCCESS &&
            !_wcsicmp(saved, plan.root.c_str()) &&
            RegDeleteKeyValueW(HKEY_CURRENT_USER, setup, L"InstallLocation") != ERROR_SUCCESS) ok = false;
    }
    return ok;
}

bool StartBatch(const fs::path& root) {
    const auto resource = FindResourceW(nullptr, MAKEINTRESOURCEW(101), RT_RCDATA);
    if (!resource) return false;
    const auto bytes = SizeofResource(nullptr, resource);
    const auto contents = LockResource(LoadResource(nullptr, resource));
    if (!contents || !bytes) return false;
    wchar_t system[MAX_PATH]{};
    if (!GetSystemDirectoryW(system, MAX_PATH)) return false;
    const auto cmd = fs::path(system) / L"cmd.exe";
    const auto script = root / L"RocketSwap-Uninstall.cmd";
    HANDLE out = CreateFileW(script.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const bool saved = WriteFile(out, contents, bytes, &written, nullptr) && written == bytes;
    CloseHandle(out);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    wchar_t command[] = L"cmd.exe /d /q /v:off /c RocketSwap-Uninstall.cmd";
    if (!saved || !CreateProcessW(cmd.c_str(), command, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                                  root.c_str(), &startup, &process)) {
        DeleteFileW(script.c_str());
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}
} // namespace rs::app::uninstall
