#include "backend/RankProvider.h"
#include "ui/ConsoleLog.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <windows.h>
#include <winhttp.h>

#include <nlohmann/json.hpp>

namespace rs::backend {
namespace {

using Clock = std::chrono::steady_clock;
using Json = nlohmann::json;

constexpr auto kFreshFor = std::chrono::minutes(5);

std::string ToLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string UrlEncode(const std::string& value) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : value) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 0x0F];
        }
    }
    return out;
}

std::wstring Widen(const std::string& value) {
    if (value.empty()) return {};
    const int count = MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
                                          nullptr, 0);
    std::wstring result(static_cast<std::size_t>(count), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), result.data(), count);
    return result;
}

struct TierStyle {
    const char* prefix;
    unsigned rgb;
};

TierStyle StyleFor(int tier) {
    if (tier <= 3) return {"B", 0xB06A3F};
    if (tier <= 6) return {"S", 0xA7B0BD};
    if (tier <= 9) return {"G", 0xE0A92E};
    if (tier <= 12) return {"P", 0x54C6D6};
    if (tier <= 15) return {"Dia", 0x5B8DEF};
    if (tier <= 18) return {"C", 0xA55FE0};
    if (tier <= 21) return {"GC", 0xE04A63};
    return {"SSL", 0xEDE7FF};
}

int Number(const Json& object, const char* key) {
    const auto it = object.find(key);
    if (it == object.end() || !it->is_number()) return 0;
    return static_cast<int>(it->get<double>());
}

// The local Stats API identifies every player but does not include their
// competitive rank. Resolve current ratings from the player-ID based skill
// service; unlike a name lookup, this also works when display names change.
void ParseSkills(const std::string& body, std::unordered_map<std::string, RankInfo>& modes) {
    const Json root = Json::parse(body, nullptr, /*allow_exceptions=*/false);
    if (root.is_discarded() || !root.is_object()) return;
    // Retain the standard-profile provider used by older releases as a
    // fallback when the player-ID service is temporarily unavailable.
    if (root.contains("data") && root["data"].is_object() &&
        root["data"].contains("segments") && root["data"]["segments"].is_array()) {
        for (const auto& segment : root["data"]["segments"]) {
            if (!segment.is_object() || !segment.contains("stats") || !segment["stats"].is_object()) continue;
            const auto attributes = segment.value("attributes", Json::object());
            const int id = attributes.is_object() ? Number(attributes, "playlistId") : 0;
            std::string mode = id == 10 ? "1v1" : id == 11 ? "2v2" : id == 13 ? "3v3" : "";
            if (mode.empty() && segment.contains("metadata") && segment["metadata"].is_object()) {
                const auto name = segment["metadata"].value("name", std::string{});
                if (name == "Ranked Duel 1v1") mode = "1v1";
                else if (name == "Ranked Doubles 2v2") mode = "2v2";
                else if (name == "Ranked Standard 3v3") mode = "3v3";
            }
            if (mode.empty()) continue;
            auto stat = [&](const char* key) {
                const auto found = segment["stats"].find(key);
                return found != segment["stats"].end() && found->is_object() ? Number(*found, "value") : 0;
            };
            RankInfo& info = modes[mode];
            info.peak = std::max(info.peak, stat("peakRating"));
            if (segment.value("type", std::string{}) != "playlist") continue;
            info.loaded = true;
            info.mmr = stat("rating") > 0 ? stat("rating") : -1;
            const int tier = stat("tier");
            info.label = "Unranked";
            if (tier >= 1 && tier <= 22) {
                info.ranked = true;
                const auto style = StyleFor(tier);
                info.rgb = style.rgb; info.label = style.prefix;
                if (tier < 22) info.label += std::to_string((tier - 1) % 3 + 1);
                const int division = stat("division");
                if (tier < 22 && division >= 1 && division <= 4) info.label += " D" + std::to_string(division);
            }
        }
        return;
    }
    const auto playlists = root.find("playlists");
    if (playlists == root.end() || !playlists->is_array()) return;

    for (const Json& playlist : *playlists) {
        if (!playlist.is_object()) continue;
        const int id = Number(playlist, "id");
        const char* mode = id == 10 ? "1v1" : id == 11 ? "2v2" : id == 13 ? "3v3" : nullptr;
        if (!mode) continue;
        RankInfo& info = modes[mode];
        info.loaded = true;
        info.label = "Unranked";
        const int mmr = Number(playlist, "mmr");
        if (mmr > 0) info.mmr = mmr;
        const int tier = Number(playlist, "tier");
        const int division = Number(playlist, "division");
        if (tier < 1 || tier > 22) continue;
        const TierStyle style = StyleFor(tier);
        info.ranked = true;
        info.rgb = style.rgb;
        info.label = style.prefix;
        if (tier < 22) info.label += std::to_string((tier - 1) % 3 + 1);
        if (tier < 22 && division >= 0 && division <= 3)
            info.label += " D" + std::to_string(division + 1);
    }
}

