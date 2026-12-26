#pragma once
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
namespace rs::backend {
struct RepairCheckOutcome {
    bool ok = false;
    bool fixed = false;
    std::string detail;
};
bool EnsureSessionRecovery(std::string& error);
std::pair<bool, std::string> RestoreRuntimeSession();
std::pair<bool, std::string> PrepareRuntimeSession();
void TickPlaytime(bool running);
void SavePlaytime();
std::string PlaytimeLabel();
std::pair<bool, std::string> RepairLaunchFiles();
std::pair<bool, std::string> RepairTitleRuntimeFiles();
std::pair<bool, std::string> ResumePendingHelperRepair();
RepairCheckOutcome RepairCheckInstallLocation();
RepairCheckOutcome RepairCheckHelperFiles(const std::function<void(float)>& onProgress = {});
RepairCheckOutcome RepairCheckGameKeys(const std::filesystem::path& assetsDir);
RepairCheckOutcome RepairCheckGameFolder();
RepairCheckOutcome RepairCheckSavedState();
RepairCheckOutcome RepairCheckLocalPorts();
std::pair<bool, std::string> RepairTrackingConfig();
std::pair<bool, std::string> RevertTrackingConfig();
}
