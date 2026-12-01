#pragma once

// Rocket League package keys are not shipped in git. RocketSwap downloads them
// from the project's data host, checks them against the update signing key
// (kGameKeysFormat in UpdateSignature.h), keeps a verified copy and writes it
// where the helper programs read their keys.

#include <filesystem>
#include <string>

namespace rs::update {

struct GameKeysResult {
    bool ok = false;
    std::string message;  // For the user when !ok; a short status otherwise.
};

// Makes sure the helpers under |assets| have verified game keys. Downloads new
// keys when the host has a newer signed version, at most once every 30
// minutes. Works offline once keys have been downloaded. Thread-safe.
GameKeysResult EnsureGameKeys(const std::filesystem::path& assets);

// True when the helpers under |assets| have keys installed. No network; safe
// on the UI thread. EnsureGameKeys runs at startup and before each launch.
bool HaveGameKeys(const std::filesystem::path& assets);

// Shown when a feature needs the keys before they have been downloaded.
inline constexpr char kGameKeysMissing[] =
    "RocketSwap is still downloading the game keys. Check your internet connection, "
    "restart RocketSwap and try again.";

}  // namespace rs::update
