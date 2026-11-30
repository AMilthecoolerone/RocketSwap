#include "ui/core/Anim.h"

#include "ui/theme/Theme.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace rs::ui::anim {
namespace {

struct Entry {
    float value = 0.0f;
    unsigned int lastFrame = 0;
};

std::unordered_map<ImU64, Entry> g_values;
float g_delta = 1.0f / 60.0f;
unsigned int g_frame = 0;

// Entries untouched for this many frames are dropped. Two seconds at 60Hz is
// long enough that scrolling a grid back and forth never loses hover state.
constexpr unsigned int kEvictAfterFrames = 120;

}  // namespace

void NewFrame(float deltaSeconds) {
    // Clamp so a stalled frame (dragging the window, waking from sleep) cannot
    // make animations overshoot or freeze.
    g_delta = std::clamp(deltaSeconds, 1.0f / 1000.0f, 1.0f / 20.0f);
    ++g_frame;

    if ((g_frame % 120u) != 0u || g_values.empty()) {
        return;
    }
    for (auto it = g_values.begin(); it != g_values.end();) {
        it = (g_frame - it->second.lastFrame > kEvictAfterFrames) ? g_values.erase(it)
                                                                 : std::next(it);
    }
}

int LiveValueCount() {
    return static_cast<int>(g_values.size());
}

float Value(ImGuiID id, int channel, float target, float rate) {
    const ImU64 key = (static_cast<ImU64>(id) << 8) | static_cast<ImU64>(channel & 0xFF);
    Entry& entry = g_values[key];

    if (entry.lastFrame == 0) {
        entry.value = target;  // first sight: adopt, do not animate in
    } else if (theme::Active().motion().reduced) {
        entry.value = target;
    } else {
        entry.value = Approach(entry.value, target, rate, g_delta);
    }
    entry.lastFrame = g_frame;
    return entry.value;
}

float Approach(float current, float target, float rate, float deltaSeconds) {
    if (rate <= 0.0f) {
        return target;
    }
    const float t = 1.0f - std::exp(-rate * deltaSeconds);
    const float next = current + (target - current) * t;
    // Snap when close enough that further frames would be invisible; this also
    // stops long tails of sub-pixel redraws.
    return std::fabs(target - next) < 0.0008f ? target : next;
}

float EaseOutCubic(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    const float inv = 1.0f - t;
    return 1.0f - inv * inv * inv;
}

float EaseOutQuint(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    const float inv = 1.0f - t;
    return 1.0f - inv * inv * inv * inv * inv;
}

float EaseInOutCubic(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t < 0.5f ? 4.0f * t * t * t : 1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) * 0.5f;
}

float SmoothStep(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

}  // namespace rs::ui::anim
