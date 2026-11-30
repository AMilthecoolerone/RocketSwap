#pragma once
#include "backend/Services.h"
#include <filesystem>
#include <string>
#include <utility>

namespace rs::backend {
bool ExtraLobbyReady();
std::pair<bool, std::string> RestoreRemovedMenuText(const std::filesystem::path& game,
    const std::filesystem::path& assets);
std::pair<bool, std::string> ApplyExtraLobby(ServiceHub services, const std::filesystem::path& assets,
    bool restore = false);
}
