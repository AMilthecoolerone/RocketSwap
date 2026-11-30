#pragma once
#include <filesystem>
#include <string>
#include <utility>
namespace rs::backend {
std::pair<bool,std::string> PrepareNativeInventory(const std::filesystem::path& game,const std::filesystem::path& assets);
std::pair<bool,std::string> RestoreNativeInventory(const std::filesystem::path& assets);
}
