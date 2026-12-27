#pragma once

namespace rs::app {

struct NewYear {
    int year = 0;
    int secondsLeft = 0;

    constexpr bool celebrating() const { return year != 0 && secondsLeft == 0; }
    static NewYear Now();

    static constexpr NewYear At(int year, int month, int day, int hour, int minute, int second) {
        if (month == 12 && day >= 26)
            return {year + 1, (32 - day) * 86400 - hour * 3600 - minute * 60 - second};
        if (month == 1 && day <= 2) return {year, 0};
        return {};
    }
};

}  // namespace rs::app
