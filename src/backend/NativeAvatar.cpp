#include "backend/NativeAvatar.h"
#include "backend/InstantSuite.h"
#include "backend/HelperLaunchError.h"
#include "backend/NativeUnderglow.h"
#include "backend/NativePing.h"
#include "backend/NativeInventory.h"
#include "app/PrivateBuildArchive.h"
#include <windows.h>
#include <nlohmann/json.hpp>
#include <fstream>
#include <algorithm>
#include <cmath>
#include <map>
#include <sstream>
#include <cctype>

namespace rs::backend {
namespace {
using Json = nlohmann::json;
std::filesystem::path Data() {
    wchar_t local[32768]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, 32768))
        throw std::runtime_error("Local settings are unavailable.");
    return std::filesystem::path(local) / L"RocketSwapRS";
}
std::filesystem::path Config(bool underglow = false) {
    return Data() / (underglow ? L"Profiles/native-underglow.json" : L"Profiles/native-avatar.json");
}
std::wstring Quote(const std::filesystem::path& path) { return L"\"" + path.wstring() + L"\""; }
std::string Utf8Path(const std::filesystem::path& path) {
    const auto value = path.u8string();
    return std::string(value.begin(), value.end());
}
std::pair<bool, std::string> Run(const std::filesystem::path& game,
                               const std::filesystem::path& assets, bool restore, bool underglow = false, bool ping = false, bool inventory = false) try {
    const auto folder = Data() / (inventory ? L"NativeInventory" : ping ? L"NativePing" : underglow ? L"NativeUnderglow" : L"NativeAvatar");
    const auto journal = folder / L"session.json";
    if (restore && !std::filesystem::is_regular_file(journal)) return {true, ""};
    const auto config = ping ? Data() / L"PingControl/settings.json" : Config(underglow);
    if (!restore && ping) {
        if (!std::filesystem::is_regular_file(config)) return {true, ""};
        Json settings; std::ifstream(config) >> settings;
        if (settings.value("preferencesVersion", 0) != 1 || !settings.value("enabled", false)) return {true, ""};
    }
    if (!restore && !inventory && !ping && !(underglow ? (LoadNativeUnderglow().enabled || (LoadNativeUnderglow().camberEnabled && LoadNativeUnderglow().camberDegrees > 0.f)) : (LoadNativeAvatar().enabled || LoadInstantSuite().enabled))) return {true, ""};
    const auto helper = assets / L"tools/native-avatar/runtime/RocketSwap.NativeAvatar/RocketSwap.NativeAvatar.exe";
    if (!std::filesystem::is_regular_file(helper)) return {false, "The native appearance helper is missing. Repair RocketSwap."};
    std::filesystem::create_directories(folder);
    const auto result = folder / (L"operation-" + std::to_wstring(GetCurrentProcessId()) + L".json");
    std::error_code ec;
    std::filesystem::remove(result, ec);
    std::wstring command = Quote(helper) + L" --state " + Quote(folder) + L" --result " + Quote(result);
    if (underglow) command += L" --underglow";
    if (ping) command += L" --ping";
    if (inventory) command += L" --inventory";
    // Restore also gets the game folder in use now, so a session recorded in
    // a folder that was since moved or reinstalled can still be resolved.
    if (restore) { command += L" --restore"; if (!game.empty()) command += L" --game " + Quote(game); }
    else command += L" --game " + Quote(game) + L" --config " + Quote(config) +
        L" --keys " + Quote(assets / L"tools/custom-textures/keys.txt") +
        L" --parent " + std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW si{sizeof(si)};
    si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(helper.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, helper.parent_path().c_str(), &si, &process))
        return {false, HelperLaunchError(GetLastError())};
    const auto wait = WaitForSingleObject(process.hProcess, 180000);
    DWORD exit = 1;
    if (wait == WAIT_OBJECT_0) GetExitCodeProcess(process.hProcess, &exit);
    else { TerminateProcess(process.hProcess, 124); WaitForSingleObject(process.hProcess, 5000); }
    CloseHandle(process.hThread); CloseHandle(process.hProcess);
    if (wait != WAIT_OBJECT_0) return {false, "Native appearance preparation timed out. Retry after closing the game."};
    Json value; std::ifstream(result) >> value;
    std::filesystem::remove(result, ec);
    const bool success = exit == 0 && value.value("success", false);
    auto message = value.value("message", std::string("Native appearance preparation failed."));
    if (!success) {
        // Every native session (avatar, underglow, ping, inventory) reports its
        // recovery stage and package hash, plus which helper build produced it.
        std::string reason = value.contains("technicalReason") && value["technicalReason"].is_string()
            ? value["technicalReason"].get<std::string>() : std::string{};
        if (reason.empty()) reason = std::string("stage=") + (restore ? "restore" : "prepare") + " session=" +
            (inventory ? "inventory" : ping ? "ping" : underglow ? "underglow" : "avatar") + " reason=unreported";
        message += "\nTechnical cause:\n" + reason;
        try {
            const auto hash = app::PrivateBuildFileHash(helper);
            if (!hash.empty()) message += " installed_native_helper_sha256_prefix=" + hash.substr(0, 12);
        } catch (...) {}
    }
    return {success, std::move(message)};
} catch (const std::exception&) {
    return {false, "Native appearance preparation stopped. Recovery files were kept."};
}
}
NativeAvatarSettings LoadNativeAvatar() {
    NativeAvatarSettings settings;
    try {
        if (!std::filesystem::exists(Config())) return settings;
        Json value; std::ifstream(Config()) >> value;
        settings.image = std::filesystem::u8path(value.value("image", std::string{}));
        settings.enabled = value.value("enabled", false);
    } catch (...) {}
    return settings;
}
bool SaveNativeAvatar(const NativeAvatarSettings& settings, std::string& error) try {
    if (settings.enabled && !std::filesystem::is_regular_file(settings.image)) {
        error = "Choose an accessible image first."; return false;
    }
    const auto path = Config(); std::filesystem::create_directories(path.parent_path());
    const auto stage = path.parent_path() / L"native-avatar.json.tmp";
    std::ofstream stream(stage, std::ios::binary | std::ios::trunc);
    stream << Json{{"version", 1}, {"enabled", settings.enabled}, {"image", Utf8Path(settings.image)}}.dump(2);
    stream.close();
    if (!stream || !MoveFileExW(stage.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code ec; std::filesystem::remove(stage, ec);
        error = "The native profile picture could not be saved."; return false;
    }
    return true;
} catch (...) { error = "The native profile picture could not be saved."; return false; }
std::pair<bool, std::string> PrepareNativeAvatar(const std::filesystem::path& game, const std::filesystem::path& assets) {
    return Run(game, assets, false);
}
std::pair<bool, std::string> RestoreNativeAvatar(const std::filesystem::path& assets, const std::filesystem::path& game) {
    return Run(game, assets, true);
}
InstantSuiteSettings LoadInstantSuite() {
    InstantSuiteSettings settings;
    try {
        Json value; std::ifstream(Data() / L"Profiles/instant-suite.json") >> value;
        settings.enabled = value.value("enabled", false);
        settings.queue = value.value("queue", true);
        settings.casual = value.value("casual", false);
        settings.privateMatches = value.value("privateMatches", false);
        settings.action = value.value("action", std::string{"freeplay"});
        settings.map = value.value("map", std::string{"current"});
        const float delay = value.value("delay", 1.f);
        settings.delay = std::isfinite(delay) ? std::clamp(delay, 0.f, 30.f) : 1.f;
    } catch (...) {}
    return settings;
}
bool SaveInstantSuite(const InstantSuiteSettings& settings, std::string& error) try {
    if (!std::isfinite(settings.delay) || (settings.action != "stay" && settings.action != "freeplay" && settings.action != "menu")) {
        error = "Choose a supported action and a delay from 0 to 30 seconds."; return false;
    }
    const std::vector<std::string> maps = {"current", "random", "Stadium_P", "EuroStadium_P", "CS_P", "Park_P", "TrainStation_P"};
    if (std::find(maps.begin(), maps.end(), settings.map) == maps.end()) {
        error = "Choose a supported Freeplay arena."; return false;
    }
    const auto path = Data() / L"Profiles/instant-suite.json";
    std::filesystem::create_directories(path.parent_path());
    const auto stage = path.parent_path() / L"instant-suite.json.tmp";
    std::ofstream stream(stage, std::ios::binary | std::ios::trunc);
    stream << Json{{"version", 1}, {"enabled", settings.enabled}, {"queue", settings.queue},
        {"casual", settings.casual}, {"privateMatches", settings.privateMatches},
        {"action", settings.action}, {"map", "current"}, {"delay", std::clamp(settings.delay, 0.f, 30.f)}}.dump(2);
    stream.close();
    if (!stream || !MoveFileExW(stage.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code ec; std::filesystem::remove(stage, ec);
        error = "Instant Suite settings could not be saved."; return false;
    }
    return true;
} catch (...) { error = "Instant Suite settings could not be saved."; return false; }
std::vector<std::pair<std::string, std::string>> WheelCamberBodies(const std::filesystem::path& assets) {
    std::vector<std::pair<std::string, std::string>> result;
    try {
        Json manifest;
        std::ifstream(assets / L"tools/native-avatar/runtime/RocketSwap.NativeAvatar/_internal/WheelCamberBodies.json") >> manifest;
        auto lower = [](std::string value) { for (auto& ch : value) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch))); return value; };
        std::map<std::string, std::string> labels;
        std::ifstream catalog(assets / L"catalog/items.tsv");
        std::string line;
        while (std::getline(catalog, line)) {
            std::istringstream row(line);
            std::string id, slot, name, rarity, package;
            if (std::getline(row, id, '\t') && std::getline(row, slot, '\t') &&
                std::getline(row, name, '\t') && std::getline(row, rarity, '\t') && std::getline(row, package, '\t') && slot == "Body")
                labels.try_emplace(lower(package), name);
        }
        for (auto it = manifest.begin(); it != manifest.end(); ++it) {
            auto label = labels.find(lower(it.key()));
            result.emplace_back(label == labels.end() ? it.key() : label->second, it.key());
        }
        std::sort(result.begin(), result.end());
    } catch (...) { result.clear(); }
    return result;
}
NativeUnderglowSettings LoadNativeUnderglow() {
    NativeUnderglowSettings settings;
    try {
        Json value; std::ifstream(Config(true)) >> value;
        settings.enabled = value.value("enabled", false);
        settings.camberAllCars = value.value("camberAllCars", false);
        settings.camberBody = value.value("camberBody", std::string{"Body_Octane_SF.upk"});
        const float brightness = value.value("brightness", 100.0f);
        const float camber = value.value("camberDegrees", 0.0f);
        settings.camberEnabled = value.value("camberEnabled", camber > 0.f);
        settings.camberDegrees = std::isfinite(camber) ? std::clamp(camber, 0.f, 45.f) : 0.f;
        settings.brightness = std::isfinite(brightness) ? std::clamp(brightness, 0.0f, MaxUnderglowBrightness) : 100.0f;
    } catch (...) {}
    return settings;
}
bool SaveNativeUnderglow(const NativeUnderglowSettings& settings, std::string& error) try {
    if (!std::isfinite(settings.camberDegrees)) { error = "Choose a wheel tilt between 0 and 45 degrees."; return false; }
    if (!std::isfinite(settings.brightness)) { error = "Choose a brightness between 0% and 200%."; return false; }
    const auto path = Config(true); std::filesystem::create_directories(path.parent_path());
    const auto stage = path.parent_path() / L"native-underglow.json.tmp";
    std::ofstream stream(stage, std::ios::binary | std::ios::trunc);
    stream << Json{{"version", 1}, {"enabled", settings.enabled},
        {"camberDegrees", std::clamp(settings.camberDegrees, 0.f, 45.f)},
        {"camberEnabled", settings.camberEnabled}, {"camberAllCars", settings.camberAllCars}, {"camberBody", settings.camberBody},
        {"brightness", std::clamp(settings.brightness, 0.0f, MaxUnderglowBrightness)}}.dump(2); stream.close();
    if (!stream || !MoveFileExW(stage.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code ec; std::filesystem::remove(stage, ec);
        error = "The underglow setting could not be saved."; return false;
    }
    return true;
} catch (...) { error = "The underglow setting could not be saved."; return false; }
std::pair<bool, std::string> PrepareNativeUnderglow(const std::filesystem::path& game, const std::filesystem::path& assets) {
    return Run(game, assets, false, true);
}
std::pair<bool, std::string> RestoreNativeUnderglow(const std::filesystem::path& assets, const std::filesystem::path& game) {
    return Run(game, assets, true, true);
}
std::pair<bool, std::string> PrepareNativePing(const std::filesystem::path& game, const std::filesystem::path& assets) {
    return Run(game, assets, false, false, true);
}
std::pair<bool, std::string> RestoreNativePing(const std::filesystem::path& assets) {
    return Run({}, assets, true, false, true);
}
std::pair<bool,std::string> PrepareNativeInventory(const std::filesystem::path& game,const std::filesystem::path& assets) {
    return Run(game,assets,false,false,false,true);
}
std::pair<bool,std::string> RestoreNativeInventory(const std::filesystem::path& assets) {
    return Run({},assets,true,false,false,true);
}
}
