#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace rs::backend {

// Installed helpers compared with RocketSwap's own recovery archive. Compares
// every file in helpers.zip by size, and .exe files up to 64 MiB by CRC-32.
struct InstallCheck {
    std::string result;                   // ok, mismatch, no_archive or error
    size_t checked = 0;
    std::vector<std::string> mismatches;  // "relative/path(missing|size|crc)", at most 8
    size_t mismatchCount = 0;
};
InstallCheck CheckInstalledHelpers(const std::filesystem::path& tools, const std::filesystem::path& archive);

}  // namespace rs::backend
