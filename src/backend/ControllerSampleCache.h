#pragma once
#include <chrono>
#include <mutex>
#include <vector>

namespace rs::backend::detail {
struct ControllerSample {
    std::vector<int> buttons;
    bool connected = false;
};
class ControllerSampleCache {
public:
    template<class HardwareRead, class Now>
    ControllerSample Sample(HardwareRead&& read, Now&& now) {
        std::lock_guard lock(mutex_);
        const auto time = now();
        if (!valid_ || time < sampledAt_ || time - sampledAt_ >= std::chrono::milliseconds(8)) {
            sample_ = read();
            sampledAt_ = now();
            valid_ = true;
        }
        return sample_;
    }
private:
    std::mutex mutex_;
    ControllerSample sample_;
    std::chrono::steady_clock::time_point sampledAt_{};
    bool valid_ = false;
};
}
