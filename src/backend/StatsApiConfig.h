#pragma once
#include "backend/OverlayConfigEdit.h"

namespace rs::backend {
inline std::string EditStatsApiConfig(const std::string& body, bool setPacketRate) {
    const std::string section = "[tagame.matchstatsexporter_ta]";
    auto lines = OverlayConfigLines(body);
    bool inside = false, found = false;
    std::vector<std::string> result;
    auto settings = [&] {
        result.push_back("Port=49123");
        result.push_back("WebPort=49124");
        if (setPacketRate) result.push_back("PacketSendRate=15");
    };
    for (const auto& line : lines) {
        auto normalized = OverlayConfigKey(line);
        if (normalized.starts_with("\xEF\xBB\xBF")) normalized.erase(0, 3);
        if (!normalized.empty() && normalized[0] == '[') {
            inside = normalized == section;
            result.push_back(inside ? (line.starts_with("\xEF\xBB\xBF") ? "\xEF\xBB\xBF[TAGame.MatchStatsExporter_TA]" : "[TAGame.MatchStatsExporter_TA]") : line);
            if (inside && !found) { found = true; settings(); }
            continue;
        }
        const auto equals = normalized.find('=');
        const auto key = normalized.substr(0, equals);
        if (inside && equals != std::string::npos &&
            (key == "port" || key == "webport" || (setPacketRate && key == "packetsendrate"))) continue;
        result.push_back(line);
    }
    if (!found) { result.push_back("[TAGame.MatchStatsExporter_TA]"); settings(); }
    std::string output;
    for (const auto& line : result) output += line + "\r\n";
    return output;
}
} // namespace rs::backend
