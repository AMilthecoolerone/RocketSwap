#include "backend/RankProvider.h"
#include "backend/OverlayRatingPolicy.h"
#include "backend/StatsApiConfig.h"
#include "ui/ConsoleLog.h"
#include <atomic>
#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>
#include <stdexcept>

static std::atomic<int> g_warningCount{0};
namespace rs::ui {
void LogDetailed(LogLevel level, const std::string&, const std::string&, const std::string&) {
    if (level == LogLevel::Warning || level == LogLevel::Error) ++g_warningCount;
}
}
using namespace rs::backend;
void Check(bool value, const char* why) { if (!value) throw std::runtime_error(why); }
RankInfo Await(RankProvider& ranks, const std::string& mode, bool failed = false) {
    for (int i = 0; i < 200; ++i) {
        auto value = ranks.Lookup("Friend", "Epic|fixture|0", mode, false);
        if (failed ? value.unavailable : value.loaded && value.revision > 0) return value;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    throw std::runtime_error("Rating worker did not finish.");
}
int main(int argc, char** argv) {
    const auto folder = std::filesystem::path(argc > 1 ? argv[1] : "build/overlay-rank-fixture");
    std::filesystem::create_directories(folder);
    Check(CanonicalOverlayName("Peak MMR") == "Scoreboard MMR", "Legacy overlay name broke.");
    Check(ScoreboardRatingLabel(2, 1000, -1, false).empty(), "Partial ratings displayed a loading placeholder.");
    Check(ScoreboardRatingLabel(1, -1, 1400, true) == L"PEAK 1400", "Stored peak vanished offline.");
    Check(ScoreboardRatingLabel(2, -1, -1, true).empty(), "Unavailable ratings displayed placeholders.");
    Check(ScoreboardRatingLabel(0, -1, 1400, false).empty(), "Loading current rating was visible.");
    Check(ScoreboardRatingLabel(1, 1000, -1, true).empty(), "Missing peak was visible.");
    Check(ScoreboardRatingLabel(2, -1, 1400, false).empty(), "Partial peak/current pair was visible.");
    Check(ScoreboardRatingLabel(2, 1000, 1400, false) == L"1000  /  P1400", "Complete pair was hidden.");
    Check(ScoreboardRatingLabel(0, 1000, 1400, true, true) == L"LAST 1000", "Cached MMR was presented as fresh.");
    const std::string ini = "[Other]\r\nPort=9\r\n[ tagame.MatchStatsExporter_TA ]\r\n port =0\r\nWebPort=0\r\nPacketSendRate=0\r\n[IniVersion]\r\n0=123\r\n";
    auto updated = EditStatsApiConfig(ini, true);
    Check(updated.find("Port=49123") != std::string::npos && updated.find("PacketSendRate=15") != std::string::npos, "Exporter ports/rate not restored.");
    Check(updated.find("[TAGame.MatchStatsExporter_TA]") != std::string::npos, "Exporter section was not canonicalized.");
    Check(updated.find("Port=9") != std::string::npos && updated.find("0=123") != std::string::npos, "Unrelated config was changed.");
    Check(EditStatsApiConfig(updated, true) == updated, "Exporter config update is not idempotent.");
    Check(EditStatsApiConfig(ini, false).find("PacketSendRate=0") != std::string::npos, "Explicit packet-rate revert was lost.");
    {
        std::string body = "{\"ok\":1}\n@RSHTTP=200";
        Check(SplitHttpStatus(body) == 200 && body == "{\"ok\":1}", "HTTP status trailer not removed from body.");
        body = "\n@RSHTTP=403";
        Check(SplitHttpStatus(body) == 403 && body.empty(), "HTTP error status not read.");
        body = "{\"name\":\"@RSHTTP=1x\"}";
        Check(SplitHttpStatus(body) == -1 && body == "{\"name\":\"@RSHTTP=1x\"}", "Body text treated as the status trailer.");
        body = "{}";
        Check(SplitHttpStatus(body) == -1 && body == "{}", "Missing trailer changed the body.");
    }
    std::ofstream(folder / "rating-peaks.tsv") << "Epic|fixture|0\t2v2\t1400\tC2\t108\n";
    auto failure = [](const auto&, const auto&, std::string&, std::string& diag) { diag = "HTTP 500 fixture"; return false; };
    {
        RankProvider ranks(folder, failure);
        Check(ranks.Lookup("Friend", "Epic|fixture|0", "2v2", false).peak == 1400, "Peak was withheld until network success.");
        Check(Await(ranks, "2v2", true).peak == 1400, "HTTP failure erased saved peak.");
    }
    {
        RankProvider ranks(folder, [](const auto&, const auto&, std::string& body, std::string&) {
            body = R"({"playlists":[{"id":11,"mmr":1200,"tier":15,"division":2}]})"; return true;
        });
        auto value = Await(ranks, "2v2");
        Check(value.mmr == 1200 && value.peak == 1400 && value.label == "Dia3 D3", "Fresh skills lost rank or peak.");
    }
    {
        RankProvider ranks(folder, failure);
        auto cached = ranks.Lookup("Friend", "Epic|fixture|0", "2v2", false);
        Check(cached.loaded && cached.mmr == 1200 && cached.peak == 1400, "Update/restart lost the cached rating.");
        auto offline = Await(ranks, "2v2", true);
        Check(offline.loaded && offline.mmr == 1200 && offline.peak == 1400, "Outage erased cached rank.");
        ranks.Observe("Friend", "Epic|fixture|0", "2v2", 1500);
        ranks.Observe("Friend", "Epic|fixture|0", "casual", 9000);
        Check(ranks.Lookup("Friend", "Epic|fixture|0", "2v2", false).peak == 1500, "Live rating failed to preserve peak, or casual polluted it.");
    }
    {
        RankProvider ranks(folder, [](const auto&, const auto&, std::string& body, std::string&) {
            body = R"({"data":{"segments":[{"type":"playlist","attributes":{"playlistId":11},"stats":{"rating":{"value":1300},"tier":{"value":16},"division":{"value":2},"peakRating":{"value":1600}}}]}})"; return true;
        });
        auto value = Await(ranks, "2v2");
        Check(value.mmr == 1300 && value.peak == 1600 && value.label == "C1 D2", "Fallback provider lost rating or peak.");
    }
    {
        RankProvider ranks(folder, [](const auto&, const auto&, std::string& body, std::string&) {
            body = R"({"playlists":[{"id":10,"mmr":800,"tier":7,"division":0}]})"; return true;
        });
        for (int i = 0; i < 200 && ranks.Lookup("Friend", "Epic|fixture|0", "1v1", false).revision == 0; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        auto retained = ranks.Lookup("Friend", "Epic|fixture|0", "2v2", false);
        Check(retained.loaded && retained.mmr == 1300 && retained.peak == 1600 && retained.cached,
              "Partial provider response discarded another playlist or presented it as fresh.");
    }
    {
        RankProvider ranks(folder, [](const auto&, const auto&, std::string& body, std::string&) {
            body = R"({"data":{"segments":[{"attributes":{"playlistId":11},"stats":{},"type":42}]}})"; return true;
        });
        auto value = Await(ranks, "2v2", true);
        Check(value.loaded && value.mmr == 1300 && value.peak == 1600, "Malformed provider response erased persisted values.");
    }
    {
        g_warningCount = 0;
        RankProvider ranks(folder, [](const auto&, const auto&, std::string&, std::string& diag) {
            diag = "curl exit=22 http=404 len=0";
            return false;
        });
        auto value = Await(ranks, "2v2", true);
        Check(value.unavailable && value.loaded && value.cached && value.mmr == 1300 && value.peak == 1600,
              "HTTP 404 did not keep cached rating marked unavailable/cached.");
        Check(g_warningCount.load() == 0, "HTTP 404 player-not-found logged an RS-H04 warning.");
    }
    {
        g_warningCount = 0;
        RankProvider ranks(folder, [](const auto&, const auto&, std::string&, std::string& diag) {
            diag = "curl exit=22 http=500 len=0";
            return false;
        });
        (void)Await(ranks, "2v2", true);
        Check(g_warningCount.load() > 0, "HTTP 500 server failure failed to log an RS-H04 warning.");
    }
    std::cout << "PASS: overlay aliases, partial/offline displays, exporter migration, restart persistence, fallback ratings, live peaks, HTTP 404 silence, and malformed responses.\n";
}
