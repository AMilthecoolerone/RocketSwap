#pragma once
#include <filesystem>
#include <string>
#include <utility>

namespace rs::backend {
struct NativeAvatarSettings {
    bool enabled = false;
    std::filesystem::path image;
};
NativeAvatarSettings LoadNativeAvatar();
bool SaveNativeAvatar(const NativeAvatarSettings& settings, std::string& error);
std::pair<bool, std::string> PrepareNativeAvatar(const std::filesystem::path& game,
                                              const std::filesystem::path& assets);
std::pair<bool, std::string> RestoreNativeAvatar(const std::filesystem::path& assets,
    const std::filesystem::path& game = {});
}
