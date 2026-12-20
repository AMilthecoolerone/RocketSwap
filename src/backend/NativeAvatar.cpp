#include "backend/LobbyAppearanceChanged.h"
#include "backend/NativeAvatar.h"
#include "backend/MatchMap.h"
#include "backend/InstantSuite.h"
#include "backend/HelperLaunchError.h"
#include "backend/NativeUnderglow.h"
#include "backend/NativePing.h"
#include "backend/NativeInventory.h"
#include "backend/RankLaunchConfig.h"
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
                               const std::filesystem::path& assets, bool restore, bool underglow = false, bool ping = false, bool inventory = false, bool matchMap = false) try {
    const auto folder = Data() / (matchMap ? L"NativeMatchMap" : inventory ? L"NativeInventory" : ping ? L"NativePing" : underglow ? L"NativeUnderglow" : L"NativeAvatar");
    const auto journal = folder / L"session.json";
    if (restore && !std::filesystem::is_regular_file(journal)) return {true, ""};
    const auto config = matchMap ? Data() / L"Profiles/match-map.json" : ping ? Data() / L"PingControl/settings.json" : Config(underglow);
    if (!restore && matchMap) {
        if (!LoadMatchMap().enabled && !LoadMapMerge().enabled) return {true, ""};
    }
    if (!restore && ping) {
        if (!std::filesystem::is_regular_file(config)) return {true, ""};
        Json settings; std::ifstream(config) >> settings;
        if (settings.value("preferencesVersion", 0) != 1 || !settings.value("enabled", false)) return {true, ""};
    }
    const bool gameBridge = ROCKETSWAP_LIVE_GAME_BRIDGE && !underglow && !ping && !matchMap;
    const bool liveLobby = ROCKETSWAP_LIVE_GAME_BRIDGE && underglow;
    if (!restore && !inventory && !ping && !matchMap && !gameBridge && !liveLobby && !(underglow ? (LoadNativeUnderglow().enabled || (LoadNativeUnderglow().camberEnabled && LoadNativeUnderglow().camberDegrees > 0.f)) : (LoadNativeAvatar().enabled || LoadInstantSuite().enabled || LoadInstantSuite().autoGG))) return {true, ""};
    const auto helper = assets / L"tools/native-avatar/runtime/RocketSwap.NativeAvatar/RocketSwap.NativeAvatar.exe";
    if (!std::filesystem::is_regular_file(helper)) return {false, "The native appearance helper is missing. Repair RocketSwap."};
    std::filesystem::create_directories(folder);
    const auto result = folder / (L"operation-" + std::to_wstring(GetCurrentProcessId()) + L".json");
    std::error_code ec;
    std::filesystem::remove(result, ec);
    std::wstring command = Quote(helper) + L" --state " + Quote(folder) + L" --result " + Quote(result);
    if (underglow) command += L" --underglow";
    if (liveLobby && !restore) command += L" --live-lobby";
    if (ping) command += L" --ping";
    if (inventory) command += L" --inventory";
    if (matchMap) command += L" --match-map";
    if (gameBridge && !restore) command += L" --developer-titles";  // starts the live game bridge
    if (!restore && !underglow && !ping && !inventory && !matchMap) {
        // Rank Spoofer edits the Play menu after this step, so the picture
        // leaves that one file stock instead of blocking the launch.
        std::ifstream rankConfig(Data() / L"rank-spoof.tsv");
        std::string rankLine;
        if (std::getline(rankConfig, rankLine) && RankDisplayRequested(rankLine)) command += L" --rank-display";
    }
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
    const auto wait = WaitForSingleObject(process.hProcess, matchMap ? 600000 : 180000);
    DWORD exit = 1;
    if (wait == WAIT_OBJECT_0) GetExitCodeProcess(process.hProcess, &exit);
    else { TerminateProcess(process.hProcess, 124); WaitForSingleObject(process.hProcess, 5000); }
    CloseHandle(process.hThread); CloseHandle(process.hProcess);
    if (wait != WAIT_OBJECT_0) return {false, matchMap ? "Match map preparation timed out. Retry after closing the game." : "Native appearance preparation timed out. Retry after closing the game."};
    Json value; std::ifstream(result) >> value;
    std::filesystem::remove(result, ec);
    const bool success = exit == 0 && value.value("success", false);
    auto message = value.value("message", std::string(matchMap ? "Match map preparation failed." : "Native appearance preparation failed."));
    if (!success) {
        // Every native session (avatar, underglow, ping, inventory, match_map) reports its
        // recovery stage and package hash, plus which helper build produced it.
        std::string reason = value.contains("technicalReason") && value["technicalReason"].is_string()
            ? value["technicalReason"].get<std::string>() : std::string{};
        if (reason.empty()) reason = std::string("stage=") + (restore ? "restore" : "prepare") + " session=" +
            (matchMap ? "match_map" : inventory ? "inventory" : ping ? "ping" : underglow ? "underglow" : "avatar") + " reason=unreported";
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
        settings.autoGG = value.value("autoGG", false);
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
        {"autoGG", settings.autoGG},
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
        settings.color = value.value("color", std::string{"A277FF"});
        settings.camberAllCars = value.value("camberAllCars", false);
        settings.camberBody = value.value("camberBody", std::string{"Body_Octane_SF.upk"});
        const float brightness = value.value("brightness", 100.0f);
        const float camber = value.value("camberDegrees", 0.0f);
        const float rearCamber = value.value("camberRearDegrees", camber);
        const float wheelSize = value.value("wheelSize", 100.0f);
        const float wheelWidth = value.value("wheelWidth", 100.0f);
        const float wheelOffset = value.value("wheelOffset", 0.0f);
        const float wheelToe = value.value("wheelToe", 0.0f);
        settings.camberEnabled = value.value("camberEnabled", camber != 0.f);
        settings.camberLinkAxles = value.value("camberLinkAxles", true);
        settings.camberDegrees = std::isfinite(camber) ? std::clamp(camber, -60.f, 60.f) : 0.f;
        settings.camberRearDegrees = std::isfinite(rearCamber) ? std::clamp(rearCamber, -60.f, 60.f) : settings.camberDegrees;
        settings.wheelSize = std::isfinite(wheelSize) ? std::clamp(wheelSize, 20.f, 200.f) : 100.f;
        settings.wheelWidth = std::isfinite(wheelWidth) ? std::clamp(wheelWidth, 20.f, 250.f) : 100.f;
        settings.wheelOffset = std::isfinite(wheelOffset) ? std::clamp(wheelOffset, -50.f, 50.f) : 0.f;
        settings.wheelToe = std::isfinite(wheelToe) ? std::clamp(wheelToe, -45.f, 45.f) : 0.f;
        settings.brightness = std::isfinite(brightness) ? std::clamp(brightness, 0.0f, MaxUnderglowBrightness) : 100.0f;
    } catch (...) {}
    return settings;
}
bool SaveNativeUnderglow(const NativeUnderglowSettings& settings, std::string& error) try {
    if (!std::isfinite(settings.camberDegrees) || !std::isfinite(settings.camberRearDegrees)) { error = "Choose a wheel tilt between -60 and 60 degrees."; return false; }
    if (!std::isfinite(settings.wheelSize) || !std::isfinite(settings.wheelWidth) || !std::isfinite(settings.wheelOffset) || !std::isfinite(settings.wheelToe)) {
        error = "Enter finite wheel stance values."; return false;
    }
    if (!std::isfinite(settings.brightness)) { error = "Choose a brightness between 0% and 200%."; return false; }
    const auto path = Config(true); std::filesystem::create_directories(path.parent_path());
    const auto stage = path.parent_path() / L"native-underglow.json.tmp";
    std::ofstream stream(stage, std::ios::binary | std::ios::trunc);
    stream << Json{{"version", 1}, {"enabled", settings.enabled},
        {"color", settings.color.size() == 6 ? settings.color : std::string{"A277FF"}},
        {"camberDegrees", std::clamp(settings.camberDegrees, -60.f, 60.f)},
        {"camberRearDegrees", std::clamp(settings.camberLinkAxles ? settings.camberDegrees : settings.camberRearDegrees, -60.f, 60.f)},
        {"camberLinkAxles", settings.camberLinkAxles},
        {"wheelSize", std::clamp(settings.wheelSize, 20.f, 200.f)},
        {"wheelWidth", std::clamp(settings.wheelWidth, 20.f, 250.f)},
        {"wheelOffset", std::clamp(settings.wheelOffset, -50.f, 50.f)},
        {"wheelToe", std::clamp(settings.wheelToe, -45.f, 45.f)},
        {"camberEnabled", settings.camberEnabled}, {"camberAllCars", settings.camberAllCars}, {"camberBody", settings.camberBody},
        {"brightness", std::clamp(settings.brightness, 0.0f, MaxUnderglowBrightness)}}.dump(2); stream.close();
    if (!stream || !MoveFileExW(stage.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code ec; std::filesystem::remove(stage, ec);
        error = "The underglow setting could not be saved."; return false;
    }
    NotifyLobbyAppearanceChanged();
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
namespace {
struct KnownMatchMap { const char* label; const char* file; };
constexpr KnownMatchMap kKnownMatchMaps[] = {
    {"AquaDome", "Underwater_P.upk"},
    {"AquaDome (Salty Shallows)", "Underwater_GRS_P.upk"},
    {"Beckwith Park", "Park_P.upk"},
    {"Beckwith Park (Gotham Night)", "Park_Bman_P.upk"},
    {"Beckwith Park (Midnight)", "Park_Night_P.upk"},
    {"Beckwith Park (Snowy)", "Park_Snowy_P.upk"},
    {"Beckwith Park (Stormy)", "Park_Rainy_P.upk"},
    {"Champions Field", "CS_P.upk"},
    {"Champions Field (Day)", "CS_Day_P.upk"},
    {"Champions Field (Nike FC)", "CS_HW_P.upk"},
    {"Deadeye Canyon", "Outlaw_P.upk"},
    {"Deadeye Canyon (Oasis)", "Outlaw_Oasis_P.upk"},
    {"DFH Stadium", "Stadium_P.upk"},
    {"DFH Stadium (10th Anniversary)", "Stadium_10A_P.upk"},
    {"DFH Stadium (Circuit)", "Stadium_Race_Day_P.upk"},
    {"DFH Stadium (Day)", "Stadium_Day_P.upk"},
    {"DFH Stadium (Snowy)", "Stadium_Winter_P.upk"},
    {"DFH Stadium (Stormy)", "Stadium_Foggy_P.upk"},
    {"Drift Woods", "Woods_P.upk"},
    {"Drift Woods (Night)", "Woods_Night_P.upk"},
    {"Estadio Vida", "Paname_Dusk_P.upk"},
    {"Farmstead", "Farm_P.upk"},
    {"Farmstead (Night)", "Farm_Night_P.upk"},
    {"Farmstead (Pitched)", "Farm_GRS_P.upk"},
    {"Farmstead (Spooky)", "Farm_HW_P.upk"},
    {"Forbidden Temple", "CHN_Stadium_P.upk"},
    {"Forbidden Temple (Day)", "CHN_Stadium_Day_P.upk"},
    {"Forbidden Temple (Fire & Ice)", "FNI_Stadium_P.upk"},
    {"Futura Garden", "FF_Dusk_P.upk"},
    {"Mannfield", "EuroStadium_P.upk"},
    {"Mannfield (Dusk)", "EuroStadium_Dusk_P.upk"},
    {"Mannfield (Night)", "EuroStadium_Night_P.upk"},
    {"Mannfield (Snowy)", "EuroStadium_SnowNight_P.upk"},
    {"Mannfield (Stormy)", "EuroStadium_Rainy_P.upk"},
    {"Neo Tokyo", "NeoTokyo_Standard_P.upk"},
    {"Neo Tokyo (Arcade)", "NeoTokyo_Arcade_P.upk"},
    {"Neo Tokyo (Comic)", "NeoTokyo_Toon_P.upk"},
    {"Neo Tokyo (Hacked)", "NeoTokyo_Hax_P.upk"},
    {"Neon Fields", "Music_P.upk"},
    {"Rivals Arena", "BB_P.upk"},
    {"Salty Shores", "Beach_P.upk"},
    {"Salty Shores (Night)", "Beach_Night_P.upk"},
    {"Salty Shores (Salty Fest)", "Beach_Night_GRS_P.upk"},
    {"Sovereign Heights", "Street_P.upk"},
    {"Starbase ARC", "ARC_Standard_P.upk"},
    {"Starbase ARC (Aftermath)", "ARC_Darc_P.upk"},
    {"The Block", "Mall_Day_P.upk"},
    {"Urban Central", "TrainStation_P.upk"},
    {"Urban Central (Dawn)", "TrainStation_Dawn_P.upk"},
    {"Urban Central (Night)", "TrainStation_Night_P.upk"},
    {"Utopia Coliseum", "UtopiaStadium_P.upk"},
    {"Utopia Coliseum (Dusk)", "UtopiaStadium_Dusk_P.upk"},
    {"Utopia Coliseum (Gilded)", "UtopiaStadium_Lux_P.upk"},
    {"Utopia Coliseum (Snowy)", "UtopiaStadium_Snow_P.upk"},
    {"Utopia Field (Day)", "UF_Day_P.upk"},
    {"Utopia Field (Night)", "UF_Night_P.upk"},
    {"Wasteland", "Wasteland_S_P.upk"},
    {"Wasteland (Night)", "Wasteland_Night_S_P.upk"},
    {"Wasteland (Pitched)", "Wasteland_GRS_P.upk"},
};
std::string LowerAscii(std::string value) {
    for (auto& ch : value) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return value;
}
}
MatchMapSettings LoadMatchMap() {
    MatchMapSettings settings;
    try {
        const auto path = Data() / L"Profiles/match-map.json";
        if (!std::filesystem::exists(path)) return settings;
        Json value; std::ifstream(path) >> value;
        settings.enabled = value.value("enabled", false);
        const std::string donor = value.value("donor", std::string{"Stadium_P.upk"});
        if (!donor.empty() && donor.find('/') == std::string::npos &&
            donor.find('\\') == std::string::npos && donor.find("..") == std::string::npos &&
            LowerAscii(donor).ends_with("_p.upk")) {
            settings.donor = donor;
        }
    } catch (...) {}
    return settings;
}
bool SaveMatchMap(const MatchMapSettings& settings, std::string& error) try {
    const std::string donor = settings.donor;
    if (settings.enabled && (donor.empty() || donor.find('/') != std::string::npos ||
        donor.find('\\') != std::string::npos || donor.find("..") != std::string::npos ||
        !LowerAscii(donor).ends_with("_p.upk"))) {
        error = "Choose a valid standard Soccar arena."; return false;
    }
    const auto path = Data() / L"Profiles/match-map.json";
    std::filesystem::create_directories(path.parent_path());
    const auto stage = path.parent_path() / L"match-map.json.tmp";
    std::ofstream stream(stage, std::ios::binary | std::ios::trunc);
    stream << Json{{"version", 1}, {"enabled", settings.enabled}, {"donor", donor}}.dump(2);
    stream.close();
    if (!stream || !MoveFileExW(stage.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code ec; std::filesystem::remove(stage, ec);
        error = "Match map override settings could not be saved."; return false;
    }
    // Map Merge uses the same arena files; only one of the two can be on.
    if (settings.enabled) {
        auto merge = LoadMapMerge();
        if (merge.enabled) { merge.enabled = false; std::string ignored; SaveMapMerge(merge, ignored); }
    }
    return true;
} catch (...) { error = "Match map override settings could not be saved."; return false; }
namespace {
bool ValidArenaFile(const std::string& name) {
    return !name.empty() && name.find('/') == std::string::npos && name.find('\\') == std::string::npos &&
           name.find("..") == std::string::npos && LowerAscii(name).ends_with("_p.upk");
}
}
MapMergeSettings LoadMapMerge() {
    MapMergeSettings settings;
    try {
        const auto path = Data() / L"Profiles/map-merge.json";
        if (!std::filesystem::exists(path)) return settings;
        Json value; std::ifstream(path) >> value;
        settings.enabled = value.value("enabled", false);
        const std::string field = value.value("field", settings.field);
        const std::string background = value.value("background", settings.background);
        if (ValidArenaFile(field)) settings.field = field;
        if (ValidArenaFile(background)) settings.background = background;
    } catch (...) {}
    return settings;
}
bool SaveMapMerge(const MapMergeSettings& settings, std::string& error) try {
    if (!ValidArenaFile(settings.field) || !ValidArenaFile(settings.background)) {
        error = "Choose a valid field arena and background arena."; return false;
    }
    const auto path = Data() / L"Profiles/map-merge.json";
    std::filesystem::create_directories(path.parent_path());
    const auto stage = path.parent_path() / L"map-merge.json.tmp";
    std::ofstream stream(stage, std::ios::binary | std::ios::trunc);
    stream << Json{{"version", 1}, {"enabled", settings.enabled}, {"field", settings.field},
                   {"background", settings.background}}.dump(2);
    stream.close();
    if (!stream || !MoveFileExW(stage.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code ec; std::filesystem::remove(stage, ec);
        error = "Map Merge settings could not be saved."; return false;
    }
    if (settings.enabled) {
        auto match = LoadMatchMap();
        if (match.enabled) { match.enabled = false; std::string ignored; SaveMatchMap(match, ignored); }
    }
    return true;
} catch (...) { error = "Map Merge settings could not be saved."; return false; }
std::string MatchMapLabel(const std::string& donorFile) {
    const std::string want = LowerAscii(donorFile);
    for (const auto& item : kKnownMatchMaps) {
        if (LowerAscii(item.file) == want) return item.label;
    }
    return donorFile;
}
std::vector<MatchMapOption> DiscoverMatchMaps(const std::filesystem::path& gameRoot) {
    std::vector<MatchMapOption> result;
    if (gameRoot.empty()) {
        for (const auto& item : kKnownMatchMaps) result.push_back({item.label, item.file});
        return result;
    }
    const auto cooked = gameRoot / L"TAGame" / L"CookedPCConsole";
    std::error_code ec;
    if (!std::filesystem::is_directory(cooked, ec)) {
        for (const auto& item : kKnownMatchMaps) result.push_back({item.label, item.file});
        return result;
    }
    std::map<std::string, std::string> existing;
    for (const auto& entry : std::filesystem::directory_iterator(cooked, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        const std::string name = entry.path().filename().string();
        existing.emplace(LowerAscii(name), name);
    }
    for (const auto& item : kKnownMatchMaps) {
        auto it = existing.find(LowerAscii(item.file));
        if (it != existing.end()) result.push_back({item.label, it->second});
    }
    std::sort(result.begin(), result.end(), [](const MatchMapOption& a, const MatchMapOption& b) {
        return a.label < b.label;
    });
    return result;
}
bool MatchMapSessionActive() {
    try {
        std::error_code ec;
        return std::filesystem::is_regular_file(Data() / L"NativeMatchMap" / L"session.json", ec);
    } catch (...) { return false; }
}
std::pair<bool, std::string> PrepareMatchMap(const std::filesystem::path& game, const std::filesystem::path& assets) {
    return Run(game, assets, false, false, false, false, true);
}
std::pair<bool, std::string> RestoreMatchMap(const std::filesystem::path& assets, const std::filesystem::path& game) {
    return Run(game, assets, true, false, false, false, true);
}
}
