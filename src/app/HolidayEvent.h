#pragma once

#include <filesystem>
#include <optional>

#include "app/DonationReminder.h"

namespace rs::app {

enum class BrandingMode : int {
    Off = 0,
    IntroOnly = 1,
    IntroAndLobby = 2,
};

enum class BrandingSeason : int { Christmas, NewYear };

// Which Forbidden Temple the New Year lobby uses. live_lobby.py reads the saved value, also
// while the game is open; RealTime is Day when Rocket League starts between 7 AM and 5 PM.
enum class TempleLobby : int { Day, Night, RealTime };

// Limited-time Holiday '26 Roles & Reindeer Wheel event (Dec 18, 2026 - Jan 5, 2027),
// plus annual opt-in branding: Christmas (Dec 1 - Dec 25, or off-season when chosen in
// Settings -> Appearance), then New Year (Dec 26 - Jan 2).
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

    // December 1 through December 25. New Year branding takes over on December 26.
    static constexpr bool IsChristmasDate(int month, int day) { return month == 12 && day <= 25; }
    static bool IsChristmasSeason();

    // New Year from December 26 through January 2, Christmas the rest of the year.
    static BrandingSeason CurrentBrandingSeason();

    // Identifies this year's season (0 outside it), so each season asks once a year.
    static int BrandingSeasonYear(BrandingSeason season);

    // Effective active mode (cached in memory). Reverts to Off outside the season, unless
    // the user explicitly enabled Christmas off-season in Settings -> Appearance.
    static BrandingMode ActiveBranding(BrandingSeason season);
    static bool HasSeenBrandingPrompt(BrandingSeason season);
    static bool SaveBranding(BrandingSeason season, BrandingMode mode, bool markPromptSeen = false);
    static const char* BrandingShortLabel(BrandingMode mode);
    static TempleLobby NewYearLobby();
    static bool SaveNewYearLobby(TempleLobby lobby);

    // The season whose lobby currently replaces the player's saved lobby, if any.
    static std::optional<BrandingSeason> LobbySeason();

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

// One-time 10-second branding choice popup for each season,
// also reopenable anytime (without countdown) from the top festive banner.
class BrandingPrompt {
public:
    void Initialize();
    bool PollAutoShow(bool canPresent);
    void OpenManually(BrandingSeason season);
    BrandingSeason season() const { return season_; }
    bool ConsumeManualOpen();
    void Presented();
    void Dismiss();

    bool IsLocked() const { return locked_; }
    int Remaining() const { return locked_ ? countdown_.Remaining(DonationCountdown::Clock::now()) : 0; }
    float Progress() const { return locked_ ? countdown_.Progress(DonationCountdown::Clock::now()) : 1.0f; }
    bool CanClose() const { return !locked_ || countdown_.CanClose(DonationCountdown::Clock::now()); }

private:
    DonationCountdown countdown_;
    BrandingSeason season_ = BrandingSeason::Christmas;
    std::optional<BrandingSeason> autoChecked_;
    bool autoPending_ = false;
    bool manualPending_ = false;
    bool locked_ = false;
    bool presented_ = false;
};

}  // namespace rs::app
