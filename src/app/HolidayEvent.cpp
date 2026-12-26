#include "app/HolidayEvent.h"
#include "app/NewYear.h"

#include <windows.h>

#include <algorithm>
#include <fstream>
#include <mutex>
#include <system_error>

#include <nlohmann/json.hpp>

namespace rs::app {
namespace {

std::filesystem::path LocalDataDir() {
    wchar_t local[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) return {};
    return std::filesystem::path(local) / L"RocketSwapRS";
}

std::filesystem::path DefaultHolidayStateFile() {
    const auto root = LocalDataDir();
    return root.empty() ? std::filesystem::path{} : (root / L"holiday-2026-seen.txt");
}

std::filesystem::path ChristmasBrandingPath() {
    const auto root = LocalDataDir();
    return root.empty() ? std::filesystem::path{} : (root / L"christmas-branding.json");
}

struct BrandingStore {
    bool loaded = false;
    BrandingMode mode = BrandingMode::Off;
    int promptSeenSeason = 0;
    BrandingMode newYearMode = BrandingMode::Off;
    int newYearPromptSeenSeason = 0;
    TempleLobby newYearLobby = TempleLobby::RealTime;
    bool enabledOffSeason = false;  // Christmas only.
    bool hadLobby = false;
};

std::mutex gBrandingMutex;
BrandingStore gBranding;

void EnsureBrandingLoadedLocked() {
    if (gBranding.loaded) return;
    gBranding.loaded = true;
    const auto path = ChristmasBrandingPath();
    if (path.empty()) return;
    try {
        std::ifstream in(path, std::ios::binary);
        if (!in) return;
        nlohmann::json j;
        in >> j;
        if (!j.is_object()) return;
        const auto mode = [&](const char* key) {
            return static_cast<BrandingMode>(std::clamp(j.value(key, 0), 0, 2));
        };
        gBranding.mode = mode("mode");
        gBranding.promptSeenSeason = j.value("promptSeenSeason", 0);
        gBranding.newYearMode = mode("newYearMode");
        gBranding.newYearPromptSeenSeason = j.value("newYearPromptSeenSeason", 0);
        gBranding.newYearLobby = static_cast<TempleLobby>(std::clamp(j.value("newYearLobby", 2), 0, 2));
        gBranding.enabledOffSeason = j.value("enabledOffSeason", false);
        gBranding.hadLobby = j.value("hadLobby", false);
    } catch (...) {}
}

bool WriteBrandingLocked() {
    const auto path = ChristmasBrandingPath();
    if (path.empty()) return false;
    try {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        nlohmann::json j{
            {"version", 1},
            {"mode", static_cast<int>(gBranding.mode)},
            {"promptSeenSeason", gBranding.promptSeenSeason},
            {"newYearMode", static_cast<int>(gBranding.newYearMode)},
            {"newYearPromptSeenSeason", gBranding.newYearPromptSeenSeason},
            {"newYearLobby", static_cast<int>(gBranding.newYearLobby)},
            {"enabledOffSeason", gBranding.enabledOffSeason},
            {"hadLobby", gBranding.hadLobby}
        };
        auto tmp = path;
        tmp += L".tmp";
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            out << j.dump(2);
            out.close();
            if (!out) return false;
        }
        return MoveFileExW(tmp.c_str(), path.c_str(),
                           MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    } catch (...) {
        return false;
    }
}

bool HasSeenHolidayEvent(const std::filesystem::path& file) {
    std::ifstream input(file);
    int flag = 0;
    return (input >> flag) && flag == 1;
}

bool MarkHolidayEventSeen(const std::filesystem::path& file) {
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    std::ofstream output(file, std::ios::trunc);
    output << "1\n";
    return static_cast<bool>(output);
}

}  // namespace

NewYear NewYear::Now() {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    return At(now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
}

HolidayEvent::Branding HolidayEvent::AppBranding() {
    if (ActiveBranding(BrandingSeason::NewYear) != BrandingMode::Off)
        return {"images/logo-new-year.png", "images/logo-new-year-small.png",
                L"app-new-year.ico", L"rocket-league-intro-logo-new-year.png"};
    if (ActiveBranding(BrandingSeason::Christmas) != BrandingMode::Off)
        return {"images/logo-christmas.png", "images/logo-christmas.png",
                L"app-christmas.ico", L"rocket-league-intro-logo-christmas.png"};
    return {};
}

bool HolidayEvent::IsActive() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    const int ymd = static_cast<int>(st.wYear) * 10000 +
                    static_cast<int>(st.wMonth) * 100 +
                    static_cast<int>(st.wDay);
    return ymd >= 20261218 && ymd <= 20270105;
}

bool HolidayEvent::IsChristmasSeason() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    return IsChristmasDate(st.wMonth, st.wDay);
}

BrandingSeason HolidayEvent::CurrentBrandingSeason() {
    return NewYear::Now().year ? BrandingSeason::NewYear : BrandingSeason::Christmas;
}

int HolidayEvent::BrandingSeasonYear(BrandingSeason season) {
    if (season == BrandingSeason::NewYear) return NewYear::Now().year;
    SYSTEMTIME st{};
    GetLocalTime(&st);
    return IsChristmasDate(st.wMonth, st.wDay) ? static_cast<int>(st.wYear) : 0;
}

BrandingMode HolidayEvent::ActiveBranding(BrandingSeason season) {
    std::lock_guard lock(gBrandingMutex);
    EnsureBrandingLoadedLocked();
    if (season == BrandingSeason::NewYear)
        return NewYear::Now().year ? gBranding.newYearMode : BrandingMode::Off;
    return IsChristmasSeason() || gBranding.enabledOffSeason ? gBranding.mode : BrandingMode::Off;
}