// Fetches over HTTPS with Windows' bundled curl.exe as a hidden child process.
// The worker is bounded by curl's timeout and keeps network calls off the UI.
bool HttpGetJson(const std::wstring& host, const std::wstring& path, std::string& out,
                 std::string& diag) {
    wchar_t systemDir[MAX_PATH]{};
    if (!GetSystemDirectoryW(systemDir, MAX_PATH)) { diag = "no sysdir"; return false; }
    const std::wstring exe = std::wstring(systemDir) + L"\\curl.exe";
    const std::wstring url = L"https://" + host + path;
    const std::wstring cmd =
        L"\"" + exe + L"\" -sf --compressed -m 12 -w \"\\n@RSHTTP=%{http_code}\" "
        L"-H \"User-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
        L"(KHTML, like Gecko) Chrome/126.0.0.0 Safari/537.36\" "
        L"-H \"Accept: application/json, text/plain, */*\" "
        L"-H \"Accept-Language: en-US,en;q=0.9\" "
        L"\"" + url + L"\"";

    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE readEnd = nullptr, writeEnd = nullptr;
    if (!CreatePipe(&readEnd, &writeEnd, &sa, 0)) { diag = "pipe fail"; return false; }
    SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = writeEnd;
    si.hStdError = writeEnd;
    PROCESS_INFORMATION pi{};
    std::wstring mutableCmd = cmd;
    const BOOL spawned = CreateProcessW(exe.c_str(), mutableCmd.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(writeEnd);
    if (!spawned) { diag = "spawn err=" + std::to_string(GetLastError()); CloseHandle(readEnd); return false; }

    std::string body;
    char buffer[8192];
    DWORD read = 0;
    while (ReadFile(readEnd, buffer, sizeof(buffer), &read, nullptr) && read > 0) {
        body.append(buffer, read);
        if (body.size() > 4 * 1024 * 1024) break;  // sanity cap
    }
    CloseHandle(readEnd);
    WaitForSingleObject(pi.hProcess, 15000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    const int status = SplitHttpStatus(body);
    diag = "curl exit=" + std::to_string(code) +
           (status >= 0 ? " http=" + std::to_string(status) : std::string{}) +
           " len=" + std::to_string(body.size());
    if (code == 0 && !body.empty()) { out = std::move(body); return true; }
    return false;
}

bool IsHttpNotFound(const std::string& diag) {
    const std::size_t pos = diag.find("http=404");
    if (pos == std::string::npos) return false;
    const std::size_t end = pos + 8;
    return end == diag.size() || diag[end] == ' ';
}

}  // namespace

struct RankProvider::Impl {
    struct Entry {
        std::uint64_t invalidation = 0, revision = 0;
        bool done = false;
        bool lastFetchFailed = false;
        bool notFound = false;
        Clock::time_point at{};
        std::unordered_map<std::string, RankInfo> modes;
    };
    struct ObservedPeak {
        int mmr = -1;
        std::string label;
        unsigned rgb = 0x8A93A0;
    };

    std::mutex mutex;
    std::condition_variable cv;
    std::unordered_map<std::string, Entry> cache;      // lowercase PrimaryId
    std::unordered_map<std::string, std::unordered_map<std::string, ObservedPeak>> peaks;
    std::unordered_set<std::string> inflight;
    struct Job { std::string key, id, name; };
    std::deque<Job> queue;
    std::filesystem::path dataFolder;
    RankProvider::Fetcher fetch;
    std::atomic<bool> stop{false};
    std::vector<std::thread> workers;

    std::filesystem::path PeaksPath() const { return dataFolder.empty() ? std::filesystem::path{} : dataFolder / L"rating-peaks.tsv"; }

    void LoadPeaks() {
        std::ifstream in(PeaksPath(), std::ios::binary);
        std::string line;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.starts_with("\xEF\xBB\xBF")) line.erase(0, 3);
            std::istringstream fields(line);
            std::string id, mode, value, label, color;
            if (!std::getline(fields, id, '\t') || !std::getline(fields, mode, '\t') ||
                !std::getline(fields, value, '\t') || !std::getline(fields, label, '\t') ||
                !std::getline(fields, color, '\t')) continue;
            if (id.empty() || (mode != "1v1" && mode != "2v2" && mode != "3v3")) continue;
            try {
                const int mmr = std::stoi(value);
                if (mmr > 0 && mmr < 10000) {
                    auto& peak = peaks[ToLower(id)][mode];
                    if (mmr > peak.mmr) peak = {mmr, label, static_cast<unsigned>(std::stoul(color))};
                }
            } catch (...) {}
        }
    }

    void SavePeaks() {
        const auto path = PeaksPath();
        if (path.empty()) return;
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) return;
        const auto temporary = path.wstring() + L".tmp";
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        for (const auto& [id, modes] : peaks)
            for (const auto& [mode, peak] : modes)
                out << id << '\t' << mode << '\t' << peak.mmr << '\t'
                    << peak.label << '\t' << peak.rgb << '\n';
        out.close();
        if (out) MoveFileExW(temporary.c_str(), path.c_str(),
                             MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }

    void LoadRatings() {
        if (dataFolder.empty()) return;
        try {
            std::ifstream input(dataFolder / L"rank-cache.json", std::ios::binary);
            if (!input) return;
            Json doc; input >> doc;
            if (!doc.is_object() || doc.value("version", 0) != 1 || !doc.contains("players") || !doc["players"].is_object()) return;
            for (const auto& [id, playlists] : doc["players"].items()) {
                if (!playlists.is_object()) continue;
                for (const auto& [mode, saved] : playlists.items()) {
                    if ((mode != "1v1" && mode != "2v2" && mode != "3v3") || !saved.is_object()) continue;
                    try {
                        RankInfo info;
                        info.mmr = saved.value("mmr", -1);
                        if (info.mmr <= 0 || info.mmr >= 10000) continue;
                        info.loaded = true; info.ranked = saved.value("ranked", false);
                        info.label = saved.value("label", std::string{});
                        info.rgb = saved.value("rgb", 0x8A93A0u);
                        Entry& entry = cache[ToLower(id)];
                        entry.done = true;
                        // A restart refreshes immediately while retaining this
                        // last known result during outages and updates.
                        entry.modes[mode] = std::move(info);
                    } catch (...) {}
                }
            }
        } catch (...) {} // A damaged cache never prevents startup.
    }

    void SaveRatings() {
        if (dataFolder.empty()) return;
        std::error_code ec; std::filesystem::create_directories(dataFolder, ec);
        if (ec) return;
        Json doc = {{"version", 1}, {"players", Json::object()}};
        for (const auto& [id, entry] : cache)
            for (const auto& [mode, info] : entry.modes)
                if (info.loaded && info.mmr > 0)
                    doc["players"][id][mode] = {{"mmr", info.mmr}, {"ranked", info.ranked},
                        {"label", info.label}, {"rgb", info.rgb}};
        const auto path = dataFolder / L"rank-cache.json";
        const auto temp = path.wstring() + L".tmp";
        std::ofstream output(temp, std::ios::binary | std::ios::trunc);
        output << doc.dump(); output.close();
        if (output) MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }

    Impl(const std::filesystem::path& folder, RankProvider::Fetcher fetcher) : dataFolder(folder), fetch(std::move(fetcher)) {
        LoadPeaks();
        LoadRatings();
        for (int i = 0; i < 4; ++i) workers.emplace_back([this] { Run(); });
    }
    ~Impl() {
        stop = true;
        cv.notify_all();
        for (auto& worker : workers)
            if (worker.joinable()) worker.join();
    }

    void Run() {
        while (true) {
            Job job;
            std::uint64_t invalidation = 0;
            {
                std::unique_lock<std::mutex> lock(mutex);
                cv.wait(lock, [this] { return stop || !queue.empty(); });
                if (stop) return;
                job = queue.front();
                queue.pop_front();
                invalidation = cache[job.key].invalidation;
            }
            const std::string& key = job.key;
            std::unordered_map<std::string, RankInfo> modes;
            std::string body, diag;
            bool fetched = false;
            try {
                fetched = fetch(job.id, job.name, body, diag);
                if (fetched) ParseSkills(body, modes);
            } catch (...) { modes.clear(); diag = "invalid ratings response"; }
            const bool notFound = !fetched && IsHttpNotFound(diag);
            if (modes.empty() && !notFound) {
                std::string reason;
                if (fetched) {
                    reason = "The ratings service returned a response without supported playlist ratings.";
                } else {
                    // Body length can vary between identical upstream failures and
                    // must not manufacture a new diagnostic issue fingerprint.
                    const std::size_t lengthMarker = diag.find(" len=");
                    if (lengthMarker != std::string::npos) diag.resize(lengthMarker);
                    reason = "The ratings request failed: " +
                        (diag.empty() ? std::string("no transport detail was available") : diag) + ".";
                }
                rs::ui::LogWarningDetailed(
                    "Ratings",
                    "Some player ratings are unavailable. The app will retry later. [RS-H04]",
                    reason);
            }
            {
                std::lock_guard<std::mutex> lock(mutex);
                Entry& entry = cache[key];
                entry.done = true;
                entry.at = entry.invalidation == invalidation ? Clock::now() : Clock::time_point{};
                entry.lastFetchFailed = modes.empty() && !notFound;
                entry.notFound = notFound;
                // Keep the last usable result through temporary network failures.
                if (!modes.empty()) {
                    ++entry.revision;
                    bool changed = false;
                    for (auto& [mode, info] : modes) {
                        info.revision = entry.revision;
                        ObservedPeak& peak = peaks[key][mode];
                        const int candidate = std::max(info.mmr, info.peak);
                        if (candidate > peak.mmr) {
                            peak = {candidate, candidate == info.mmr ? info.label : info.peakLabel,
                                    candidate == info.mmr ? info.rgb : info.peakRgb};
                            changed = true;
                        }
                        if (peak.mmr > 0) {
                            info.peak = peak.mmr;
                            info.peakLabel = peak.label;
                            info.peakMode = mode;
                            info.peakRgb = peak.rgb;
                        }
                    }
                    // Partial responses must not discard other cached modes.
                    for (auto& [mode, info] : modes) entry.modes[mode] = std::move(info);
                    if (changed) SavePeaks();
                    SaveRatings();
                }
                inflight.erase(key);
            }
        }
    }
};

