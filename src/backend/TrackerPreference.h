#pragma once
#include <filesystem>
#include <fstream>
namespace rs::backend {
inline bool TrackerOptedIn(const std::filesystem::path& folder) {
    if (folder.empty()) return false;
    std::error_code error;
    if (!std::filesystem::is_regular_file(folder / L"tracker-enabled.flag", error) || error) return false;
    const bool disabled = std::filesystem::exists(folder / L"tracker-disabled.flag", error);
    return !error && !disabled;
}
}

