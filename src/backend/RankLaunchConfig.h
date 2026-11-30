#pragma once
#include <sstream>
#include <string>

namespace rs::backend {
inline bool RankDisplayRequested(const std::string& line) {
    std::istringstream in(line);
    int enabled=0, playlist=0, tier=0, mmr=0, reward=-1, wins=-1;
    if (!(in >> enabled >> playlist >> tier >> mmr)) return false;
    in >> reward;
    in >> wins;
    return enabled == 1 || (reward >= 0 && reward <= 8) || (wins >= 0 && wins <= 10);
}
}
