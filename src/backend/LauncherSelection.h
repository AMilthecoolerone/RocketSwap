#pragma once
#include <cstddef>
#include <vector>

#include "backend/Types.h"

namespace rs::backend {

// The launcher to keep selected after detection runs. Normally the preferred
// launcher stays unless it is no longer detected, in which case the first
// detected one is used. While a launch is being prepared (locked) the selection
// never changes: switching it would move the game folder and save profile under
// the running preparation.
inline LaunchPlatform ChooseLauncher(LaunchPlatform preferred, const std::vector<PlatformStatus>& platforms,
                                     bool locked) {
    if (locked) return preferred;
    for (const PlatformStatus& platform : platforms)
        if (platform.platform == preferred && platform.detected) return preferred;
    for (const PlatformStatus& platform : platforms)
        if (platform.detected) return platform.platform;
    return preferred;
}

}  // namespace rs::backend
