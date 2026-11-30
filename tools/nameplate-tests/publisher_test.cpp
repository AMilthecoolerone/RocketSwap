#include "backend/NameplateServer.cpp"
#include <cassert>
#include <iostream>
namespace rs::backend {
struct RankProvider::Impl {};
bool testedPeakAcrossAll = false;
std::filesystem::path replaceFeed;
RankProvider::RankProvider() = default;
RankProvider::~RankProvider() = default;
RankInfo RankProvider::Lookup(const std::string&, const std::string&, const std::string& mode, bool peakAcrossAll) {
    assert(mode == "2v2");
    testedPeakAcrossAll = peakAcrossAll;
    if (!replaceFeed.empty()) {
        std::ofstream(replaceFeed) << "L\t1\t2v2\n";
        replaceFeed.clear();
    }
    RankInfo r; r.loaded = true; r.mmr = 1000; r.peak = 1200; return r;
}
RankProvider& Ranks() { static RankProvider r; return r; }
}
int main() {
    const auto root = std::filesystem::current_path() / ("publisher-test-" + std::to_string(GetCurrentProcessId()));
    std::filesystem::create_directories(root / "RocketSwapRS");
    SetEnvironmentVariableW(L"LOCALAPPDATA", root.c_str());
    const auto data = root / "RocketSwapRS";
    const auto output = root / "RocketSwapNameplates.tsv";
    std::ofstream(data / "nameplate-output-path.txt") << output.generic_string();
    std::ofstream(data / "tracker.tsv") << "L\t1\t2v2\nP\tOpponent\t1\t0\t0\t0\t0\t0\t0\t0\t0\t\t1050\nP\tMe\t0\t0\t0\t0\t0\t0\t0\t0\t1\t\t1100\n";
    for (int mode = 0; mode < 3; ++mode) {
        std::ofstream(data / "overlays.tsv") << "Scoreboard MMR\t1\t1\t1\t0\t0\t" << mode << '\n';
        { rs::backend::tracker::NameplateServer server; std::this_thread::sleep_for(std::chrono::milliseconds(1200)); }
        std::ifstream in(output); std::string body((std::istreambuf_iterator<char>(in)), {});
        const char* expected[] = {"Opponent\t[1050] ", "Opponent\t[P1200] ", "Opponent\t[1050 | P1200] "};
        assert(body.find(expected[mode]) != std::string::npos);
        assert(body.find("Me\t") == std::string::npos);
    }
    std::ofstream(data / "overlays.tsv") << "Scoreboard MMR\t1\t1\t1\t0\t0\t1\t1\n";
    { rs::backend::tracker::NameplateServer server; std::this_thread::sleep_for(std::chrono::milliseconds(1200)); }
    assert(rs::backend::testedPeakAcrossAll);
    // A feed replacement during the first lookup must not change later rows
    // within that same publication. Stop before a second refresh can run.
    std::ofstream(data / "tracker.tsv") << "L\t1\t2v2\nP\tFirst\t1\t0\t0\t0\t0\t0\t0\t0\t0\tid-a\t900\nP\tSecond\t1\t0\t0\t0\t0\t0\t0\t0\t0\tid-b\t1100\n";
    rs::backend::replaceFeed=data / "tracker.tsv";
    { rs::backend::tracker::NameplateServer server; std::this_thread::sleep_for(std::chrono::milliseconds(400)); }
    { std::ifstream in(output);const std::string body((std::istreambuf_iterator<char>(in)),{});
      assert(body.find("First\t[P1200]")!=std::string::npos);assert(body.find("Second\t[P1200]")!=std::string::npos); }
    auto publish = [&] { rs::backend::tracker::NameplateServer server; std::this_thread::sleep_for(std::chrono::milliseconds(1200)); };
    auto read = [&] { std::ifstream in(output); return std::string((std::istreambuf_iterator<char>(in)), {}); };
    std::ofstream(data / "overlays.tsv") << "Scoreboard MMR\t1\t1\t1\t0\t0\t0\n";
    std::ofstream(data / "tracker.tsv") << "L\t1\t2v2\nP\tOpponent\t1\t0\t0\t0\t0\t0\t0\t0\t0\tid-a\t1199\n";
    publish(); assert(read().find("Opponent\t[1199]") != std::string::npos);
    const auto valid=read();
    std::ofstream(data / "tracker.tsv") << "";
    publish(); assert(read()==valid);
    std::ofstream(data / "tracker.tsv") << "L\t1\t2v2\nP\tNewPlayer\t1\t0\t0\t0\t0\t0\t0\t0\t0\tid-b\t850\n";
    publish(); assert(read().find("Opponent")==std::string::npos);assert(read().find("NewPlayer\t[850]")!=std::string::npos);
    std::ofstream(data / "tracker.tsv") << "L\t1\t2v2\nP\tSame\t1\t0\t0\t0\t0\t0\t0\t0\t0\tid-a\t850\nP\tSame\t1\t0\t0\t0\t0\t0\t0\t0\t0\tid-b\t1250\n";
    publish();assert(read().find("Same")==std::string::npos);
    std::ofstream(data / "tracker.tsv") << "L\t0\t2v2\n";
    publish();assert(read().find('\t')==std::string::npos);
    std::cout << "PASS: rating updates, unavailable snapshot retention, player replacement, ambiguous names, match exit\n";
    std::cout << "PASS: missing-ID opponent, live MMR, peak, both modes, local player exclusion\n";
}
