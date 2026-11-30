#pragma once
#include <string>
#include <utility>
namespace rs::backend {
bool EnsureSessionRecovery(std::string& error);
std::pair<bool, std::string> RestoreRuntimeSession();
std::pair<bool, std::string> PrepareRuntimeSession();
void TickPlaytime(bool running);
void SavePlaytime();
std::string PlaytimeLabel();
std::pair<bool, std::string> RepairLaunchFiles();
std::pair<bool, std::string> RepairTitleRuntimeFiles();
std::pair<bool, std::string> ResumePendingHelperRepair();
std::pair<bool, std::string> RepairTrackingConfig();
std::pair<bool, std::string> RevertTrackingConfig();
}
