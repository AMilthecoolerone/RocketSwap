#pragma once

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "app/SpecialTitleRoster.h"

namespace rs::app {

struct SpecialTitlesStatus {
    bool synced = false;
    bool syncing = false;
    std::string discordId;
    std::string username;
    std::vector<SpecialTitleOption> titles;
    std::string selectedTitle;  // Empty means Off.
    bool active = false;        // True when currently visible in-game.
    std::string message;
    std::string bridgeProblem;
};

// Always-on signed roster viewer for all RocketSwap users, plus optional
// Discord sign-in for players who have a special title.
class SpecialTitles {
public:
    static SpecialTitles& Instance();

    void Start();
    void Stop();

    SpecialTitlesStatus Status();
    bool BeginDiscordSync();
    void CancelDiscordSync();
    void RefreshRoles();
    bool SelectTitle(const std::string& key);
    void Disconnect();

    ~SpecialTitles();

private:
    void Run();
    void RunOAuthLoopback(unsigned short port, std::string nonce, uintptr_t listenSocket);

    std::mutex mutex_;
    std::condition_variable wake_;
    std::thread worker_;
    std::thread oauthThread_;
    std::atomic<bool> oauthCancel_{false};
    SpecialTitlesStatus status_;
    std::string token_;
    bool stopping_ = false;
    bool changed_ = false;
    bool refreshRequested_ = false;
    SpecialTitleChoice choice_;  // choice_.selected is mirrored in status_.selectedTitle.
};

}  // namespace rs::app
