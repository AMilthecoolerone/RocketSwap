#pragma once

// Checks used by RocketSwap.UpdateBootstrap.exe before it hands the package to
// the legacy updater.exe. That updater cannot retry, so every file it will
// replace must be free first. Header-only so the contract test can use it.

#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include <miniz.h>

namespace rs::update {

inline std::wstring Utf8ToWide(const char* value) {
    const int count = MultiByteToWideChar(CP_UTF8, 0, value, -1, nullptr, 0);
    if (count <= 1) return {};
    std::wstring result(static_cast<size_t>(count - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, value, -1, result.data(), count);
    return result;
}

inline bool SameText(const std::wstring& a, const std::wstring& b) {
    return a.size() == b.size() && _wcsicmp(a.c_str(), b.c_str()) == 0;
}

// Install-relative paths of every file in the package. A package may hold the
// release at its root or inside one top-level folder that contains
// RocketSwap.exe; that folder is removed. Unsafe names are ignored here (the
// updater owns rejecting them). Returns false when the ZIP cannot be read.
inline bool PackageFiles(const std::filesystem::path& zipPath,
                         std::vector<std::filesystem::path>& files) {
    files.clear();
    FILE* file = nullptr;
    if (_wfopen_s(&file, zipPath.c_str(), L"rb") != 0 || !file) return false;
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_cfile(&zip, file, 0, 0)) { fclose(file); return false; }
    std::vector<std::wstring> names;
    const mz_uint count = mz_zip_reader_get_num_files(&zip);
    bool readable = true;
    for (mz_uint i = 0; i < count; ++i) {
        if (mz_zip_reader_is_file_a_directory(&zip, i)) continue;
        mz_zip_archive_file_stat stat{};
        if (!mz_zip_reader_file_stat(&zip, i, &stat)) { readable = false; break; }
        std::wstring name = Utf8ToWide(stat.m_filename);
        std::replace(name.begin(), name.end(), L'/', L'\\');
        if (!name.empty()) names.push_back(std::move(name));
    }
    mz_zip_reader_end(&zip);
    fclose(file);
    if (!readable) return false;

    std::wstring top;
    bool commonTop = !names.empty();
    bool topHasApp = false;
    for (const auto& name : names) {
        const size_t slash = name.find(L'\\');
        if (slash == std::wstring::npos || slash == 0) { commonTop = false; break; }
        const std::wstring first = name.substr(0, slash);
        if (top.empty()) top = first;
        else if (!SameText(top, first)) { commonTop = false; break; }
        if (SameText(name.substr(slash + 1), L"RocketSwap.exe")) topHasApp = true;
    }
    const size_t strip = commonTop && topHasApp ? top.size() + 1 : 0;
    for (const auto& name : names) {
        const std::filesystem::path relative(name.substr(strip));
        if (relative.empty() || relative.is_absolute() || relative.has_root_name() ||
            relative.has_root_directory() ||
            std::any_of(relative.begin(), relative.end(),
                        [](const std::filesystem::path& part) { return part == L".."; }))
            continue;
        files.push_back(relative);
    }
    return !files.empty();
}

// True when Windows grants this process sole write and delete access, which is
// what replacing the file needs. Any other open handle, including a running
// image, an antivirus scan or a share-everything reader, makes it fail.
inline bool FileFree(const std::filesystem::path& file, DWORD& error) {
    const HANDLE handle = CreateFileW(file.c_str(), FILE_WRITE_DATA | DELETE, 0, nullptr,
                                      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
    }
    CloseHandle(handle);
    error = ERROR_SUCCESS;
    return true;
}

struct RunningProcess {
    std::wstring name;
    std::filesystem::path image;
};

// Running processes with their full image paths. Returns false when Windows
// cannot list processes; callers then treat the install as busy.
inline bool ListProcesses(std::vector<RunningProcess>& processes, DWORD& error) {
    processes.clear();
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) { error = GetLastError(); return false; }
    PROCESSENTRY32W entry{sizeof(entry)};
    bool listed = Process32FirstW(snapshot, &entry) != FALSE;
    if (!listed) error = GetLastError();
    while (listed) {
        RunningProcess process{entry.szExeFile, {}};
        if (const HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                                              entry.th32ProcessID)) {
            wchar_t image[32768]{};
            DWORD length = static_cast<DWORD>(std::size(image));
            if (QueryFullProcessImageNameW(handle, 0, image, &length)) process.image = image;
            CloseHandle(handle);
        }
        processes.push_back(std::move(process));
        if (!Process32NextW(snapshot, &entry)) {
            error = GetLastError();
            listed = false;
            if (error == ERROR_NO_MORE_FILES) { CloseHandle(snapshot); error = ERROR_SUCCESS; return true; }
        }
    }
    CloseHandle(snapshot);
    return false;
}

