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

struct ChristmasBrandingStore {
    bool loaded = false;
    ChristmasBrandingMode mode = ChristmasBrandingMode::Off;
    int promptSeenSeason = 0;
    bool enabledOffSeason = false;
    bool hadLobby = false;
};

std::mutex gBrandingMutex;
ChristmasBrandingStore gBranding;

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
        const int rawMode = std::clamp(j.value("mode", 0), 0, 2);
        gBranding.mode = static_cast<ChristmasBrandingMode>(rawMode);
        gBranding.promptSeenSeason = j.value("promptSeenSeason", 0);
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
    if (NewYear::Now().year)
        return {"images/logo-new-year.png", "images/logo-new-year-small.png",
                L"app-new-year.ico", L"rocket-league-intro-logo-new-year.png"};
    if (IsChristmasBrandingActive())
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
    return st.wMonth == 12 || (st.wMonth == 1 && st.wDay <= 5);
}

int HolidayEvent::CurrentChristmasSeasonYear() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    if (st.wMonth == 12) return static_cast<int>(st.wYear);
    if (st.wMonth == 1 && st.wDay <= 5) return static_cast<int>(st.wYear) - 1;
    return 0;
}

ChristmasBrandingMode HolidayEvent::ActiveChristmasBranding() {
    std::lock_guard lock(gBrandingMutex);
    EnsureBrandingLoadedLocked();
    if (gBranding.mode == ChristmasBrandingMode::Off) return ChristmasBrandingMode::Off;
    if (IsChristmasSeason() || gBranding.enabledOffSeason) return gBranding.mode;
    return ChristmasBrandingMode::Off;
}

bool HolidayEvent::IsChristmasBrandingActive() {
    return ActiveChristmasBranding() != ChristmasBrandingMode::Off;
}

bool HolidayEvent::IsChristmasLobbyActive() {
    return ActiveChristmasBranding() == ChristmasBrandingMode::IntroAndLobby;
}

bool HolidayEvent::HasSeenChristmasBrandingPrompt() {
    const int season = CurrentChristmasSeasonYear();
    if (season == 0) return true;
    std::lock_guard lock(gBrandingMutex);
    EnsureBrandingLoadedLocked();
    return gBranding.promptSeenSeason == season;
}

bool HolidayEvent::SaveChristmasBranding(ChristmasBrandingMode mode, bool markPromptSeen) {
    std::lock_guard lock(gBrandingMutex);
    EnsureBrandingLoadedLocked();
    gBranding.mode = mode;
    if (mode == ChristmasBrandingMode::IntroAndLobby) {
        gBranding.hadLobby = true;
    }
    if (mode == ChristmasBrandingMode::Off) {
        gBranding.enabledOffSeason = false;
    } else if (!IsChristmasSeason()) {
        gBranding.enabledOffSeason = true;
    } else {
        gBranding.enabledOffSeason = false;
    }
    if (markPromptSeen) {
        const int season = CurrentChristmasSeasonYear();
        if (season != 0) gBranding.promptSeenSeason = season;
    }
    return WriteBrandingLocked();
}

const char* HolidayEvent::ChristmasBrandingShortLabel(ChristmasBrandingMode mode) {
    switch (mode) {
        case ChristmasBrandingMode::IntroOnly: return "Intro only";
        case ChristmasBrandingMode::IntroAndLobby: return "Intro + Lobby";
        case ChristmasBrandingMode::Off:
        default: return "Off";
    }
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

void ChristmasBrandingPrompt::Initialize() {
    autoChecked_ = false;
    autoPending_ = false;
    manualPending_ = false;
    locked_ = false;
    presented_ = false;
}

bool ChristmasBrandingPrompt::PollAutoShow(bool canPresent) {
    if (!canPresent || !HolidayEvent::IsChristmasSeason() || NewYear::Now().year) return false;
    if (!autoChecked_) {
        autoChecked_ = true;
        if (!HolidayEvent::HasSeenChristmasBrandingPrompt()) {
            // Mark prompt seen immediately so a crash never traps the user in a repeat loop.
            HolidayEvent::SaveChristmasBranding(HolidayEvent::ActiveChristmasBranding(), true);
            autoPending_ = true;
            locked_ = true;
            presented_ = false;
        }
    }
    return autoPending_;
}

void ChristmasBrandingPrompt::OpenManually() {
    manualPending_ = true;
    autoPending_ = false;
    locked_ = false;
    presented_ = false;
}

bool ChristmasBrandingPrompt::ConsumeManualOpen() {
    if (!manualPending_) return false;
    manualPending_ = false;
    return true;
}

void ChristmasBrandingPrompt::Presented() {
    if (presented_) return;
    presented_ = true;
    if (locked_) {
        countdown_.Start(DonationCountdown::Clock::now());
    }
}

void ChristmasBrandingPrompt::Dismiss() {
    if (!CanClose()) return;
    autoPending_ = false;
    manualPending_ = false;
    locked_ = false;
    presented_ = false;
}

}  // namespace rs::app