RankProvider::RankProvider() : RankProvider([] {
    wchar_t local[MAX_PATH]{};
    return GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)
        ? std::filesystem::path(local) / L"RocketSwapRS" : std::filesystem::path{};
}(), [](const std::string& id, const std::string& name, std::string& body, std::string& diag) {
    if (!id.empty() && HttpGetJson(L"mmr.kmdw.dev", L"/get-skills?playerId=" + Widen(UrlEncode(id)), body, diag)) {
        const auto response = Json::parse(body, nullptr, false);
        if (response.is_object() && response.contains("playlists") && response["playlists"].is_array()) return true;
    }
    const auto bar = id.find('|');
    const std::string platform = ToLower(id.substr(0, bar));
    const std::string slug = platform == "steam" ? "steam" :
        (platform == "psn" || platform == "ps4" || platform == "ps5") ? "psn" :
        (platform == "xboxone" || platform == "xbox" || platform == "xbl") ? "xbl" : "epic";
    std::string profile = name;
    if (slug == "steam" && bar != std::string::npos) profile = id.substr(bar + 1, id.find('|', bar + 1) - bar - 1);
    if (profile.empty()) return false;
    return HttpGetJson(L"api.tracker.gg", L"/api/v2/rocket-league/standard/profile/" + Widen(slug) +
                       L"/" + Widen(UrlEncode(profile)), body, diag);
}) {}
RankProvider::RankProvider(const std::filesystem::path& folder, Fetcher fetcher)
    : impl_(std::make_unique<Impl>(folder, std::move(fetcher))) {}
