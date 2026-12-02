#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "backend/Types.h"

namespace rs::backend::workshop {

using MapCommitHook = std::function<bool(const std::filesystem::path& target,
    const std::filesystem::path& staged, const std::vector<std::filesystem::path>& dependencies,
    std::string& error)>;

struct InstalledMapReceipt {
    std::string installedSha256;
    std::vector<std::string> addedDependencies;
};

std::vector<std::string> DiscoverArenas(const std::filesystem::path& cooked,
                                        std::string& error);
bool RestoreArena(const std::filesystem::path& cooked, const std::string& arena,
                  std::string& error);
bool InstallMap(const std::string& mapId, const std::filesystem::path& cooked,
                const std::string& arena, std::string& error,
                const std::function<void(const std::string&)>& progress = {},
                const MapCommitHook& beforeCommit = {},
                InstalledMapReceipt* receipt = nullptr);
void RemoveUnusedDependencies(const std::filesystem::path& cooked,
                              const std::vector<std::string>& dependencies);
bool RestoreArenaAliases(const std::filesystem::path& cooked, std::string& error,
                         const std::function<void(const std::string&)>& progress = {});
bool ArenaAliasActive(const std::filesystem::path& cooked);
std::vector<ArenaVisualOption> DiscoverMenuBackgrounds(
    const std::filesystem::path& cooked, std::string& error);
bool ApplyMenuBackgroundAlias(const std::filesystem::path& cooked, const std::string& donorFile,
                              std::string& error);
bool RestoreMenuBackgroundAlias(const std::filesystem::path& cooked, std::string& error);
bool MenuBackgroundAliasActive(const std::filesystem::path& cooked);

}  // namespace rs::backend::workshop
