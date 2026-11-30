#pragma once
#include <atomic>
#include <filesystem>
#include <string>
#include <utility>
#include <array>
#include <vector>

namespace rs::backend {
extern std::atomic_bool carColorsBusy;
struct CarPaletteSnapshot {
  bool success = false;
  std::string error;
  std::array<std::vector<std::vector<std::string>>, 3> palettes;
};
CarPaletteSnapshot ReadCarColors(const std::string& gameRoot,
                                 const std::filesystem::path& assets);
std::pair<bool, std::string> PrepareCarColors(
    const std::string& gameRoot, const std::filesystem::path& assets);
std::pair<bool, std::string> RestoreCarColors(
    const std::string& gameRoot, const std::filesystem::path& assets);
}  // namespace rs::backend
