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
#include <cstring>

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

// A loaded DLL can be renamed while Windows still refuses to delete it.
// Rename the exact open file, never overwrite a destination, and never
// schedule the original path (it could belong to a newer installation).
bool RenameOpenFile(HANDLE handle, const fs::path& target) {
    auto name = target.wstring();
    if (name.starts_with(L"\\\\?\\")) name.erase(0, 4);
    const auto bytes = static_cast<DWORD>(name.size() * sizeof(wchar_t));
    std::vector<BYTE> buffer(sizeof(FILE_RENAME_INFO) + bytes);
    auto* info = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
    info->FileNameLength = bytes;
    std::memcpy(info->FileName, name.data(), bytes);
    return SetFileInformationByHandle(handle, FileRenameInfo, info, static_cast<DWORD>(buffer.size())) != FALSE;
}

fs::path ParkingFolder(const fs::path& app) {
    GUID id{};
    wchar_t guid[40]{}, temp[MAX_PATH]{};
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, guid, 40)) return {};
    const auto count = GetTempPathW(MAX_PATH, temp);
    auto dir = app.parent_path();
    if (count && count < MAX_PATH && !_wcsicmp(fs::path(temp).root_name().c_str(), app.root_name().c_str()))
        dir = temp;
    const auto folder = dir / (std::wstring(L"RocketSwap-removal-") + guid);
    if (!CreateDirectoryW(folder.c_str(), nullptr)) return {};
    return folder;
}

} // namespace

bool RemoveFiles(const fs::path& executable, bool backup, std::wstring* failure, PendingRemoval* deferred) {
    auto fail = [&](const fs::path& path, DWORD code, const wchar_t* reason) {
        if (failure) {
            auto display = path.wstring();
            if (display.starts_with(L"\\\\?\\")) display.erase(0, 4);
            *failure = std::wstring(reason) + L"\n\n" + display +
                L"\nWindows error " + std::to_wstring(code);
        }
        return false;
    };
    if (!Installation(executable))
        return fail(executable, ERROR_INVALID_DATA, L"Could not verify the installation. Repair this copy before retrying.");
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
                ((attr & FILE_ATTRIBUTE_REPARSE_POINT) || !(attr & FILE_ATTRIBUTE_DIRECTORY)))
                return fail(current, ERROR_DIRECTORY, L"Expected an ordinary folder. Check for links or junctions.");
            if (attr == INVALID_FILE_ATTRIBUTES) {
                const DWORD error = GetLastError();
                if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
                    return fail(current, error, L"Cannot inspect this folder. Check access permissions.");
            }
        }
    }
    // Hold each file by handle. A locked file must stop the uninstall before
    // the first deletion, and a renamed path must never redirect a deletion.
    struct Entry { HANDLE handle; fs::path file, moved; };
    struct Handles {
        std::vector<Entry> items;
        ~Handles() { for (const auto& entry : items) CloseHandle(entry.handle); }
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
                if (!required && (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)) return true;
                return fail(file, error, L"Cannot open this file for removal. Close apps using it and check permissions.");
            }
            pending.items.push_back({h, file, {}});
            BY_HANDLE_FILE_INFORMATION info{};
            if (!GetFileInformationByHandle(h, &info))
                return fail(file, GetLastError(), L"Cannot inspect this file.");
            if (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_READONLY))
                return fail(file, ERROR_ACCESS_DENIED, L"Check this entry for a link, folder or read-only attribute.");
            return true;
        };
        for (const auto* name : files)
            if (!prepare((root / name).make_preferred(), false)) return false;
        if (backup && !prepare(root / "Uninstall.exe", false)) return false;
        if (!prepare(executable, true)) return false;
        // Windows can grant DELETE access to a mapped image and reject the
        // disposition later. Undo earlier marks before any handles close.
        FILE_DISPOSITION_INFO disposition{TRUE}, keep{FALSE};
        unsigned retries = 0;
        size_t parked = 0;
        if (deferred) deferred->files.reserve(deferred->files.size() + pending.items.size());
        for (size_t i = 0; i < pending.items.size(); ++i) {
            auto& item = pending.items[i];
            if (SetFileInformationByHandle(item.handle, FileDispositionInfo, &disposition, sizeof(disposition))) continue;
            const DWORD error = GetLastError();
            if (deferred && (error == ERROR_ACCESS_DENIED || error == ERROR_SHARING_VIOLATION) &&
                _wcsicmp(item.file.extension().c_str(), L".dll") == 0) {
                bool released = false;
                while (retries < 8 && !released) {
                    ++retries;
                    Sleep(250);
                    released = SetFileInformationByHandle(item.handle, FileDispositionInfo, &disposition, sizeof(disposition)) != FALSE;
                }
                if (released) continue;
                if (deferred->folder.empty()) deferred->folder = ParkingFolder(executable.parent_path());
                if (!deferred->folder.empty()) {
                    auto target = deferred->folder / (L"runtime-" + std::to_wstring(deferred->files.size() + parked) + L".tmp");
                    if (RenameOpenFile(item.handle, target)) {
                        item.moved = std::move(target);
                        ++parked;
                        continue;
                    }
                }
            }
            bool restored = true;
            for (size_t n = 0; n < i; ++n) {
                const auto& old = pending.items[n];
                if (!old.moved.empty()) {
                    if (!RenameOpenFile(old.handle, old.file)) restored = false;
                } else if (!SetFileInformationByHandle(old.handle, FileDispositionInfo, &keep, sizeof(keep)))
                    restored = false;
            }
            if (deferred && deferred->files.empty() && !deferred->folder.empty() &&
                RemoveDirectoryW(deferred->folder.c_str())) deferred->folder.clear();
            return fail(item.file, error, restored
                ? L"Windows could not remove this file. Close apps using it and try again."
                : L"Removal stopped and some files may be missing. Repair this installation before retrying.");
        }
        if (deferred)
            for (auto& item : pending.items)
                if (!item.moved.empty()) deferred->files.push_back(std::move(item.moved));
    }
    for (auto i = directories.rbegin(); i != directories.rend(); ++i)
        RemoveDirectoryW(i->c_str()); // Only succeeds for empty directories.
    if (backup || !_wcsicmp(root.filename().c_str(), L"RocketSwapApp")) RemoveDirectoryW(root.c_str());
    return true;
}

