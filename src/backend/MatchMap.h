#pragma once
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace rs::backend {

struct MatchMapSettings {
    bool enabled = false;
    std::string donor = "Stadium_P.upk";
};

struct MatchMapOption {
    std::string label;
    std::string file;
};

MatchMapSettings LoadMatchMap();
bool SaveMatchMap(const MatchMapSettings& settings, std::string& error);
std::vector<MatchMapOption> DiscoverMatchMaps(const std::filesystem::path& gameRoot);
std::string MatchMapLabel(const std::string& donorFile);
bool MatchMapSessionActive();
std::pair<bool, std::string> PrepareMatchMap(const std::filesystem::path& game,
                                             const std::filesystem::path& assets);
std::pair<bool, std::string> RestoreMatchMap(const std::filesystem::path& assets,
                                             const std::filesystem::path& game = {});

}  // namespace rs::backend
