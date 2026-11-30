#pragma once
#include "backend/ControllerSampleCache.h"
#include <condition_variable>
#include <filesystem>
#include <thread>
#include <string>

namespace rs::backend::detail {
// Legacy driver calls live only in an owned child process. UI/worker callers
// consume a bounded, expiring snapshot and never wait for that driver's IPC.
class LegacyControllerClient {
public:
    explicit LegacyControllerClient(std::filesystem::path helper, std::wstring arguments = {});
    ~LegacyControllerClient();
    ControllerSample Read();
private:
    void Run();
    bool Stopping();
    std::filesystem::path helper_;
    std::wstring arguments_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::thread worker_;
    ControllerSample sample_;
    std::chrono::steady_clock::time_point observed_{}, requestedAt_{};
    bool stopping_ = false, requested_ = false;
};
}