static bool Recycle(const fs::path& path);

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
    return Recycle(path);
}

static bool Recycle(const fs::path& path) {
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

static bool LaunchBatch(const fs::path& root, WORD resourceId);

bool FinishPending(PendingRemoval& pending) {
    if (pending.files.empty()) return true;
    const auto& folder = pending.folder;
    if (!folder.filename().wstring().starts_with(L"RocketSwap-removal-{") || !Plain(folder, true))
        return false;
    bool busy = false;
    for (const auto& file : pending.files) {
        if (file.parent_path() != folder || !Plain(file, false)) return false;
        if (!DeleteFileW(file.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND) busy = true;
    }
    if (!busy) {
        RemoveDirectoryW(folder.c_str());
        return true;
    }
    // A separate batch in this unique temporary directory never touches
    // the installation, even if a new copy is installed immediately.
    if (LaunchBatch(folder, 102)) {
        pending.retrying = true;
        return true;
    }
    for (const auto& file : pending.files) {
        if (!Plain(file, false)) continue;
        if (MoveFileExW(file.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT))
            pending.restart = true;
        else pending.remaining = file.wstring();
    }
    if (pending.restart) MoveFileExW(folder.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    return pending.remaining.empty();
}
bool RemoveRocketSwapRoots(HCERTSTORE store) {
    // Match the complete self-issued name from CertificateAuthority.cs, including
    // older roots left behind by rotation or a missing data directory.
    constexpr wchar_t expected[] = L"CN=RocketSwap Local Root CA, O=RocketSwap";
    bool ok = true;
    PCCERT_CONTEXT cert = nullptr;
    while ((cert = CertEnumCertificatesInStore(store, cert)) != nullptr) {
        auto& info = *cert->pCertInfo;
        wchar_t subject[256]{};
        if (CertNameToStrW(X509_ASN_ENCODING, &info.Subject, CERT_X500_NAME_STR | CERT_NAME_STR_REVERSE_FLAG,
                           subject, ARRAYSIZE(subject)) != ARRAYSIZE(expected) ||
            wcscmp(subject, expected) != 0 ||
            !CertCompareCertificateName(X509_ASN_ENCODING, &info.Subject, &info.Issuer)) continue;
        // Deletion consumes its context. Keep the enumeration reference alive.
        if (!CertDeleteCertificateFromStore(CertDuplicateCertificateContext(cert))) ok = false;
    }
    const DWORD error = GetLastError();
    return ok && (error == CRYPT_E_NOT_FOUND || error == ERROR_NO_MORE_FILES);
}

bool RemoveUserRoots() {
    // Open only the user's physical store, excluding inherited machine roots.
    HCERTSTORE store = CertOpenStore(CERT_STORE_PROV_SYSTEM_REGISTRY_W, 0, 0,
        CERT_SYSTEM_STORE_CURRENT_USER | CERT_STORE_OPEN_EXISTING_FLAG, L"Root");
    if (!store) return GetLastError() == ERROR_FILE_NOT_FOUND;
    const bool ok = RemoveRocketSwapRoots(store);
    return CertCloseStore(store, 0) && ok;
}

bool Cleanup(const Plan& plan, bool full, PendingRemoval* pending) {
    const auto exe = plan.root / L"RocketSwap.exe";
    bool ok = RemoveShortcut(exe);
    if (full) {
        for (const auto& backup : plan.backups)
            if (!RemoveFiles(backup / L"RocketSwap.exe", true, nullptr, pending)) ok = false;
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

bool StartBatch(const fs::path& root) { return LaunchBatch(root, 101); }

static bool LaunchBatch(const fs::path& root, WORD resourceId) {
    const auto resource = FindResourceW(nullptr, MAKEINTRESOURCEW(resourceId), RT_RCDATA);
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