bool HolidayEvent::HasSeenBrandingPrompt(BrandingSeason season) {
    const int year = BrandingSeasonYear(season);
    if (year == 0) return true;
    std::lock_guard lock(gBrandingMutex);
    EnsureBrandingLoadedLocked();
    return year == (season == BrandingSeason::NewYear ? gBranding.newYearPromptSeenSeason
                                                      : gBranding.promptSeenSeason);
}

bool HolidayEvent::SaveBranding(BrandingSeason season, BrandingMode mode, bool markPromptSeen) {
    const bool newYear = season == BrandingSeason::NewYear;
    std::lock_guard lock(gBrandingMutex);
    EnsureBrandingLoadedLocked();
    (newYear ? gBranding.newYearMode : gBranding.mode) = mode;
    if (mode == BrandingMode::IntroAndLobby) gBranding.hadLobby = true;
    if (!newYear) gBranding.enabledOffSeason = mode != BrandingMode::Off && !IsChristmasSeason();
    if (const int year = BrandingSeasonYear(season); markPromptSeen && year != 0)
        (newYear ? gBranding.newYearPromptSeenSeason : gBranding.promptSeenSeason) = year;
    return WriteBrandingLocked();
}

const char* HolidayEvent::BrandingShortLabel(BrandingMode mode) {
    switch (mode) {
        case BrandingMode::IntroOnly: return "Intro only";
        case BrandingMode::IntroAndLobby: return "Intro + Lobby";
        case BrandingMode::Off:
        default: return "Off";
    }
}

TempleLobby HolidayEvent::NewYearLobby() {
    std::lock_guard lock(gBrandingMutex);
    EnsureBrandingLoadedLocked();
    return gBranding.newYearLobby;
}

bool HolidayEvent::SaveNewYearLobby(TempleLobby lobby) {
    std::lock_guard lock(gBrandingMutex);
    EnsureBrandingLoadedLocked();
    gBranding.newYearLobby = lobby;
    return WriteBrandingLocked();
}

std::optional<BrandingSeason> HolidayEvent::LobbySeason() {
    for (const auto season : {BrandingSeason::NewYear, BrandingSeason::Christmas})
        if (ActiveBranding(season) == BrandingMode::IntroAndLobby) return season;
    return std::nullopt;
}

void HolidayEvent::Initialize(std::filesystem::path stateFile) {
    stateFile_ = stateFile.empty() ? DefaultHolidayStateFile() : std::move(stateFile);
    autoChecked_ = false;
    autoPending_ = false;
    manualPending_ = false;
    locked_ = false;
    presented_ = false;
}

bool HolidayEvent::PollAutoShow(bool canPresent) {
    if (!canPresent || !IsActive() || stateFile_.empty()) return false;
    if (!autoChecked_) {
        autoChecked_ = true;
        if (!HasSeenHolidayEvent(stateFile_)) {
            // Save before presenting so a crash cannot repeat the forced popup.
            if (MarkHolidayEventSeen(stateFile_)) {
                autoPending_ = true;
                locked_ = true;
                presented_ = false;
            }
        }
    }
    return autoPending_;
}

void HolidayEvent::OpenManually() {
    if (!IsActive()) return;
    manualPending_ = true;
    autoPending_ = false;
    locked_ = false;
    presented_ = false;
}

bool HolidayEvent::ConsumeManualOpen() {
    if (!manualPending_) return false;
    manualPending_ = false;
    return true;
}

void HolidayEvent::Presented() {
    if (presented_) return;
    presented_ = true;
    if (locked_) {
        countdown_.Start(DonationCountdown::Clock::now());
    }
}

void HolidayEvent::Dismiss() {
    if (!CanClose()) return;
    autoPending_ = false;
    manualPending_ = false;
    locked_ = false;
    presented_ = false;
}

void BrandingPrompt::Initialize() {
    autoChecked_.reset();
    autoPending_ = false;
    manualPending_ = false;
    locked_ = false;
    presented_ = false;
}

bool BrandingPrompt::PollAutoShow(bool canPresent) {
    const auto season = HolidayEvent::CurrentBrandingSeason();
    if (!canPresent || HolidayEvent::BrandingSeasonYear(season) == 0) return false;
    if (autoChecked_ != season) {
        autoChecked_ = season;
        if (!HolidayEvent::HasSeenBrandingPrompt(season)) {
            // Mark prompt seen immediately so a crash never traps the user in a repeat loop.
            HolidayEvent::SaveBranding(season, HolidayEvent::ActiveBranding(season), true);
            season_ = season;
            autoPending_ = true;
            locked_ = true;
            presented_ = false;
        }
    }
    return autoPending_;
}

void BrandingPrompt::OpenManually(BrandingSeason season) {
    season_ = season;
    manualPending_ = true;
    autoPending_ = false;
    locked_ = false;
    presented_ = false;
}

bool BrandingPrompt::ConsumeManualOpen() {
    if (!manualPending_) return false;
    manualPending_ = false;
    return true;
}

void BrandingPrompt::Presented() {
    if (presented_) return;
    presented_ = true;
    if (locked_) {
        countdown_.Start(DonationCountdown::Clock::now());
    }
}

void BrandingPrompt::Dismiss() {
    if (!CanClose()) return;
    autoPending_ = false;
    manualPending_ = false;
    locked_ = false;
    presented_ = false;
}

}  // namespace rs::app