inline bool ProcessNamed(const std::vector<RunningProcess>& processes, const wchar_t* name) {
    return std::any_of(processes.begin(), processes.end(),
                       [name](const RunningProcess& p) { return _wcsicmp(p.name.c_str(), name) == 0; });
}

inline bool PathStartsWith(const std::wstring& path, const std::wstring& prefix) {
    return path.size() > prefix.size() && _wcsnicmp(path.c_str(), prefix.c_str(), prefix.size()) == 0;
}

struct Blocker {
    std::wstring process;           // Process holding the file, when known.
    std::filesystem::path file;     // Install-relative file, when known.
    DWORD error = ERROR_SUCCESS;    // Windows error from the access check.
    bool gameRunning = false;       // Rocket League keeps RocketSwap cleanup helpers alive.
};

// Finds the first reason the updater would fail to replace files:
// a RocketSwap helper still running from assets\tools, or a package file that
// this process cannot open exclusively. `hint` is checked first so a wait loop
// does not rescan thousands of files while one stays locked.
inline std::optional<Blocker> FindBlocker(const std::filesystem::path& installDirectory,
                                          const std::vector<std::filesystem::path>& files,
                                          std::filesystem::path* hint = nullptr) {
    std::vector<RunningProcess> processes;
    DWORD listError = ERROR_SUCCESS;
    if (!ListProcesses(processes, listError)) {
        Blocker blocker;
        blocker.error = listError ? listError : ERROR_GEN_FAILURE;
        return blocker;
    }
    const bool game = ProcessNamed(processes, L"RocketLeague.exe");
    const std::wstring root = installDirectory.wstring();
    const std::wstring tools = root + L"\\assets\\tools\\";
    for (const auto& process : processes) {
        const std::wstring image = process.image.wstring();
        if (image.empty() || !PathStartsWith(image, tools)) continue;
        Blocker blocker{process.name, image.substr(root.size() + 1), ERROR_SHARING_VIOLATION, game};
        return blocker;
    }
    const auto check = [&](const std::filesystem::path& relative) -> std::optional<Blocker> {
        DWORD error = ERROR_SUCCESS;
        if (FileFree(installDirectory / relative, error)) return std::nullopt;
        Blocker blocker{{}, relative, error, game};
        const auto full = (installDirectory / relative).wstring();
        for (const auto& process : processes)
            if (!process.image.empty() && SameText(process.image.wstring(), full)) blocker.process = process.name;
        if (hint) *hint = relative;
        return blocker;
    };
    if (hint && !hint->empty())
        if (auto blocked = check(*hint)) return blocked;
    for (const auto& relative : files)
        if (auto blocked = check(relative)) return blocked;
    if (hint) hint->clear();
    return std::nullopt;
}

// RocketSwap's own helpers (RocketSwap.*.exe) clean up after the app closes
// and exit on their own; they are not a program the user has to close.
inline bool IsRocketSwapHelper(const std::wstring& process) {
    return process.size() > 11 && _wcsnicmp(process.c_str(), L"RocketSwap.", 11) == 0;
}

inline std::wstring BlockerMessage(const Blocker& blocker) {
    std::wstring reason;
    if (blocker.gameRunning) {
        reason = L"Rocket League is still running. RocketSwap restores its game changes after "
                 L"Rocket League closes, and its helpers stay open until then.\n\n"
                 L"Close Rocket League, wait a few seconds, then select Retry.";
    } else if (IsRocketSwapHelper(blocker.process)) {
        reason = L"RocketSwap is still finishing its cleanup (" + blocker.process +
                 L"). This normally ends within a minute of RocketSwap closing.\n\n"
                 L"Wait a few seconds, then select Retry.";
    } else if (!blocker.process.empty()) {
        reason = blocker.process + L" is still running";
        if (!blocker.file.empty()) reason += L" and is using " + blocker.file.wstring();
        reason += L".\n\nClose it (or wait for it to finish), then select Retry.";
    } else if (blocker.file.empty()) {
        reason = L"Windows could not check which programs are running (Windows error " +
                 std::to_wstring(blocker.error) + L").\n\nSelect Retry to check again.";
    } else if (blocker.error == ERROR_ACCESS_DENIED) {
        reason = L"Windows is blocking access to " + blocker.file.wstring() +
                 L" (Windows error 5). Security software or file permissions can cause this.\n\n"
                 L"Allow RocketSwap in your security software, then select Retry.";
    } else {
        reason = L"Another program is using " + blocker.file.wstring() + L" (Windows error " +
                 std::to_wstring(blocker.error) + L"). Antivirus scans can hold new files for a moment.\n\n"
                 L"Wait a few seconds, then select Retry.";
    }
    return L"RocketSwap can't update yet, because a file it needs to replace is in use.\n\n" + reason +
           L"\n\nSelect Cancel to keep your current version. RocketSwap will reopen.";
}

}  // namespace rs::update
