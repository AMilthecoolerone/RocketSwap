#pragma once
#include <filesystem>
#include <string>

namespace rs::app {
// Disk-based extraction for complete portable builds, isolated from texture ZIP handling.
bool ExtractPrivateBuild(const std::filesystem::path& archive,
                         const std::filesystem::path& emptyDestination,
                         std::string& error);
bool PrivateBuildPathSafe(const std::filesystem::path& path);
bool PrivateBuildIdValid(const std::string& id);
bool PrivateBuildHashValid(const std::string& hash);
std::string PrivateBuildFileHash(const std::filesystem::path& file);
}
