#pragma once

#include <algorithm>
#include <cctype>
#include <string>

namespace rs::backend {
enum class PlayerPlatform { Unknown, Pc, PlayStation, Xbox, NintendoSwitch };

// PrimaryId is Platform|AccountId|SplitScreenIndex. Do not classify an
// account by its display name or assume an unrecognized platform is a PC.
inline PlayerPlatform PlatformFromPrimaryId(const std::string& primaryId) {
    const auto separator = primaryId.find('|');
    if (separator == std::string::npos || separator + 1 >= primaryId.size() ||
        primaryId[separator + 1] == '|') return PlayerPlatform::Unknown;
    std::string platform = primaryId.substr(0, separator);
    std::transform(platform.begin(), platform.end(), platform.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (platform == "steam" || platform == "epic") return PlayerPlatform::Pc;
    if (platform == "ps4" || platform == "ps5" || platform == "psn")
        return PlayerPlatform::PlayStation;
    if (platform == "xboxone" || platform == "xbox" || platform == "xbl" ||
        platform == "xboxseries") return PlayerPlatform::Xbox;
    if (platform == "switch" || platform == "nintendoswitch" || platform == "nintendo")
        return PlayerPlatform::NintendoSwitch;
    return PlayerPlatform::Unknown;
}
} // namespace rs::backend
