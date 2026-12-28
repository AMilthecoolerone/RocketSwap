#pragma once
// Special title names, the checks on the signed list of who shows one, and how
// a server reply changes the player's own choice.
#include <algorithm>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace rs::app {

struct SpecialTitleOption {
    std::string key;
    std::string title;
    std::string color;
    std::string glowColor;
    bool earned = false;  // Earned by the player, not given by a Discord role.
};

// Only for lists and servers that don't send a title's text (protocol 2).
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

inline bool ValidTitleKey(const std::string& key) {
    return !key.empty() && key.size() <= 64 &&
           key.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == std::string::npos;
}

// 1 to 32 printable ASCII characters, so nothing can break the line format the
// game reads.
inline bool ValidTitleText(const std::string& text) {
    return !text.empty() && text.size() <= 32 && text.find_first_not_of(' ') != std::string::npos &&
           std::all_of(text.begin(), text.end(), [](char c) { return c >= 0x20 && c <= 0x7E; });
}

inline constexpr size_t kMaxRosterPlayers = 256;  // Protocol 2.
// Protocol 4. At least the server's own limit, or players are left out here.
inline constexpr size_t kMaxTitleTextPlayers = 5000;
// Protocol 4. How long an entry may last: the server lists a title for 10 minutes.
inline constexpr int kMaxTitleSeconds = 600;

// The published file is written every minute. Older than this, it isn't being
// updated anymore.
inline constexpr long long kMaxTitleFileAgeMs = 5 * 60 * 1000;

// How long ago the published file was signed, by the servers' own clocks: the
// PC's may be wrong. Nothing when that is unknown or the file is too old.
inline std::optional<long long> TitleFileAgeMs(long long replyDateMs, long long signedAtMs) {
    if (replyDateMs <= 0 || signedAtMs <= 0) return std::nullopt;
    const long long age = replyDateMs - signedAtMs;
    // Slightly below zero is normal: a reply's date has no milliseconds.
    if (age < -60 * 1000 || age > kMaxTitleFileAgeMs) return std::nullopt;
    return std::max(0LL, age);
}

// Protocol 4 sends each title's text, so a new title needs no app update. A bad
// entry leaves out that player, and players past the limit are not shown.
inline nlohmann::json ReadTitleTextRoster(const nlohmann::json& entries, long long nowMs, long long ageMs) {
    auto roster = nlohmann::json::array();
    for (const auto& entry : entries) {
        if (roster.size() >= kMaxTitleTextPlayers) break;
        try {
            const auto key = entry.at("titleKey").get<std::string>();
            const auto title = entry.at("title").get<std::string>();
            const auto primary = NormalizePrimaryId(entry.at("primaryId").get<std::string>());
            const int ttl = entry.at("expiresInSeconds").get<int>();
            const auto color = entry.at("color").get<std::string>();
            const auto glow = entry.at("glowColor").get<std::string>();
            if (primary.empty() || ttl <= 0 || ttl > kMaxTitleSeconds || !ValidTitleKey(key) || !ValidTitleText(title) ||
                !ValidHexColor(color) || !ValidHexColor(glow) || ttl * 1000LL <= ageMs) {
                continue;
            }
            roster.push_back(nlohmann::json{
                {"primaryId", primary}, {"expiresAtMs", nowMs - ageMs + ttl * 1000LL}, {"titleKey", key},
                {"title", title}, {"color", color}, {"glowColor", glow},
            });
        } catch (const nlohmann::json::exception&) {}
    }
    return roster;
}

// The entries the game may show, or nothing when the list is malformed. ageMs is
// how old the list already was when it arrived: each title's time counts from then.
inline std::optional<nlohmann::json> ReadSpecialTitleRoster(const nlohmann::json& document, long long nowMs,
                                                            long long ageMs = 0) {
    const int protocol = document.value("protocol", 0);
    if ((protocol != 2 && protocol != 4) || !document.contains("roster") || !document.at("roster").is_array()) return std::nullopt;
    const auto& entries = document.at("roster");
    if (protocol == 4) return ReadTitleTextRoster(entries, nowMs, ageMs);
    if (entries.size() > kMaxRosterPlayers) return std::nullopt;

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
        if (ttl * 1000LL <= ageMs) continue;
        roster.push_back(nlohmann::json{
            {"primaryId", primary},
            {"expiresAtMs", nowMs - ageMs + ttl * 1000LL},
            {"titleKey", key},
            {"color", color},
            {"glowColor", glow},
        });
    }
    return roster;
}

