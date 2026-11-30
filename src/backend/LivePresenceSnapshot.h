#pragma once
#include <mutex>
#include <string>
#include <utility>

namespace rs::backend {
// Live presence is independent of the user's match-history recording opt-in.
class LivePresenceSnapshot {
public:
    void Publish(std::string value) { std::lock_guard lock(mutex_); value_=std::move(value); }
    std::string Read() const { std::lock_guard lock(mutex_); return value_; }
private:
    mutable std::mutex mutex_;
    std::string value_;
};
inline LivePresenceSnapshot presenceSnapshot;
}
