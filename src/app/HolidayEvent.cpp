#include "app/HolidayEvent.h"

#include <windows.h>

#include <fstream>
#include <system_error>

namespace rs::app {
namespace {

std::filesystem::path DefaultHolidayStateFile() {
    wchar_t local[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) return {};
    return std::filesystem::path(local) / L"RocketSwapRS" / L"holiday-2026-seen.txt";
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

bool HolidayEvent::IsActive() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    const int ymd = static_cast<int>(st.wYear) * 10000 +
                    static_cast<int>(st.wMonth) * 100 +
                    static_cast<int>(st.wDay);
    return ymd >= 20261218 && ymd <= 20270105;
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

}  // namespace rs::app
