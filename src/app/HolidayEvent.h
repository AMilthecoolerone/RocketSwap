#pragma once

#include <filesystem>

#include "app/DonationReminder.h"

namespace rs::app {

// Limited-time Holiday '26 Roles & Reindeer Wheel event (Dec 18, 2026 - Jan 5, 2027).
// Auto-shows once per user during the event window with a monotonic 10-second
// close lock, and can be reopened anytime via the top Christmas event banner.
class HolidayEvent {
public:
    static bool IsActive();

    // stateFile stores whether the automatic first-launch popup has been shown;
    // an empty path uses %LOCALAPPDATA%\RocketSwapRS\holiday-2026-seen.txt.
    void Initialize(std::filesystem::path stateFile = {});

    // Returns true when the automatic first-launch popup should open now.
    bool PollAutoShow(bool canPresent);

    // Queues a manual open (e.g. clicking the top event banner); closes immediately.
    void OpenManually();
    bool ConsumeManualOpen();

    void Presented();
    void Dismiss();

    bool IsLocked() const { return locked_; }
    int Remaining() const { return locked_ ? countdown_.Remaining(DonationCountdown::Clock::now()) : 0; }
    float Progress() const { return locked_ ? countdown_.Progress(DonationCountdown::Clock::now()) : 1.0f; }
    bool CanClose() const { return !locked_ || countdown_.CanClose(DonationCountdown::Clock::now()); }

private:
    std::filesystem::path stateFile_;
    DonationCountdown countdown_;
    bool autoChecked_ = false;
    bool autoPending_ = false;
    bool manualPending_ = false;
    bool locked_ = false;
    bool presented_ = false;
};

}  // namespace rs::app
