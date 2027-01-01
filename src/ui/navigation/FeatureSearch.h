#pragma once

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

#include "ui/navigation/Navigation.h"
#include "ui/navigation/Plugins.h"

namespace rs::ui {

struct Feature {
    app::PageId page;
    const char* label;
    const char* keywords;
    int section = -1;
};

inline std::string SearchKey(std::string_view text) {
    std::string key;
    for (unsigned char ch : text)
        if (ch >= 128 || std::isalnum(ch)) key += static_cast<char>(std::tolower(ch));
    return key;
}

inline std::vector<Feature> FindFeatures(const std::string& query) {
    using enum app::PageId;
    using Category = backend::ItemCategory;
    constexpr auto items = [](Category category, const char* label, const char* keywords) {
        return Feature{ItemSwapping, label, keywords, static_cast<int>(category) + 1};
    };
    static constexpr Feature sections[] = {
        {ItemSwapping, "Spawn items", "inventory painted spawning spawn all items spawn all paints", 0},
        {ItemSwapping, "Item swapping", "visual swaps swapper", 0},
        items(Category::Body, "Car bodies", "cars vehicles body"),
        items(Category::Wheels, "Wheels", "rims tires"),
        items(Category::Boost, "Boosts", "rocket boost alpha boost"),
        items(Category::Decal, "Item decals", "skins wraps"),
        items(Category::Topper, "Toppers", "hats"),
        items(Category::Antenna, "Antennas", "flags"),
        items(Category::Trail, "Trails", "supersonic"),
        items(Category::Explosion, "Goal explosions", "explosions"),
        items(Category::Banner, "Player banners", "banners"),
        items(Category::PlayerAnthem, "Player anthems", "music"),
        items(Category::EngineAudio, "Engine audio", "engine sounds"),
        items(Category::AvatarBorder, "Avatar borders", "profile frames"),
        items(Category::Other, "Other items", "misc items"),
        items(Category::PaintFinish, "Paint finishes", "paint finish"),
        items(Category::Crate, "Item crates", "boxes drops"),
        items(Category::Blueprint, "Blueprints", "blueprints"),
        items(Category::BoostAudio, "Boost audio", "boost sounds"),
        items(Category::Currency, "Cosmetic credits", "cosmetic credits spawn credits delete credits currency local credits"),
        {EquipItems, "Loadouts", "equip garage", 0},
        {EquipItems, "Spawned items", "remove inventory", 1},
        {EquipItems, "Spawned titles", "remove", 2},
        {EquipItems, "Title swaps", "remove", 3},
        {Presets, "Spawned item presets", "save import export", 0},
        {Presets, "Item swap presets", "save import export", 1},
        {Presets, "Preset codes", "car design share", 2},
        {Titles, "Title catalogue", "color glow", 0},
        {Titles, "Custom titles", "color glow", 1},
        {Titles, "Special titles", "developer", 2},
        {Titles, "Crates titles", "free won keys website", app::TitlesState::kCratesTab},
        {RankSpoofing, "Ranks", "mmr rating spoof", 0},
        {RankSpoofing, "Season rewards", "wins", 1},
        {CustomTextures, "Decals", "import wraps", 0},
        {CustomTextures, "Ball textures", "balls", 1},
        {CustomTextures, "Boost HUD", "meter gauge", 2},
        {Tracker, "Session overview", "statistics stats rank", 0},
        {Tracker, "Match history", "wins losses", 1},
        {Overlays, "Match HUD", "mmr rank scoreboard nameplate peak", 0},
        {Overlays, "Input overlay", "controller keyboard gamepad", 1},
        {Overlays, "Interface", "scale display scoreboard key button", 2},
        {Overlays, "Workshop menu", "in game maps hotkey", 3},
        {Settings, "Rocket League folder", "general game setup path location", 0},
        {Settings, "Launch with JoyToKey", "controller", 0},
        {Settings, "Repair RocketSwap", "maintenance full repair", 0},
        {Settings, "Fix items and titles", "maintenance", 0},
        {Settings, "RocketSwap playtime", "hours", 0},
        {Settings, "Automatic certificate removal", "privacy", 0},
        {Settings, "Discord Rich Presence", "privacy activity", 0},
        {Settings, "Error reports", "diagnostics", 0},
        {Settings, "Display language", "translation", 1},
        {Settings, "Feature checks", "health", 2},
        {Settings, "Appearance", "theme background animated christmas new year branding", 3},
    };
    const auto key = SearchKey(query);
    std::vector<std::pair<int, Feature>> matches;
    auto add = [&](Feature item, const char* aliases = "") {
        const auto label = SearchKey(item.label);
        const auto pos = label.find(key);
        if (pos != std::string::npos)
            matches.emplace_back(label == key ? 0 : pos == 0 ? 1 : 2, item);
        else if (SearchKey(aliases).find(key) != std::string::npos ||
                 SearchKey(item.keywords).find(key) != std::string::npos ||
                 SearchKey(std::string(app::PageTitle(item.page)) + item.label).find(key) != std::string::npos)
            matches.emplace_back(3, item);
    };
    for (const auto& entry : NavEntries())
        add({entry.page, app::PageTitle(entry.page), app::PageDescription(entry.page)}, entry.label);
    for (int i : plugins::order) {
        const auto& tool = plugins::tools[i];
        add({Miscellaneous, tool.label, tool.description, i}, tool.aliases);
    }
    for (const auto& item : sections) add(item);
    std::stable_sort(matches.begin(), matches.end(),
        [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<Feature> results;
    for (const auto& match : matches) results.push_back(match.second);
    return results;
}

}  // namespace rs::ui