// The title a saved list shows for one player. Empty when it shows none.
inline std::string ListedTitleKey(const nlohmann::json& roster, const std::string& primaryId) {
    const auto id = NormalizePrimaryId(primaryId);
    for (const auto& entry : roster) {
        if (!id.empty() && entry.value("primaryId", std::string{}) == id) return entry.value("titleKey", std::string{});
    }
    return {};
}

// The titles the player owns, as sent by the server. A bad one is left out.
inline std::vector<SpecialTitleOption> ReadSpecialTitleOptions(const nlohmann::json& reply) {
    std::vector<SpecialTitleOption> options;
    if (!reply.contains("availableTitles") || !reply.at("availableTitles").is_array()) return options;
    for (const auto& item : reply.at("availableTitles")) {
        try {
            SpecialTitleOption option{item.value("key", std::string{}), item.value("title", std::string{}),
                                      item.value("color", std::string{}), item.value("glowColor", std::string{}),
                                      item.value("source", std::string{}) == "earned"};
            if (!ValidTitleText(option.title)) option.title = LabelForKey(option.key);
            if (ValidTitleKey(option.key) && !option.title.empty() &&
                ValidHexColor(option.color) && ValidHexColor(option.glowColor)) {
                options.push_back(std::move(option));
            }
        } catch (const nlohmann::json::exception&) {}
    }
    return options;
}

struct SpecialTitleChoice {
    std::string selected;               // Empty means Off.
    bool saved = false;                 // False until the player or the first sync chose.
    std::string worn;                   // The website's choice when the app last saw it.
    std::optional<std::string> picked;  // Chosen in the app, not confirmed by the server yet.
};

// Applies a server reply: refreshes the owned titles, follows a newer choice
// made on the website, and drops a selected title the player no longer owns.
// sentPick is the choice this request carried, if any.
inline void ApplyTitleReply(SpecialTitleChoice& choice, std::vector<SpecialTitleOption>& titles,
                            const nlohmann::json& reply, const std::optional<std::string>& sentPick) {
    const bool rolesUnavailable = reply.value("rolesUnavailable", false);
    const bool earnedUnavailable = reply.value("earnedUnavailable", false);
    const auto owns = [&](const std::string& key) {
        return std::any_of(titles.begin(), titles.end(), [&](const auto& title) { return title.key == key; });
    };

    // Titles that couldn't be checked right now are not lost titles.
    const auto previous = std::move(titles);
    titles = ReadSpecialTitleOptions(reply);
    for (const auto& title : previous) {
        if ((title.earned ? earnedUnavailable : rolesUnavailable) && !owns(title.key)) titles.push_back(title);
    }
    std::stable_partition(titles.begin(), titles.end(), [](const auto& title) { return !title.earned; });

    if (sentPick && choice.picked == sentPick && !earnedUnavailable) choice.picked.reset();
    // A choice still on its way to the server is newer than this reply.
    if (!choice.picked && reply.contains("wornKey")) {
        const auto worn = reply.at("wornKey").is_string() ? reply.at("wornKey").get<std::string>() : std::string{};
        if (worn != choice.worn && owns(worn)) {
            choice.selected = worn;
            choice.saved = true;
        }
        choice.worn = worn;
    }

    // First sync: show the highest role title. An earned title is only shown
    // once the player picks it, because that makes their game ID public.
    if (!choice.saved && !titles.empty() && !titles.front().earned) {
        choice.selected = titles.front().key;
        choice.saved = true;
    }
    if (!choice.selected.empty() && !owns(choice.selected) && !rolesUnavailable && !earnedUnavailable) choice.selected.clear();
}

}  // namespace rs::app
