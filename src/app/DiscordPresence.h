#pragma once

#include <windows.h>
#include <atomic>
#include <string>
#include <thread>

#include "app/ProjectLinks.h"

namespace rs::app {

class DiscordPresence {
public:
    ~DiscordPresence();
    void SetEnabled(bool enabled);

private:
    friend struct DiscordPresenceTest;
    void Run();
    bool Connect();
    bool Send(int opcode, const std::string& json);
    bool ReadFrame(int& opcode, std::string& json, DWORD timeoutMs);
    void ClearActivity();
    void Disconnect();

    HANDLE pipe_ = INVALID_HANDLE_VALUE;
    std::atomic_bool enabled_{false};
    bool loggedConnectError_ = false;
    std::thread worker_;
    std::string clientId_ = ROCKETSWAP_DISCORD_CLIENT_ID;
    std::string joinUrl_ = ROCKETSWAP_DISCORD_INVITE_URL;
};

}  // namespace rs::app
