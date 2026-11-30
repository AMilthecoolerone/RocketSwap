#pragma once
#include <string>

namespace rs::backend {
inline std::string CanonicalOverlayName(const std::string& name) {
    return name == "Peak MMR" ? "Scoreboard MMR" : name;
}
inline std::wstring ScoreboardRatingLabel(int mode, int current, int peak, bool /*unavailable*/, bool cachedCurrent = false) {
    // Missing values stay invisible. Valid saved ratings still work offline.
    if ((mode != 1 && current <= 0) || (mode != 0 && peak <= 0)) return {};
    const std::wstring now = std::to_wstring(current);
    const std::wstring highest = std::to_wstring(peak);
    if (mode == 0) return (cachedCurrent ? L"LAST " : L"MMR ") + now;
    if (mode == 1) return L"PEAK " + highest;
    return (cachedCurrent ? L"LAST " : L"") + now + L"  /  P" + highest;
}
} // namespace rs::backend