RankProvider::~RankProvider() = default;

RankInfo RankProvider::Lookup(const std::string& name, const std::string& primaryId,
                              const std::string& mode, bool peakAcrossAll) {
    if (name.empty() && primaryId.empty()) return {};
    const std::string key = ToLower(primaryId.empty() ? "name|" + name : primaryId);

    std::lock_guard<std::mutex> lock(impl_->mutex);
    const auto it = impl_->cache.find(key);
    const bool haveFresh = it != impl_->cache.end() && it->second.done &&
                           Clock::now() - it->second.at <
                               (it->second.lastFetchFailed ? std::chrono::seconds(60) :
                                std::chrono::duration_cast<std::chrono::seconds>(kFreshFor));
    if (!haveFresh && impl_->inflight.find(key) == impl_->inflight.end()) {
        impl_->inflight.insert(key);
        impl_->queue.push_back({key, primaryId, name});
        impl_->cv.notify_one();
    }
    RankInfo result;
    if (it != impl_->cache.end() && it->second.done) {
        const auto found = it->second.modes.find(mode);
        if (found != it->second.modes.end()) result = found->second;
        result.unavailable = it->second.lastFetchFailed || it->second.notFound || found == it->second.modes.end();
        result.cached = result.loaded && (it->second.lastFetchFailed || it->second.notFound ||
            it->second.at == Clock::time_point{} || result.revision != it->second.revision);
    }
    const auto saved = impl_->peaks.find(key);
    if (saved != impl_->peaks.end()) for (const auto& [peakMode, peak] : saved->second) {
        if ((!peakAcrossAll && peakMode != mode) || peak.mmr <= result.peak) continue;
        result.peak = peak.mmr; result.peakLabel = peak.label;
        result.peakMode = peakMode; result.peakRgb = peak.rgb;
    }
    return result;
}

