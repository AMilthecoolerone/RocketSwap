#include "app/GameLog.h"
#include <fstream>
#include <iostream>
#include <stdexcept>

int main(int argc, char** argv) {
    namespace fs = std::filesystem;
    using namespace rs::app;
    const auto check = [](bool ok) { if (!ok) throw std::runtime_error("Game log contract failed"); };
    check(argc == 2);
    const fs::path root = fs::absolute(argv[1]);
    check(!fs::exists(root));
    fs::create_directories(root / "redirected");
    fs::create_directories(root / "profile");
    std::ofstream(root / "redirected/Launch.LOG") << "Exit: Exiting.";
    std::ofstream(root / "profile/Launch.log") << "Fatal error!";
    const auto now = fs::file_time_type::clock::now();
    fs::last_write_time(root / "profile/Launch.log", now - std::chrono::hours(24));
    const std::vector<fs::path> folders{root / "missing", root / "profile", root / "redirected"};
    check(LatestRocketLeagueLog(folders) == root / "redirected/Launch.LOG");
    check(LatestRocketLeagueLog(folders, now + std::chrono::hours(1)).empty());
    check(!HasConfirmedGameFailure(""));
    check(!HasConfirmedGameFailure("Log: still playing"));
    check(HasConfirmedGameFailure("Log: Log file open, today\nFatal error!"));
    check(!HasConfirmedGameFailure("Fatal error!\nExit: Exiting."));
    check(!HasConfirmedGameFailure("Fatal error!\nLog: Log file open, new session\nplaying"));
    check(HasConfirmedGameFailure("Exit: Exiting.\n=== Critical error: ==="));
    std::cout << "PASS: redirected/newest/uppercase logs, missing folders, stale-session exclusion and confirmed historical failure markers.\n";
}
