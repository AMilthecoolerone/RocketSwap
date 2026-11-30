#pragma once
#include <atomic>
#include <filesystem>
#include <string>
#include <utility>
#include "backend/Services.h"
namespace rs::backend {
inline std::atomic_bool arenaColorsBusy{false};
std::pair<bool, std::string> ApplyArenaColors(ServiceHub hub,
    const std::filesystem::path& assets, ArenaThemeConfig config, bool restore);
}
