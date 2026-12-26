#pragma once

#include <imgui.h>
#include <imgui_internal.h>

namespace rs::ui {

struct NewYear {
    int year = 0;
    int secondsLeft = 0;

    static constexpr NewYear At(int year, int month, int day, int hour, int minute, int second) {
        if (month == 12 && day >= 26)
            return {year + 1, (32 - day) * 86400 - hour * 3600 - minute * 60 - second};
        if (month == 1 && day <= 5) return {year, 0};
        return {};
    }
};

enum class NewYearAction { None, Christmas, Event, Fireworks };
NewYearAction DrawNewYearBanner(const ImRect& bounds, NewYear date, bool eventActive, bool playing);

}  // namespace rs::ui
