#pragma once
// Special title names, and the checks on the signed list of who shows one.
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <utility>

namespace rs::app {

inline std::string LabelForKey(const std::string& key) {
    static constexpr std::pair<const char*, const char*> kTitles[] = {
        {"developer", "RS DEVELOPER"},
        {"admin", "RS DISCORD ADMIN"},
        {"community_manager", "RS COMMUNITY MANAGER"},
        {"core_contributor", "RS CORE CONTRIBUTOR"},
        {"qa", "RS QA TESTER"},
        {"senior_support", "RS SENIOR SUPPORT"},
        {"tier2_support", "RS TIER 2 SUPPORT"},
        {"tier1_support", "RS TIER 1 SUPPORT"},
        {"vip_supporter", "RS VIP SUPPORTER"},
        {"elite_supporter", "RS ELITE SUPPORTER"},
        {"supporter", "RS SUPPORTER"},
        {"holiday26_holiday_hero", "RS HOLIDAY HERO '26"},
        {"holiday26_head_toymaker", "RS HEAD TOYMAKER '26"},
        {"holiday26_santas_helper", "RS SANTA'S HELPER '26"},
        {"holiday26_rudolph", "RS RUDOLPH '26"},
        {"holiday26_blitzen", "RS BLITZEN '26"},
        {"holiday26_comet", "RS COMET '26"},
        {"holiday26_cupid", "RS CUPID '26"},
        {"holiday26_donner", "RS DONNER '26"},
        {"holiday26_vixen", "RS VIXEN '26"},
        {"holiday26_prancer", "RS PRANCER '26"},
        {"holiday26_dancer", "RS DANCER '26"},
        {"holiday26_dasher", "RS DASHER '26"},
    };
    for (const auto& [id, label] : kTitles) {
        if (key == id) return label;
    }
    return {};
}

inline bool ValidHexColor(const std::string& value) {
    return value.size() == 7 && value[0] == '#' &&
           value.find_first_not_of("0123456789abcdefABCDEF", 1) == std::string::npos;
}

inline std::string NormalizePrimaryId(const std::string& text) {
    std::string s = text;
    if (s.size() > 2 && (s.ends_with("/0") || s.ends_with("|0"))) s.resize(s.size() - 2);
    if (s.starts_with("Steam|")) {
        const auto id = s.substr(6);
        return (id.size() == 17 && id.starts_with("7656119") &&
                id.find_first_not_of("0123456789") == std::string::npos) ? s : std::string{};
    }
    if (s.starts_with("Epic|")) s.erase(0, 5);
    if (s.size() != 32) return {};
    for (char& c : s) {
        if (c >= 'A' && c <= 'F') c += 32;
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return {};
    }
    return "Epic|" + s;
}

// The entries the game may show, or nothing when the list is malformed.
inline std::optional<nlohmann::json> ReadSpecialTitleRoster(const nlohmann::json& document, long long nowMs) {
    if (document.value("protocol", 0) != 2 || !document.contains("roster") || !document.at("roster").is_array()) return std::nullopt;
    const auto& entries = document.at("roster");
    if (entries.size() > 256) return std::nullopt;

    auto roster = nlohmann::json::array();
    for (const auto& entry : entries) {
        const auto key = entry.at("titleKey").get<std::string>();
        // Added in a newer version: leave out this player, not everyone.
        if (LabelForKey(key).empty()) continue;
        const auto primary = NormalizePrimaryId(entry.value("primaryId", std::string{}));
        const int ttl = entry.value("expiresInSeconds", 0);
        const auto color = entry.value("color", std::string{});
        const auto glow = entry.value("glowColor", std::string{});
        if (primary.empty() || ttl <= 0 || ttl > 90 ||
            !ValidHexColor(color) || !ValidHexColor(glow)) {
            return std::nullopt;
        }
        roster.push_back(nlohmann::json{
            {"primaryId", primary},
            {"expiresAtMs", nowMs + ttl * 1000LL},
            {"titleKey", key},
            {"color", color},
            {"glowColor", glow},
        });
    }
    return roster;
}

}  // namespace rs::app
