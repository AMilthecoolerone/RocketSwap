#pragma once

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

// Text and progress helpers shared by the Workshop Maps page and the in-game
// Workshop switcher, so both show maps and installs the same way.
namespace rs::ui::workshopfmt {

// 940 -> "940", 14650 -> "14.6K", 92992 -> "93K", 1280000 -> "1.3M"
inline std::string CompactCount(int value) {
    char buffer[32];
    if (value >= 1000000) {
        std::snprintf(buffer, sizeof(buffer), "%.1fM", value / 1000000.0);
    } else if (value >= 10000) {
        std::snprintf(buffer, sizeof(buffer), "%.0fK", value / 1000.0);
    } else if (value >= 1000) {
        std::snprintf(buffer, sizeof(buffer), "%.1fK", value / 1000.0);
    } else {
        std::snprintf(buffer, sizeof(buffer), "%d", std::max(value, 0));
    }
    std::string text = buffer;
    // "14.0K" reads better as "14K".
    if (const auto dot = text.find(".0"); dot != std::string::npos && dot + 2 < text.size() &&
                                          !std::isdigit(static_cast<unsigned char>(text[dot + 2])))
        text.erase(dot, 2);
    return text;
}

// 163.9 -> "164 MB", 4.2 -> "4.2 MB", 0.4 -> "< 1 MB", 1536 -> "1.5 GB"; 0 -> ""
inline std::string Size(float megabytes) {
    if (megabytes <= 0.0f) return {};
    char buffer[32];
    if (megabytes >= 1024.0f) std::snprintf(buffer, sizeof(buffer), "%.1f GB", megabytes / 1024.0f);
    else if (megabytes >= 10.0f) std::snprintf(buffer, sizeof(buffer), "%.0f MB", megabytes);
    else if (megabytes >= 1.0f) std::snprintf(buffer, sizeof(buffer), "%.1f MB", megabytes);
    else return "< 1 MB";
    return buffer;
}

// "2022-07-02" -> "Jul 2022". Anything else is returned unchanged.
inline std::string MonthYear(const std::string& isoDate) {
    static constexpr const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                              "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    if (isoDate.size() < 7 || isoDate[4] != '-') return isoDate;
    const int month = std::atoi(isoDate.substr(5, 2).c_str());
    if (month < 1 || month > 12) return isoDate;
    return std::string(kMonths[month - 1]) + " " + isoDate.substr(0, 4);
}

// How far an install is, from the status text the Workshop backend reports
// while it works. Returns 0..1, or a negative value when the step has no
// measurable progress (the bar should then show activity without a fill).
inline float InstallProgress(std::string_view status, float archiveMb) {
    const auto has = [&](std::string_view text) { return status.find(text) != std::string_view::npos; };
    if (status.empty() || has("Finding download") || has("Checking map page")) return 0.02f;
    if (has("Starting download")) return 0.05f;
    if (has("Downloading")) {
        const auto digits = status.find_first_of("0123456789");
        if (digits == std::string_view::npos || archiveMb <= 0.0f) return -1.0f;
        const float done = std::strtof(std::string(status.substr(digits)).c_str(), nullptr);
        return 0.05f + 0.80f * std::clamp(done / archiveMb, 0.0f, 1.0f);
    }
    if (has("Unpacking")) return 0.87f;
    if (has("shared Workshop textures")) return 0.90f;
    if (has("Staging")) return 0.94f;
    if (has("Installing")) return 0.97f;
    return -1.0f;
}

}  // namespace rs::ui::workshopfmt
