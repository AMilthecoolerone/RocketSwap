#pragma once
#include <algorithm>
#include <cctype>
#include <sstream>
#include <string>
#include <vector>

namespace rs::backend {
inline std::string OverlayConfigKey(std::string value) {
    value.erase(std::remove_if(value.begin(), value.end(), [](unsigned char c){return std::isspace(c);}), value.end());
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c){return char(std::tolower(c));});
    return value;
}
inline std::vector<std::string> OverlayConfigLines(const std::string& text) {
    std::vector<std::string> lines; std::istringstream in(text); std::string line;
    while (std::getline(in,line)) { if (!line.empty() && line.back()=='\r') line.pop_back(); lines.push_back(line); }
    return lines;
}
// Restore only the packet rate changed by this action. Keep binds and all other settings.
inline std::string EditOverlayPacketRate(const std::string& current, const std::string* original=nullptr) {
    const std::string section="[tagame.matchstatsexporter_ta]";
    std::vector<std::string> replacement;
    if (original) {
        bool inside=false;
        for (const auto& line : OverlayConfigLines(*original)) {
            const auto normalized=OverlayConfigKey(line);
            if (!normalized.empty() && normalized[0]=='[') inside=normalized==section;
            const auto equal=line.find('=');
            if (inside && equal!=std::string::npos && OverlayConfigKey(line.substr(0,equal))=="packetsendrate") replacement.push_back(line);
        }
    } else replacement.push_back("PacketSendRate=15");
    auto lines=OverlayConfigLines(current);
    bool inside=false, found=false;
    std::vector<std::string> out;
    for (const auto& line : lines) {
        const auto normalized=OverlayConfigKey(line);
        if (!normalized.empty() && normalized[0]=='[') {
            inside=normalized==section;
            out.push_back(line);
            if (inside && !found) { out.insert(out.end(),replacement.begin(),replacement.end()); found=true; }
            continue;
        }
        const auto equal=line.find('=');
        if (inside && equal!=std::string::npos && OverlayConfigKey(line.substr(0,equal))=="packetsendrate") continue;
        out.push_back(line);
    }
    if (!found && !replacement.empty()) {
        out.push_back("");out.push_back("[TAGame.MatchStatsExporter_TA]");
        out.insert(out.end(),replacement.begin(),replacement.end());
    }
    const auto newline=current.find("\r\n")!=std::string::npos ? "\r\n" : "\n";
    std::string result; for (const auto& line : out) result+=line+newline;
    return result;
}
}
