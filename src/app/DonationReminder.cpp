#include "app/DonationReminder.h"

#include <windows.h>

#include <chrono>
#include <fstream>
#include <random>
#include <system_error>

namespace rs::app {
namespace {

std::filesystem::path DefaultStateFile() {
    wchar_t local[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) return {};
    return std::filesystem::path(local) / L"RocketSwapRS" / L"donation-reminder.txt";
}

std::int64_t ReadNextDue(const std::filesystem::path& file) {
    std::ifstream input(file);
    std::int64_t value = 0;
    return input >> value ? value : 0;
}

bool WriteNextDue(const std::filesystem::path& file, std::int64_t value) {
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    std::ofstream output(file, std::ios::trunc);
    output << value << '\n';
    return static_cast<bool>(output);
}

std::int64_t UnixNow() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

}  // namespace

void DonationReminder::Initialize(std::filesystem::path stateFile) {
    stateFile_ = stateFile.empty() ? DefaultStateFile() : std::move(stateFile);
    pending_ = false;
    presented_ = false;
    nextCheck_ = {};
}

bool DonationReminder::Poll(bool canPresent) {
    using Clock = DonationCountdown::Clock;
    if (stateFile_.empty()) return false;
    const auto now = Clock::now();
    if (!pending_ && canPresent && now >= nextCheck_) {
        nextCheck_ = now + std::chrono::hours(1);
        std::random_device random;
        const auto decision = DonationSchedule::Decide(UnixNow(), ReadNextDue(stateFile_), random());
        // Save the next deadline before showing, so a crash cannot repeat the popup.
        if (WriteNextDue(stateFile_, decision.nextDueAt)) pending_ = decision.show;
    }
    return pending_ && canPresent;
}

void DonationReminder::Presented() {
    if (presented_) return;
    presented_ = true;
    countdown_.Start(DonationCountdown::Clock::now());
}

void DonationReminder::Dismiss() {
    if (!CanClose()) return;
    pending_ = false;
    presented_ = false;
}

}  // namespace rs::app
