#include "app/DonationReminder.h"
#include <cassert>
#include <iostream>

int main() {
    using Timer = rs::app::DonationCountdown;
    using namespace std::chrono;
    const Timer::Clock::time_point start{};
    Timer timer;
    assert(!timer.CanClose(start));
    assert(timer.Remaining(start) == 10);
    timer.Start(start);
    for (int second = 0; second < 10; ++second) {
        assert(timer.Remaining(start + seconds(second)) == 10 - second);
        assert(!timer.CanClose(start + seconds(second)));
        assert(timer.Remaining(start + seconds(second) + milliseconds(999)) == 10 - second);
        assert(!timer.CanClose(start + seconds(second) + milliseconds(999)));
    }
    assert(timer.Remaining(start + seconds(10)) == 0);
    assert(timer.CanClose(start + seconds(10)));
    assert(timer.CanClose(start + hours(1)));
    assert(timer.Progress(start) == 0.0f);
    assert(timer.Progress(start + seconds(5)) == 0.5f);
    assert(timer.Progress(start + seconds(10)) == 1.0f);
    assert(timer.Progress(start - seconds(5)) == 0.0f);
    assert(timer.Remaining(start - seconds(5)) == 10);
    timer.Start(start + hours(2));
    assert(!timer.CanClose(start + hours(2)));
    using Schedule = rs::app::DonationSchedule;
    constexpr std::int64_t now = 1'700'000'000;
    // First launch: schedule 7 to 14 days out, never show immediately.
    for (unsigned r = 0; r < 16; ++r) {
        const auto first = Schedule::Decide(now, 0, r);
        assert(!first.show);
        assert(first.nextDueAt >= now + 7 * Schedule::Day && first.nextDueAt <= now + 14 * Schedule::Day);
    }
    // Not yet due: keep the saved deadline.
    const auto waiting = Schedule::Decide(now, now + 60, 3);
    assert(!waiting.show && waiting.nextDueAt == now + 60);
    // Due (or overdue): show once and move the deadline forward.
    const auto due = Schedule::Decide(now, now, 0);
    assert(due.show && due.nextDueAt == now + 7 * Schedule::Day);
    const auto overdue = Schedule::Decide(now, now - 30 * Schedule::Day, 7);
    assert(overdue.show && overdue.nextDueAt == now + 14 * Schedule::Day);
    std::cout << "PASS: local schedule waits 7-14 days, shows once when due; full 10-second countdown; Close stays locked through 9.999s; progress clamps; a new presentation resets the timer.\n";
}
