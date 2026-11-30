#pragma once

#include <memory>
#include <filesystem>

namespace rs::backend::tracker {
bool ConfigureStatsApi(const std::filesystem::path& installRoot);

// Owns Rocket League's local MatchStatsExporter connection inside the main
// RocketSwap process and maintains the tracker.tsv snapshot consumed by UI.
class Runtime {
public:
    explicit Runtime(bool trackingEnabled = false);
    void SetTrackingEnabled(bool enabled);
    ~Runtime();
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace rs::backend::tracker
