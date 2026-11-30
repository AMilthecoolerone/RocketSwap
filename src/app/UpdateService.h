#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace rs::app {

struct UpdateManifest {
    std::string version;
    std::string packageUrl;
    std::string notes;
};

struct UpdateCheckResult {
    bool success = false;
    bool updateAvailable = false;
    UpdateManifest manifest;
    std::string error;
};

struct UpdateInstallResult {
    bool success = false;
    std::string error;
};

class UpdateService final {
public:
    static const char* CurrentVersion();
    static std::string CachedAvailableVersion();
    static UpdateCheckResult Check();
    static UpdateInstallResult DownloadAndInstall(
        const UpdateManifest& manifest,
        const std::function<void(int)>& progress = {});
};

}  // namespace rs::app
