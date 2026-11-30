#pragma once
#include <windows.h>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <string>

namespace rs::backend {
inline bool WritePreparedConfig(const std::filesystem::path& path, const std::string& body) {
    static std::atomic<unsigned long long> sequence{0};
    auto stage = path;
    stage += L".tmp-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++sequence);
    auto previous = stage;
    previous += L".previous";
    std::error_code ec;
    {
        std::ofstream out(stage, std::ios::binary | std::ios::trunc);
        out << body;
        out.close();
        if (!out) { std::filesystem::remove(stage, ec); return false; }
    }
    for (int attempt = 0; ; ++attempt) {
        // ReplaceFile supports open read snapshots that share DELETE; Windows
        // MoveFileEx(REPLACE_EXISTING) can still reject those same handles.
        if (ReplaceFileW(path.c_str(), stage.c_str(), previous.c_str(), 0, nullptr, nullptr)) {
            std::filesystem::remove(previous, ec);
            return true;
        }
        DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
            if (MoveFileExW(stage.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH)) return true;
            error = GetLastError();
        }
        if (attempt >= 19 || (error != ERROR_SHARING_VIOLATION && error != ERROR_LOCK_VIOLATION && error != ERROR_ACCESS_DENIED))
            break;
        Sleep(25);
    }
    // A locked destination must retain the last valid saved configuration.
    if (!std::filesystem::exists(previous, ec)) std::filesystem::remove(stage, ec);
    return false;
}
}
