#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>

namespace rs::app {

// Local schedule: a reminder is due again 7 to 14 whole days after the last
// one (or after first launch). Pure, so it can be tested without a clock.
struct DonationSchedule {
    static constexpr std::int64_t Day = 86400;
    bool show = false;
    std::int64_t nextDueAt = 0;
    // nextDueAt <= 0 means no schedule was saved yet (first launch).
    static DonationSchedule Decide(std::int64_t now, std::int64_t savedNextDueAt, unsigned random) {
        const std::int64_t next = now + (7 + static_cast<std::int64_t>(random & 7)) * Day;
        if (savedNextDueAt <= 0) return {false, next};
        if (savedNextDueAt > now) return {false, savedNextDueAt};
        return {true, next};
    }
};

// A monotonic timer: changes to the PC clock cannot unlock Close early.
class DonationCountdown {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr int DurationSeconds = 10;
    void Start(Clock::time_point now) { started_ = now; active_ = true; }
    int Remaining(Clock::time_point now) const {
        if (!active_) return DurationSeconds;
        const double elapsed = std::chrono::duration<double>(now - started_).count();
        return std::clamp(static_cast<int>(std::ceil(DurationSeconds - elapsed)), 0, DurationSeconds);
    }
    float Progress(Clock::time_point now) const {
        if (!active_) return 0.0f;
        return std::clamp(std::chrono::duration<float>(now - started_).count() / DurationSeconds, 0.0f, 1.0f);
    }
    bool CanClose(Clock::time_point now) const { return active_ && Remaining(now) == 0; }
private:
    Clock::time_point started_{};
    bool active_ = false;
};

class DonationReminder {
public:
    // stateFile stores the next due time; an empty path uses the app data folder.
    void Initialize(std::filesystem::path stateFile = {});
    // Only claims a due reminder when the shell can actually present it.
    bool Poll(bool canPresent);
    void Presented();
    void Dismiss();
    int Remaining() const { return countdown_.Remaining(DonationCountdown::Clock::now()); }
    float Progress() const { return countdown_.Progress(DonationCountdown::Clock::now()); }
    bool CanClose() const { return countdown_.CanClose(DonationCountdown::Clock::now()); }
private:
    std::filesystem::path stateFile_;
    DonationCountdown::Clock::time_point nextCheck_{};
    DonationCountdown countdown_;
    bool pending_ = false;
    bool presented_ = false;
};

}  // namespace rs::app
