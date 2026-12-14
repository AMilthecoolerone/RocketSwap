#pragma once

#include "backend/GameInstallPath.h"
#include <fstream>
#include <nlohmann/json.hpp>

namespace rs::backend {
namespace epic_install {

inline bool StringEquals(const nlohmann::json& object, const char* key, const char* expected) {
    const auto value = object.find(key);
    return value != object.end() && value->is_string() && *value == expected;
}

inline nlohmann::json ReadRecord(const std::filesystem::path& path) {
    // Installation metadata is local input; never allocate from an unchecked
    // file length or accept a partial file while Epic is rewriting it.
    constexpr std::streamoff limit = 4 * 1024 * 1024;
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) return {};
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return {};
    const auto length = file.tellg();
    if (length <= 0 || length > limit) return {};
    std::string text(static_cast<size_t>(length), '\0');
    file.seekg(0);
    if (!file.read(text.data(), static_cast<std::streamsize>(text.size()))) return {};
    return nlohmann::json::parse(text, nullptr, false);
}

inline std::filesystem::path RecordRoot(const nlohmann::json& record, bool installHelper) {
    if (!record.is_object()) return {};
    const nlohmann::json* data = &record;
    if (installHelper) {
        const auto version = record.find("v4");
        if (version == record.end() || !version->is_object()) return {};
        data = &*version;
        if (!StringEquals(*data, "artifactId", "Sugar") ||
            !StringEquals(*data, "state", "Installed")) return {};
    } else {
        if (!StringEquals(*data, "AppName", "Sugar") &&
            !StringEquals(*data, "ArtifactId", "Sugar") &&
            !StringEquals(*data, "DisplayName", "Rocket League") &&
            !StringEquals(*data, "DisplayName", "Rocket League\xc2\xae")) return {};
        const auto incomplete = data->find("bIsIncompleteInstall");
        if (incomplete != data->end() && (!incomplete->is_boolean() || incomplete->get<bool>())) return {};
    }
    const auto location = data->find(installHelper ? "dir" : "InstallLocation");
    if (location == data->end() || !location->is_string()) return {};
    const auto& text = location->get_ref<const std::string&>();
    if (text.empty() || text.find('\0') != std::string::npos) return {};
    try {
        const auto path = std::filesystem::u8path(text);
        return path.is_absolute() ? NormalizeGameInstallRoot(path) : std::filesystem::path{};
    } catch (const std::filesystem::filesystem_error&) {
        return {};
    }
}

inline std::filesystem::path DirectoryRoot(const std::filesystem::path& directory,
                                          const wchar_t* extension, bool installHelper) {
    std::error_code error;
    std::filesystem::directory_iterator entry(directory, error), end;
    while (!error && entry != end) {
        auto suffix = entry->path().extension().wstring();
        for (auto& ch : suffix) if (ch >= L'A' && ch <= L'Z') ch += L'a' - L'A';
        if (suffix == extension) {
            const auto root = RecordRoot(ReadRecord(entry->path()), installHelper);
            if (!root.empty()) return root;
        }
        entry.increment(error);
    }
    return {};
}

} // namespace epic_install

inline std::filesystem::path FindEpicRocketLeagueRoot(const std::filesystem::path& programData) {
    if (programData.empty()) return {};
    const auto epic = programData / L"Epic";
    // New InstallHelper registrations can exist without any legacy .item files.
    const auto current = epic_install::DirectoryRoot(
        epic / L"EpicOnlineServicesShared/InstallHelper/InstalledItems", L".egi", true);
    if (!current.empty()) return current;
    const auto legacy = epic_install::DirectoryRoot(
        epic / L"EpicGamesLauncher/Data/Manifests", L".item", false);
    if (!legacy.empty()) return legacy;
    const auto installed = epic_install::ReadRecord(epic / L"UnrealEngineLauncher/LauncherInstalled.dat");
    if (!installed.is_object()) return {};
    const auto list = installed.find("InstallationList");
    if (list != installed.end() && list->is_array()) {
        for (const auto& record : *list) {
            const auto root = epic_install::RecordRoot(record, false);
            if (!root.empty()) return root;
        }
    }
    return {};
}

// Auto-detect for the folder dialog: Epic's own install records first, then the
// launcher's default folders. Older launchers install to Program Files\Epic Games;
// newer ones default to %USERPROFILE%\Epic Games.
inline std::filesystem::path FindEpicGameFolder(const std::filesystem::path& programData,
        const std::filesystem::path& programFiles, const std::filesystem::path& userProfile) {
    const auto registered = FindEpicRocketLeagueRoot(programData);
    if (!registered.empty()) return registered;
    for (const auto& base : {programFiles, userProfile}) {
        if (base.empty() || !base.is_absolute()) continue;
        const auto root = NormalizeGameInstallRoot(base / L"Epic Games" / L"rocketleague");
        if (!root.empty()) return root;
    }
    return {};
}

inline std::filesystem::path EpicLaunchGameRoot(const std::filesystem::path& detected,
        const std::filesystem::path& manual, bool launcherRegistered) {
    const auto root = NormalizeGameInstallRoot(detected);
    if (!root.empty()) return root;
    return launcherRegistered ? NormalizeGameInstallRoot(manual) : std::filesystem::path{};
}
} // namespace rs::backend
