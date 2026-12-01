// Frame-rate independent micro-animations.
//
// Widgets never store their own animation state: they ask for a value keyed by
// their ImGui id and a channel index, and it converges toward the target with
// exponential smoothing. Entries are garbage collected once their widget stops
// being drawn, so this scales to grids with thousands of cells.
#pragma once

#include <imgui.h>

namespace rs::ui::anim {

// Called once per frame before any widget code runs.
void NewFrame(float deltaSeconds);

// Number of live animation entries — exposed for the diagnostics panel.
int LiveValueCount();

// Converges the value stored at (id, channel) toward `target`.
// `rate` is the exponential smoothing rate; see theme::Motion for the scale.
float Value(ImGuiID id, int channel, float target, float rate);

// One-shot smoothing without persistent storage.
float Approach(float current, float target, float rate, float deltaSeconds);

// Easing curves used for entrance transitions.
float EaseOutCubic(float t);
float EaseOutQuint(float t);
float EaseInOutCubic(float t);
float SmoothStep(float t);

}  // namespace rs::ui::anim
