#pragma once
#include <filesystem>
#include <vector>

namespace rs::app::uninstall {
constexpr int Requested = 0x525355;
struct Plan {
    std::filesystem::path root;
    std::vector<std::filesystem::path> backups, data;
};
bool Plain(const std::filesystem::path& path, bool directory);
bool Installation(const std::filesystem::path& exe);
Plan Inspect(const std::filesystem::path& root);
}
