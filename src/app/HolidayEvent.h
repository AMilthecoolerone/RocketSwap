#pragma once

#include <filesystem>

#include "app/DonationReminder.h"

namespace rs::app {

enum class ChristmasBrandingMode : int {
    Off = 0,
    IntroOnly = 1,
    IntroAndLobby = 2,
};

// Limited-time Holiday '26 Roles & Reindeer Wheel event (Dec 18, 2026 - Jan 5, 2027),
// plus annual Christmas seasonal branding (Dec 1 - Jan 5, reverting on Jan 6 unless
// explicitly enabled off-season in Settings -> Theme).
class HolidayEvent {
public:
    struct Branding {
        const char* logo = nullptr;
        const char* titleLogo = nullptr;  // Drawn at 18 px in the title bar.
        const wchar_t* icon = nullptr;
        const wchar_t* intro = nullptr;  // Rocket League start-screen logo.
    };
    static Branding AppBranding();
    // True during the Holiday '26 Roles & Reindeer Wheel event (Dec 18, 2026 - Jan 5, 2027).
    static bool IsActive();

    // True every year from December 1 through January 5 (inclusive);
    // automatically reverts to standard branding on January 6.
    static bool IsChristmasSeason();

    // Returns the season year (e.g. 2026 for Dec 1 2026 - Jan 5 2027), or 0 outside the season.
    static int CurrentChristmasSeasonYear();

    // Effective active mode (cached in memory; auto-reverts to Off outside Dec 1 - Jan 5
    // unless the user explicitly enabled it off-season in Settings -> Theme).
    static ChristmasBrandingMode ActiveChristmasBranding();
    static bool IsChristmasBrandingActive();
    static bool IsChristmasLobbyActive();
    static bool HasSeenChristmasBrandingPrompt();
    static bool SaveChristmasBranding(ChristmasBrandingMode mode, bool markPromptSeen = false);
    static const char* ChristmasBrandingShortLabel(ChristmasBrandingMode mode);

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

// One-time 10-second Christmas Branding choice popup during Dec 1 - Jan 5,
// also reopenable anytime (without countdown) from the top festive banner.
class ChristmasBrandingPrompt {
public:
    void Initialize();
    bool PollAutoShow(bool canPresent);
    void OpenManually();
    bool ConsumeManualOpen();
    void Presented();
    void Dismiss();

    bool IsLocked() const { return locked_; }
    int Remaining() const { return locked_ ? countdown_.Remaining(DonationCountdown::Clock::now()) : 0; }
    float Progress() const { return locked_ ? countdown_.Progress(DonationCountdown::Clock::now()) : 1.0f; }
    bool CanClose() const { return !locked_ || countdown_.CanClose(DonationCountdown::Clock::now()); }

private:
    DonationCountdown countdown_;
    bool autoChecked_ = false;
    bool autoPending_ = false;
    bool manualPending_ = false;
    bool locked_ = false;
    bool presented_ = false;
};

}  // namespace rs::app
