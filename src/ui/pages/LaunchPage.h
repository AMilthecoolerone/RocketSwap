#pragma once

#include <chrono>
#include <atomic>
#include <memory>
#include <future>
#include <string>
#include <utility>

#include "ui/pages/Page.h"

namespace rs::ui {

class LaunchPage final : public IPage {
public:
    void Draw(const ImRect& content, PageContext& context) override;
private:
    std::future<std::pair<bool, std::string>> launchTask_;
    // After a successful handoff a detached watcher sets 1 once RocketLeague.exe
    // appears, or 2 if it never does within kGameStartWaitSeconds (RS-L05).
    // Detached so closing RocketSwap never waits for it.
    std::shared_ptr<std::atomic<int>> gameStartWatch_;
    std::string watchedLauncher_;
    bool launching_ = false;
    std::shared_ptr<std::atomic_bool> failureReported_;
    std::string diagnosticAttempt_;
    std::string lastLaunchError_;
    std::chrono::steady_clock::time_point launchLockedUntil_{};
};

}  // namespace rs::ui
