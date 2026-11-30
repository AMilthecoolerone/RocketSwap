#pragma once
#include <algorithm>
#include <cstdint>
#include <istream>
#include <sstream>
#include <string>
#include <vector>

namespace rs::app {
struct MatchPresence {
    bool active=false, overtime=false, freeplay=false, replay=false, ranked=false;
    int blue=0, orange=0, seconds=0, mmr=0;
    std::string playlist="Match";
};
inline MatchPresence ParseMatchPresence(std::istream& input,std::int64_t now) {
    MatchPresence result;
    bool connected=false;
    std::string line;
    while (std::getline(input,line)) {
        std::vector<std::string> f; std::stringstream stream(line); std::string value;
        while(std::getline(stream,value,'\t')) f.push_back(value);
        if(f.empty()) continue;
        if(f[0]=="S" && f.size()>=9) connected=f[8]=="1";
        if(f[0]!="L") continue;
        // Old snapshots lack a reliable match type. Do not advertise a
        // roster-size guess as a live competitive match.
        if(!connected || f.size()<15) return {};
        try {
            const auto updated=std::stoll(f[14]);
            if(updated>now+5 || now-updated>15) return {};
            // Score/clock/playlist are match data, not local-player data. A
            // missing name must not hide them. New snapshots explicitly mark
            // whether an UpdateState has arrived (MatchCreated alone is not enough).
            result.active=f[1]=="1" && (f.size()<16 || f[15]=="1" || f[15]=="1\r");
            result.playlist=f[2];
            result.blue=std::max(0,std::stoi(f[3]));
            result.orange=std::max(0,std::stoi(f[4]));
            result.seconds=std::max(0,std::stoi(f[5]));
            result.overtime=f[6]=="1";
            result.mmr=std::max(0,std::stoi(f[10]));
            const int playlist=std::stoi(f[11]);
            result.freeplay=f[12]=="1"; result.replay=f[13]=="1";
            result.ranked=playlist==10 || playlist==11 || playlist==13 ||
                          playlist==27 || playlist==28 || playlist==29 || playlist==30;
            if(result.freeplay) { result.replay=false; result.ranked=false; result.mmr=0; }
        } catch(...) { return {}; }
        return result;
    }
    return {};
}
inline bool PresenceMatch(const MatchPresence& m) { return m.active && !m.freeplay && !m.replay; }
inline std::string PresenceDetails(const MatchPresence& m) {
    if(m.active && m.freeplay) return "Freeplay";
    if(m.active && m.replay) return "Watching a replay";
    if(!PresenceMatch(m)) return "Playing Rocket League";
    return (m.ranked ? "Ranked " : "")+m.playlist+
        (m.ranked && m.mmr>0 ? " | MMR: "+std::to_string(m.mmr) : "");
}
inline std::string PresenceScore(const MatchPresence& m) {
    if(!PresenceMatch(m)) return "";
    const std::string clock=m.overtime ? "Overtime" :
        std::to_string(m.seconds/60)+":"+(m.seconds%60<10 ? "0" : "")+
        std::to_string(m.seconds%60)+" remaining";
    return "Score "+std::to_string(m.blue)+" - "+std::to_string(m.orange)+" | "+clock;
}
}
