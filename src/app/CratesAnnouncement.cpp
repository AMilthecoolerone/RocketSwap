#include "app/CratesAnnouncement.h"

#include <windows.h>

#include <fstream>
#include <system_error>

namespace rs::app {

void CratesAnnouncement::Initialize(std::filesystem::path stateFile) {
    stateFile_ = std::move(stateFile);
    wchar_t local[MAX_PATH]{};
    if (stateFile_.empty() && GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH))
        stateFile_ = std::filesystem::path(local) / L"RocketSwapRS" / L"crates-seen.txt";
    checked_ = pending_ = presented_ = false;
}

bool CratesAnnouncement::Poll(bool canPresent) {
    if (!canPresent || stateFile_.empty()) return false;
    if (!checked_) {
        checked_ = true;
        std::error_code error;
        if (!std::filesystem::exists(stateFile_, error)) {
            // Save before presenting so a crash cannot repeat the popup.
            std::filesystem::create_directories(stateFile_.parent_path(), error);
            std::ofstream output(stateFile_, std::ios::trunc);
            output << "1\n";
            pending_ = static_cast<bool>(output.flush());
        }
    }
    return pending_;
}

void CratesAnnouncement::Presented() {
    if (presented_) return;
    presented_ = true;
    countdown_.Start(DonationCountdown::Clock::now());
}

void CratesAnnouncement::Dismiss() {
    if (!CanClose()) return;
    pending_ = presented_ = false;
}

}  // namespace rs::app
