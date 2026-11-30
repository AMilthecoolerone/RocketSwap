#pragma once
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace rs::backend {
inline constexpr float MaxUnderglowBrightness = 200.0f;
struct NativeUnderglowSettings {
    bool enabled = false;
    float brightness = 100.0f;
    float camberDegrees = 0.0f;
    bool camberEnabled = false;
    bool camberAllCars = false;
    std::string camberBody = "Body_Octane_SF.upk";
};
std::vector<std::pair<std::string, std::string>> WheelCamberBodies(const std::filesystem::path& assets);
NativeUnderglowSettings LoadNativeUnderglow();
bool SaveNativeUnderglow(const NativeUnderglowSettings& settings, std::string& error);
std::pair<bool, std::string> PrepareNativeUnderglow(const std::filesystem::path& game,
                                                const std::filesystem::path& assets);
std::pair<bool, std::string> RestoreNativeUnderglow(const std::filesystem::path& assets,
    const std::filesystem::path& game = {});
}
