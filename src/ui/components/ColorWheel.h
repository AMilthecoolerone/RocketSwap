#pragma once

#include <imgui.h>
#include <imgui_internal.h>

namespace rs::ui {

// Shared hue/saturation disc and brightness slider used anywhere RocketSwap
// asks for an exact RGB colour.
bool ColorWheel(const char* id, const ImRect& area, float rgb[3]);

}  // namespace rs::ui
