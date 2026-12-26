#include "app/HolidayEvent.h"
#include "app/NewYear.h"

using rs::app::NewYear;

static_assert(!NewYear::At(2026, 12, 25, 23, 59, 59).year);
static_assert(NewYear::At(2026, 12, 26, 0, 0, 0).secondsLeft == 6 * 86400);
constexpr auto lastSecond = NewYear::At(2026, 12, 31, 23, 59, 59);
static_assert(lastSecond.year == 2027 && lastSecond.secondsLeft == 1 && !lastSecond.celebrating());
static_assert(NewYear::At(2027, 1, 1, 0, 0, 0).celebrating());
static_assert(NewYear::At(2027, 1, 2, 23, 59, 59).celebrating());
constexpr auto normal = NewYear::At(2027, 1, 3, 0, 0, 0);
static_assert(!normal.year && !normal.celebrating());
static_assert(NewYear::At(2028, 12, 31, 23, 59, 59).year == 2029);

// Christmas branding ends exactly when New Year branding starts, and never overlaps it.
using rs::app::HolidayEvent;
static_assert(HolidayEvent::IsChristmasDate(12, 1) && HolidayEvent::IsChristmasDate(12, 25));
static_assert(!HolidayEvent::IsChristmasDate(11, 30) && !HolidayEvent::IsChristmasDate(12, 26));
static_assert(!HolidayEvent::IsChristmasDate(1, 1) && !HolidayEvent::IsChristmasDate(1, 5));

// live_lobby.py reads these saved numbers, so they must never change.
using rs::app::TempleLobby;
static_assert(static_cast<int>(TempleLobby::Day) == 0 && static_cast<int>(TempleLobby::Night) == 1 &&
              static_cast<int>(TempleLobby::RealTime) == 2);

int main() {}
