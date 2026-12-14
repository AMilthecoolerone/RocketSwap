#pragma once

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <nlohmann/json.hpp>

namespace rs::backend {
namespace epic_account {

inline bool ValidId(const std::string& id) {
    return id.size() == 32 &&
           std::all_of(id.begin(), id.end(), [](unsigned char ch) { return std::isxdigit(ch) != 0; });
}

// A signed-in account and when it signed in (Unix milliseconds).
struct Account {
    std::string id;
    long long signedInMs = -1;
};

// Old Epic Games Launcher: Saved\Data\<account id>.dat (or OC_<account id>.dat)
// for each account that signed in; the newest file is the latest sign-in.
inline Account FromOldLauncher(const std::filesystem::path& localAppData) {
    Account best;
    std::error_code error;
    std::filesystem::directory_iterator entries(localAppData / L"EpicGamesLauncher" / L"Saved" / L"Data", error);
    for (; !error && entries != std::filesystem::directory_iterator(); entries.increment(error)) {
        const auto& entry = *entries;
        std::error_code fileError;
        if (!entry.is_regular_file(fileError) || fileError || entry.path().extension() != L".dat") continue;
        std::string stem = entry.path().stem().string();
        if (stem.rfind("OC_", 0) == 0) stem.erase(0, 3);
        const auto time = entry.last_write_time(fileError);
        if (!ValidId(stem) || fileError) continue;
        const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::clock_cast<std::chrono::system_clock>(time).time_since_epoch()).count();
        if (ms > best.signedInMs) best = {stem, ms};
    }
    return best;
}

// New Epic Games Launcher (com.epicgames.eglv2): auth\retained-accounts.json
// lists the signed-in accounts as {"prod":[{"account_id":...,
// "retained_at_ms":...}]}; the highest retained_at_ms is the latest sign-in.
inline Account FromNewLauncher(const std::filesystem::path& localAppData) {
    Account best;
    const auto path = localAppData / L"com.epicgames.eglv2" / L"auth" / L"retained-accounts.json";
    // Local input: never read more than a small account list.
    constexpr std::uintmax_t limit = 1024 * 1024;
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error || size == 0 || size > limit) return best;
    std::ifstream file(path, std::ios::binary);
    if (!file) return best;
    const nlohmann::json root = nlohmann::json::parse(file, nullptr, false);
    if (!root.is_object()) return best;
    const auto accounts = root.find("prod");
    if (accounts == root.end() || !accounts->is_array()) return best;
    for (const auto& account : *accounts) {
        if (!account.is_object()) continue;
        const auto id = account.find("account_id");
        if (id == account.end() || !id->is_string() || !ValidId(id->get<std::string>())) continue;
        const auto at = account.find("retained_at_ms");
        const long long ms = at != account.end() && at->is_number_integer() ? at->get<long long>() : 0;
        if (ms > best.signedInMs) best = {id->get<std::string>(), ms};
    }
    return best;
}

}  // namespace epic_account

// The Epic account ID to auto-fill, lower case, or empty when none is found.
// A PC can have both launchers; the account that signed in last wins.
inline std::string DetectEpicAccountId(const std::filesystem::path& localAppData) {
    const auto fromNew = epic_account::FromNewLauncher(localAppData);
    const auto fromOld = epic_account::FromOldLauncher(localAppData);
    std::string id = fromNew.signedInMs >= fromOld.signedInMs ? fromNew.id : fromOld.id;
    std::transform(id.begin(), id.end(), id.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return id;
}

}  // namespace rs::backend
