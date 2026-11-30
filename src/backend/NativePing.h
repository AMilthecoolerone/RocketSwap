#pragma once
#include <filesystem>
#include <string>
#include <utility>

namespace rs::backend {
std::pair<bool, std::string> PrepareNativePing(const std::filesystem::path& game,
                                            const std::filesystem::path& assets);
std::pair<bool, std::string> RestoreNativePing(const std::filesystem::path& assets);
}
