#pragma once
#include <optional>
#include <string>

namespace rs::backend {
struct SkippedFeature { std::string message, detail; };

// The appearance helper succeeds but adds an RS-P05 notice after its first line
// when it left out a feature because of a game file it cannot use.
inline std::optional<SkippedFeature> ReadSkippedFeature(const std::string& result) {
    const auto notice = result.find('\n');
    if (notice == std::string::npos || result.find("[RS-P05]", notice) == std::string::npos) return std::nullopt;
    const std::string text = result.substr(notice + 1), separator = "\nTechnical cause:\n";
    const auto split = text.find(separator);
    if (split == std::string::npos) return SkippedFeature{text, {}};
    return SkippedFeature{text.substr(0, split), text.substr(split + separator.size())};
}
}