void RankProvider::Invalidate(const std::string& name, const std::string& primaryId) {
    if (name.empty() && primaryId.empty()) return;
    const std::string key = ToLower(primaryId.empty() ? "name|" + name : primaryId);
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const auto found = impl_->cache.find(key);
    if (found != impl_->cache.end()) {
        found->second.at = Clock::time_point{};
        ++found->second.invalidation;
    }
}

void RankProvider::Observe(const std::string& name, const std::string& primaryId,
                           const std::string& mode, int mmr) {
    if ((name.empty() && primaryId.empty()) || mmr <= 0 || mmr >= 10000 ||
        (mode != "1v1" && mode != "2v2" && mode != "3v3")) return;
    const auto key = ToLower(primaryId.empty() ? "name|" + name : primaryId);
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto& peak = impl_->peaks[key][mode];
    if (mmr <= peak.mmr) return;
    peak.mmr = mmr;
    const auto cached = impl_->cache.find(key);
    if (cached != impl_->cache.end()) {
        const auto rating = cached->second.modes.find(mode);
        if (rating != cached->second.modes.end()) { peak.label = rating->second.label; peak.rgb = rating->second.rgb; }
    }
    impl_->SavePeaks();
}

RankProvider& Ranks() {
    static RankProvider instance;
    return instance;
}

}  // namespace rs::backend
