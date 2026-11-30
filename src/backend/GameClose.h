#pragma once

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace rs::backend {

// Requests a normal Windows close and waits for process exit. Never kills the game.
std::pair<bool, std::string> RequestRocketLeagueClose();

struct SessionRestoreStep {
    std::string name;
    std::function<std::pair<bool, std::string>()> restore;
};

// Each independent restoration gets a chance to run. A restarted game always
// stops restoration, and failed steps cannot be reported as a clean shutdown.
inline std::pair<bool, std::string> RestoreClosedGameSession(
    const std::function<bool()>& gameRunning, const std::vector<SessionRestoreStep>& steps) {
    std::string errors;
    for (const auto& step : steps) {
        if (gameRunning()) return {false, "Rocket League is running again. Close it before restoring the remaining session changes."};
        std::pair<bool, std::string> result;
        try { result = step.restore(); }
        catch (...) { result = {false, "Restoration stopped unexpectedly; recovery files were retained."}; }
        if (!result.first) {
            if (!errors.empty()) errors += "\n";
            errors += step.name + ": " + (result.second.empty() ? "Restoration failed. Retry Close." : result.second);
        }
    }
    if (gameRunning()) return {false, "Rocket League started again during cleanup. Close it and retry."};
    return {errors.empty(), errors};
}

}  // namespace rs::backend
