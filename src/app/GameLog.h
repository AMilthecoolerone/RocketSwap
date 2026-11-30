#pragma once
#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace rs::app {
inline std::vector<std::filesystem::path> RocketLeagueLogDirectories() {
    namespace fs = std::filesystem;
    std::vector<fs::path> documents, directories;
    PWSTR known = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &known))) {
        documents.emplace_back(known);
        CoTaskMemFree(known);
    }
    for (const auto variable : {L"USERPROFILE", L"OneDrive", L"OneDriveConsumer", L"OneDriveCommercial"}) {
        wchar_t path[32768]{};
        const DWORD count = GetEnvironmentVariableW(variable, path, 32768);
        if (count && count < 32768) {
            documents.push_back(fs::path(path) / L"Documents");
            if (std::wstring_view(variable) == L"USERPROFILE")
                documents.push_back(fs::path(path) / L"OneDrive/Documents");
        }
    }
    for (const auto& document : documents) {
        auto directory = document / L"My Games/Rocket League/TAGame/Logs";
        if (std::find(directories.begin(), directories.end(), directory) == directories.end())
            directories.push_back(std::move(directory));
    }
    return directories;
}

inline std::filesystem::path LatestRocketLeagueLog(
    const std::vector<std::filesystem::path>& directories = RocketLeagueLogDirectories(),
    std::filesystem::file_time_type notBefore = std::filesystem::file_time_type::min()) {
    namespace fs = std::filesystem;
    fs::path latest;
    auto newest = notBefore;
    for (const auto& directory : directories) {
        std::error_code ec;
        fs::directory_iterator it(directory, ec), end;
        while (!ec && it != end) {
            const auto& file = *it;
            auto extension = file.path().extension().wstring();
            std::transform(extension.begin(), extension.end(), extension.begin(), ::towlower);
            if (extension == L".log" && file.is_regular_file(ec)) {
                const auto written = file.last_write_time(ec);
                if (!ec && written >= newest) { latest = file.path(); newest = written; }
            }
            ec.clear();
            it.increment(ec);
        }
    }
    return latest;
}

// Only a fatal marker proves that a historical session failed. Missing or
// unfinished logs alone are insufficient evidence to report a past crash.
inline bool HasConfirmedGameFailure(std::string_view text) {
    const auto fatal = text.rfind("=== Critical error: ===");
    const auto other = text.rfind("Fatal error!");
    const auto normal = text.rfind("appRequestExit(0)");
    const auto exit = text.rfind("Exit: Exiting.");
    size_t newestFatal = fatal == text.npos ? other : other == text.npos ? fatal : std::max(fatal, other);
    size_t newestNormal = normal == text.npos ? exit : exit == text.npos ? normal : std::max(normal, exit);
    const auto opened = text.rfind("Log file open,");
    return newestFatal != text.npos && (newestNormal == text.npos || newestFatal > newestNormal) &&
        (opened == text.npos || newestFatal > opened);
}
} // namespace rs::app
