#include "backend/NativeUnderglow.h"
#include <windows.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

int main() {
    namespace fs = std::filesystem;
    const auto temporary = fs::temp_directory_path();
    const auto fixture = temporary / (L"rs-underglow-settings-" +
        std::to_wstring(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(fixture);
    wchar_t previous[32768]{};
    const auto previousSize = GetEnvironmentVariableW(L"LOCALAPPDATA", previous, 32768);
    struct Cleanup {
        fs::path path, parent; std::wstring previous;
        ~Cleanup() {
            SetEnvironmentVariableW(L"LOCALAPPDATA", previous.empty() ? nullptr : previous.c_str());
            if (path.parent_path() == parent && path.filename().wstring().starts_with(L"rs-underglow-settings-")) {
                std::error_code error; fs::remove_all(path, error);
            }
        }
    } cleanup{fixture, temporary, previousSize ? previous : L""};
    if (!SetEnvironmentVariableW(L"LOCALAPPDATA", fixture.c_str())) throw std::runtime_error("Fixture environment failed");
    const auto check = [](bool value){if(!value)throw std::runtime_error("Underglow settings contract failed");};
    auto config = rs::backend::LoadNativeUnderglow();
    check(!config.enabled && config.brightness == 100.f);
    const auto path = fixture / L"RocketSwapRS/Profiles/native-underglow.json";
    fs::create_directories(path.parent_path());
    std::ofstream(path) << R"({"version":1,"enabled":true})";
    config = rs::backend::LoadNativeUnderglow();
    check(config.enabled && config.brightness == 100.f);
    std::string error;
    check(config.camberDegrees == 0.f);
    check(!config.camberAllCars && config.camberBody == "Body_Octane_SF.upk");
    config.camberBody = "Body_Backfire_SF.upk";
    config.camberAllCars = true;
    config.camberEnabled = true;
    config.camberDegrees = 20.f;
    config.brightness = 25.f;
    check(rs::backend::SaveNativeUnderglow(config, error));
    check(rs::backend::LoadNativeUnderglow().brightness == 25.f);
    check(rs::backend::LoadNativeUnderglow().camberDegrees == 20.f);
    check(rs::backend::LoadNativeUnderglow().camberAllCars);
    check(rs::backend::LoadNativeUnderglow().camberBody == "Body_Backfire_SF.upk");
    config.brightness = 150.f;
    check(rs::backend::SaveNativeUnderglow(config, error));
    check(rs::backend::LoadNativeUnderglow().brightness == 150.f);
    config.enabled = false;
    check(rs::backend::SaveNativeUnderglow(config, error));
    config = rs::backend::LoadNativeUnderglow();
    check(!config.enabled && config.brightness == 150.f);
    config.brightness = std::numeric_limits<float>::quiet_NaN();
    check(!rs::backend::SaveNativeUnderglow(config, error));
    check(rs::backend::LoadNativeUnderglow().brightness == 150.f);
    config.brightness = 500.f;
    check(rs::backend::SaveNativeUnderglow(config, error));
    check(rs::backend::LoadNativeUnderglow().brightness == 200.f);
    config.brightness = -1.f;
    check(rs::backend::SaveNativeUnderglow(config, error));
    check(rs::backend::LoadNativeUnderglow().brightness == 0.f);
    check(rs::backend::LoadNativeUnderglow().camberDegrees == 20.f);
    config.camberDegrees = 100.f;
    check(rs::backend::SaveNativeUnderglow(config, error));
    check(rs::backend::LoadNativeUnderglow().camberDegrees == 60.f);
    config.camberDegrees = std::numeric_limits<float>::quiet_NaN();
    check(!rs::backend::SaveNativeUnderglow(config, error));
    check(rs::backend::LoadNativeUnderglow().camberDegrees == 60.f);
    config = rs::backend::LoadNativeUnderglow();
    config.camberAllCars = false;
    config.camberEnabled = false;
    check(rs::backend::SaveNativeUnderglow(config, error));
    check(!rs::backend::LoadNativeUnderglow().camberEnabled);
    check(rs::backend::LoadNativeUnderglow().camberDegrees == 60.f);
    config.camberDegrees = 0.f;
    check(rs::backend::SaveNativeUnderglow(config, error));
    check(rs::backend::LoadNativeUnderglow().camberDegrees == 0.f);
    check(!rs::backend::LoadNativeUnderglow().camberAllCars);
    check(rs::backend::LoadNativeUnderglow().camberBody == "Body_Backfire_SF.upk");
    const auto bodies = rs::backend::WheelCamberBodies(fs::current_path() / L"assets");
    bool octane = false;
    for (const auto& entry : bodies) if (entry.first == "Octane" && entry.second == "Body_Octane_SF.upk") octane = true;
    check(octane);
    check(rs::backend::WheelCamberBodies(fixture / L"missing-assets").empty());
    std::cout << "PASS actual settings: defaults, legacy config, saved brightness, toggle retention and bounds\n";
}
