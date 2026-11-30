#pragma once

#include <cstddef>
#include <filesystem>

namespace rs::app {

struct LegacyCleanupResult {
    bool detected = false;
    std::size_t filesRemoved = 0;
    std::size_t directoriesRemoved = 0;
    std::size_t failures = 0;
};

// Removes only known RocketSwap 1.x managed runtime artifacts from the folder
// that now contains the native app. User settings, authentication, backups,
// mods, caches, and work/configuration folders are deliberately left alone.
LegacyCleanupResult CleanupLegacyCSharpInstall(const std::filesystem::path& installDirectory);

// RocketSwap no longer signs in. Removes the sign-in this app saved before
// (protected session, profile, cached avatars and install ID under
// %LOCALAPPDATA%\RocketSwapRS\Auth and the QA launcher's Auth folder) and its
// device key from Windows. Returns how many items were removed.
std::size_t RemoveRetiredSignIn();

}  // namespace rs::app
