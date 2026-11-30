#pragma once

#include <windows.h>
#include <atomic>
#include <string>
#include <thread>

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
    std::thread worker_;
    std::string clientId_ = "1519516927377145986";
    std::string joinUrl_ = "https://discord.gg/Gfdvwjdwz4";
};

}  // namespace rs::app
