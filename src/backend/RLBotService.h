#pragma once

#include "backend/RLBotWire.h"

#include <atomic>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace rs::backend {

// Official RLBot v5.0.1 server binary (github.com/RLBot/core).
inline constexpr const char* kRLBotServerVersion = "v5.0.1";
inline constexpr const char* kRLBotServerUrl =
    "https://github.com/RLBot/core/releases/download/v5.0.1/RLBotServer.exe";
inline constexpr const char* kPinnedRLBotServerSha256 =
    "ead8a7d0517ae79998dee6490c5955d3634cbc7d9281adaa5a1fb1e01e11a4d8";

struct RLBotProgress {
    float fraction = 0.0f;  // 0..1
    std::string stage;
};

using RLBotProgressCallback = std::function<void(const RLBotProgress&)>;

// Maps available in Rocket League / RLBot v5.
struct RLBotMapOption {
    const char* label;
    const char* upk;
};
const std::vector<RLBotMapOption>& RLBotMaps();

// Locates RLBotServer.exe in %LOCALAPPDATA%\RocketSwapRS\Tools\rlbot or %LOCALAPPDATA%\RLBot5.
std::filesystem::path FindRLBotServerExecutable();

// Default folder where RocketSwap installs the official RLBotPack.
std::filesystem::path DefaultRLBotPackDirectory();

// Verifies |filePath| against |expectedSha256Hex| (64 lowercase hex digits).
bool VerifyRLBotFileSha256(const std::filesystem::path& filePath,
                           std::string_view expectedSha256Hex,
                           std::string& outError);

// Downloads RLBotServer.exe v5.0.1 over HTTPS (no HTTP downgrade) and verifies its
// pinned SHA-256 hash before saving to %LOCALAPPDATA%\RocketSwapRS\Tools\rlbot\.
bool DownloadRLBotServer(std::filesystem::path& outExecutable,
                         std::string& outError,
                         const RLBotProgressCallback& onProgress = {});

// Downloads and extracts the official RLBot v5 BotPack (RLBot/botpack + VirxEC/pytorch-archive).
bool DownloadOfficialBotPack(std::string& outError,
                             const RLBotProgressCallback& onProgress = {},
                             const std::atomic<bool>* cancel = nullptr);

// Persistent user-added custom bot folders and individual bot.toml files.
std::filesystem::path CustomRLBotPathsFile();
std::vector<std::filesystem::path> LoadCustomRLBotPaths(const std::filesystem::path& storeFile = {});
bool AddCustomRLBotPath(const std::filesystem::path& path,
                        int& outBotsFound,
                        std::string& outError,
                        const std::filesystem::path& storeFile = {});
bool RemoveCustomRLBotPath(const std::filesystem::path& path,
                           const std::filesystem::path& storeFile = {});

// Scans user-added custom paths, RocketSwap's BotPack directory, any existing
// %LOCALAPPDATA%\RLBot5\bots, and an optional extra folder for bot.toml entries.
std::vector<RLBotBotEntry> DiscoverInstalledBots(const std::filesystem::path& extraFolder = {});

// Manages a single hidden RLBotServer.exe instance and TCP match session.
class RLBotRunner {
public:
    static RLBotRunner& Instance();

    bool StartMatch(const RLBotMatchConfig& config, std::string& outError);
    bool StopMatch(std::string& outError);
    bool IsServerRunning() const;

    ~RLBotRunner();

private:
    RLBotRunner() = default;
    mutable std::mutex mutex_;
    void* serverProcess_ = nullptr;  // HANDLE
    unsigned short port_ = 23234;
};

}  // namespace rs::backend
