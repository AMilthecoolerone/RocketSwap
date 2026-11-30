#pragma once

#include <memory>

namespace rs::backend::tracker {

// Supplies compact current/peak MMR prefixes to Rocket League's patched native
// scoreboard renderer. The listener is loopback-only and never exposes match
// data to the network.
class NameplateServer {
public:
    NameplateServer();
    ~NameplateServer();
    NameplateServer(const NameplateServer&) = delete;
    NameplateServer& operator=(const NameplateServer&) = delete;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace rs::backend::tracker
