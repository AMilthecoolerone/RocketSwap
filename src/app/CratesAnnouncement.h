#pragma once
#include <filesystem>

#include "app/DonationReminder.h"

namespace rs::app {

// The one-time 10-second popup that tells every player about crates.
class CratesAnnouncement {
public:
    // stateFile records that the popup was shown; an empty path uses the app data folder.
    void Initialize(std::filesystem::path stateFile = {});
    // Only claims the popup when the shell can actually present it.
    bool Poll(bool canPresent);
    void Presented();
    void Dismiss();
    int Remaining() const { return countdown_.Remaining(DonationCountdown::Clock::now()); }
    float Progress() const { return countdown_.Progress(DonationCountdown::Clock::now()); }
    bool CanClose() const { return countdown_.CanClose(DonationCountdown::Clock::now()); }

private:
    std::filesystem::path stateFile_;
    DonationCountdown countdown_;
    bool checked_ = false;
    bool pending_ = false;
    bool presented_ = false;
};

}  // namespace rs::app
