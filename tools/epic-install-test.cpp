#include "backend/EpicGameInstall.h"
#include <chrono>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;
using nlohmann::json;
using rs::backend::FindEpicRocketLeagueRoot;

void Check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void Write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    file << text;
    Check(bool(file), "Could not write fixture");
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--program-data") {
        const auto root = FindEpicRocketLeagueRoot(fs::u8path(argv[2]));
        Check(!root.empty(), "No complete Epic Rocket League installation found");
        const auto text = root.u8string();
        std::cout << "PASS read-only Epic detection: "
                  << std::string(text.begin(), text.end()) << '\n';
        return 0;
    }
    const auto fixture = fs::temp_directory_path() / ("rs-epic-install-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(fixture);
    struct Cleanup {
        fs::path root;
        ~Cleanup() { std::error_code error; fs::remove_all(root, error); }
    } cleanup{fixture};
    const auto data = fixture / "ProgramData";
    const auto current = data / "Epic/EpicOnlineServicesShared/InstallHelper/InstalledItems/game.egi";
    const auto legacy = data / "Epic/EpicGamesLauncher/Data/Manifests/game.item";
    const auto list = data / "Epic/UnrealEngineLauncher/LauncherInstalled.dat";
    const auto game = fixture / "Epic Games/rocketleague";
    const auto other = fixture / "other/rocketleague";
    const auto unicode = fixture / fs::u8path("\xe6\xb5\x8b\xe8\xaf\x95") / "rocketleague";
    for (const auto& root : {game, other, unicode}) {
        Write(root / "Binaries/Win64/RocketLeague.exe", "fixture only");
        fs::create_directories(root / "TAGame/CookedPCConsole");
    }
    const auto pathText = [](const fs::path& path) {
        const auto text = path.u8string();
        return std::string(text.begin(), text.end());
    };
    const json egi = {{"v4", {{"state", "Installed"}, {"artifactId", "Sugar"},
        {"dir", pathText(game)}, {"manifestData", {{"launchExe", "Binaries/Win64/Launcher.exe"}}}}}};
    const json item = {{"AppName", "Sugar"}, {"DisplayName", "Rocket League"},
        {"InstallLocation", pathText(other)}, {"bIsIncompleteInstall", false}};

    Check(FindEpicRocketLeagueRoot(data).empty(), "Missing records detected a game");
    Write(current, egi.dump());
    Check(!fs::exists(legacy.parent_path()), "Regression fixture unexpectedly has legacy manifests");
    Check(FindEpicRocketLeagueRoot(data) == game, "EGI-only installation was missed");
    Write(legacy, item.dump());
    Check(FindEpicRocketLeagueRoot(data) == game, "New registration did not take precedence");
    Write(current, "{truncated");
    Check(FindEpicRocketLeagueRoot(data) == other, "Malformed EGI prevented legacy fallback");
    Write(legacy, "[]");
    Write(list, json{{"InstallationList", json::array({item})}}.dump());
    Check(FindEpicRocketLeagueRoot(data) == other, "Installation list fallback was missed");
    Write(list, json{{"InstallationList", "wrong type"}}.dump());
    Check(FindEpicRocketLeagueRoot(data).empty(), "Malformed metadata detected a game");

    fs::remove(legacy);
    fs::remove(list);
    auto changed = egi;
    changed["v4"]["dir"] = pathText(unicode);
    // ASCII JSON escapes must decode back to the actual non-ASCII install path.
    Write(current, changed.dump(-1, ' ', true));
    Check(FindEpicRocketLeagueRoot(data) == unicode, "Escaped Unicode EGI path was missed");
    for (const auto* state : {"Incomplete", "Uninstalled", "Installing"}) {
        changed = egi;
        changed["v4"]["state"] = state;
        Write(current, changed.dump());
        Check(FindEpicRocketLeagueRoot(data).empty(), "Incomplete EGI accepted");
    }
    changed = egi;
    changed["v4"]["artifactId"] = "AnotherGame";
    changed["v4"]["manifestData"]["launchCommand"] = "Sugar Rocket League";
    Write(current, changed.dump());
    Check(FindEpicRocketLeagueRoot(data).empty(), "Unrelated metadata text selected another game");
    for (const auto& location : {json(nullptr), json(23), json::array(), json("relative/rocketleague"),
                                json(std::string("bad\0path", 8))}) {
        changed = egi;
        changed["v4"]["dir"] = location;
        Write(current, changed.dump());
        Check(FindEpicRocketLeagueRoot(data).empty(), "Invalid EGI path accepted");
    }
    Write(current, json{{"v5", egi["v4"]}}.dump());
    Check(FindEpicRocketLeagueRoot(data).empty(), "Unknown schema accepted");
    Write(current, std::string(4 * 1024 * 1024 + 1, ' '));
    Check(FindEpicRocketLeagueRoot(data).empty(), "Oversized metadata accepted");
    fs::remove(current);
    fs::create_directories(current);
    Check(FindEpicRocketLeagueRoot(data).empty(), "Directory treated as EGI file");
    fs::remove(current);
    Write(current, egi.dump());
    fs::remove(game / "Binaries/Win64/RocketLeague.exe");
    Check(FindEpicRocketLeagueRoot(data).empty(), "Stale EGI path accepted");
    Write(game / "Binaries/Win64/RocketLeague.exe", "fixture only");
    fs::remove(game / "TAGame/CookedPCConsole");
    Check(FindEpicRocketLeagueRoot(data).empty(), "Incomplete game files accepted");
    fs::remove(current);

    changed = item;
    changed["InstallLocation"] = pathText(unicode);
    Write(legacy, changed.dump(-1, ' ', true));
    Check(FindEpicRocketLeagueRoot(data) == unicode, "Escaped Unicode legacy path was missed");
    changed["bIsIncompleteInstall"] = true;
    Write(legacy, changed.dump());
    Check(FindEpicRocketLeagueRoot(data).empty(), "Incomplete legacy install accepted");
    fs::remove(legacy);
    Write(legacy.parent_path() / "GAME.ITEM", item.dump());
    Check(FindEpicRocketLeagueRoot(data) == other, "Uppercase manifest extension missed");

    fs::remove(legacy.parent_path() / "GAME.ITEM");
    using rs::backend::FindEpicGameFolder;
    const auto programFiles = fixture / "Program Files";
    const auto userProfile = fixture / "Users/player";
    const auto oldDefault = programFiles / "Epic Games/rocketleague";
    const auto newDefault = userProfile / "Epic Games/rocketleague";
    Check(FindEpicGameFolder(data, programFiles, userProfile).empty(), "Missing default folders detected a game");
    for (const auto& root : {oldDefault, newDefault}) {
        Write(root / "Binaries/Win64/RocketLeague.exe", "fixture only");
        fs::create_directories(root / "TAGame/CookedPCConsole");
    }
    Check(FindEpicGameFolder(data, programFiles, userProfile) == oldDefault, "Old Program Files default was missed");
    fs::remove_all(oldDefault);
    Check(FindEpicGameFolder(data, programFiles, userProfile) == newDefault, "New user folder default was missed");
    Check(FindEpicGameFolder(data, {}, userProfile) == newDefault, "Missing Program Files blocked the user folder");
    Check(FindEpicGameFolder(data, programFiles, {}).empty(), "Missing user folder detected a game");
    Check(FindEpicGameFolder(data, programFiles, "Users/player").empty(), "Relative user folder accepted");
    changed = egi;
    changed["v4"]["dir"] = pathText(other);
    Write(current, changed.dump());
    Check(FindEpicGameFolder(data, programFiles, userProfile) == other, "Install record did not take precedence");
    fs::remove(current);

    using rs::backend::EpicLaunchGameRoot;
    Check(EpicLaunchGameRoot({}, unicode, true) == unicode, "Saved game folder left launch disabled");
    Check(EpicLaunchGameRoot({}, unicode, false).empty(), "Manual folder invented an installed launcher");
    Check(EpicLaunchGameRoot(other, unicode, false) == other, "Registered game no longer detected");
    Check(EpicLaunchGameRoot({}, fixture / "missing", true).empty(), "Invalid manual folder accepted");
    std::cout << "PASS Epic detection: EGI-only, legacy, installation list, Unicode, malformed/oversized/stale metadata, old and new default folders, manual fallback\n";
}
