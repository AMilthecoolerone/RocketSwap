#pragma once
#include <filesystem>
#include "backend/Types.h"

namespace rs::backend {
// Launchers can report the containing folder. Every package operation needs
// the actual game root, alongside TAGame and Binaries, rather than that parent.
inline std::filesystem::path NormalizeGameInstallRoot(const std::filesystem::path& selected) {
    if (selected.empty()) return {};
    for (const auto& root : {selected, selected / L"rocketleague",
             selected / L"steamapps" / L"common" / L"rocketleague"}) {
        std::error_code error;
        if (std::filesystem::is_regular_file(root / L"Binaries/Win64/RocketLeague.exe", error) &&
            std::filesystem::is_directory(root / L"TAGame/CookedPCConsole", error))
            return root.lexically_normal();
    }
    return {};
}
inline std::filesystem::path SelectGameInstallRoot(LaunchPlatform platform,
        const std::filesystem::path& manual, const std::filesystem::path& epic,
        const std::filesystem::path& steam) {
    if (platform == LaunchPlatform::Heroic) return manual.empty() ? epic : manual;
    const auto& detected = platform == LaunchPlatform::Steam ? steam : epic;
    return detected.empty() ? manual : detected;
}
}
