#pragma once

// Fetches current Rocket League ranks/MMR from the player-ID skill service
// on a background thread, caches per player, and serves per-playlist snapshots
// to the UI. The highest rating observed by RocketSwap is stored locally;
// the source does not provide historical all-time peaks.
//
// Ratings and peaks live in stable user-data storage outside the application
// release. Outages retain last known snapshots; unavailable new values stay
// unknown. The standard-profile provider is a fallback for the skill service.

#include <memory>
#include <cstdint>
#include <string>
#include <filesystem>
#include <functional>

namespace rs::backend {

struct RankInfo {
    std::uint64_t revision = 0; // successful profile snapshot generation
    bool loaded = false;   // a profile fetch for this player has completed
    bool ranked = false;   // the player has a real rank in the requested mode
    bool unavailable = false; // fetch failed; retain any last known snapshot
    bool cached = false;      // requested playlist has no fresh result yet
    std::string label;     // e.g. "GC1 D4" (empty until loaded)
    int mmr = -1;          // current skill rating, -1 if unknown
    int peak = -1;         // highest rating observed by RocketSwap
    std::string peakLabel; // rank at that observed peak, e.g. "GC2 D1"
    std::string peakMode;  // playlist that produced the best peak
    std::string peakSeason;
    unsigned peakRgb = 0x8A93A0;
    unsigned rgb = 0x8A93A0; // tier colour as 0xRRGGBB (grey default)
};

// Process-wide rank cache. mode is "1v1", "2v2" or "3v3".
class RankProvider {
public:
    RankProvider();
    using Fetcher = std::function<bool(const std::string&, const std::string&, std::string&, std::string&)>;
    RankProvider(const std::filesystem::path& dataFolder, Fetcher fetcher);
    ~RankProvider();
    RankProvider(const RankProvider&) = delete;
    RankProvider& operator=(const RankProvider&) = delete;

    // Resolves platform/id from a Rocket League display name + PrimaryId,
    // schedules a background fetch when the cache is empty or stale, and returns
    // the best snapshot currently available for the requested mode.
    RankInfo Lookup(const std::string& name, const std::string& primaryId,
                    const std::string& mode, bool peakAcrossAll = true);
    // Forces the next Lookup to refresh after a ranked match changes rating.
    void Invalidate(const std::string& name, const std::string& primaryId);
    // Preserve confirmed ratings carried by ranked-match telemetry even when
    // remote enrichment is unavailable. Never infer a competitive peak from casual play.
    void Observe(const std::string& name, const std::string& primaryId,
                 const std::string& mode, int mmr);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Report 32: curl -f exits 22 for every HTTP error. The request appends the
// status after this marker (curl -w) so a report can tell a block (403) from a
// rate limit (429). Removes the marker from body; returns -1 when absent.
inline int SplitHttpStatus(std::string& body) {
    const auto at = body.rfind("@RSHTTP=");
    if (at == std::string::npos) return -1;
    int status = 0; std::size_t i = at + 8, digits = 0;
    while (i < body.size() && body[i] >= '0' && body[i] <= '9' && digits < 3) { status = status * 10 + (body[i] - '0'); ++i; ++digits; }
    while (i < body.size() && (body[i] == '\r' || body[i] == '\n' || body[i] == ' ')) ++i;
    if (digits == 0 || i != body.size()) return -1;   // not our trailer
    body.resize(at);
    if (!body.empty() && body.back() == '\n') body.pop_back();
    if (!body.empty() && body.back() == '\r') body.pop_back();
    return status;
}

// Shared instance for the whole process.
RankProvider& Ranks();

}  // namespace rs::backend
