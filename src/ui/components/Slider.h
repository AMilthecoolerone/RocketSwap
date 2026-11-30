#pragma once

#include <imgui.h>
#include <imgui_internal.h>

namespace rs::ui {

struct SliderOptions {
    float min = 0.0f;
    float max = 1.0f;
    float step = 0.0f;          // 0 = continuous
    const char* format = "%.0f%%";
    float displayScale = 100.0f;  // value is multiplied by this for display
    bool showValue = true;
    bool disabled = false;
    float valueColumnWidth = 0.0f;  // 0 = measured from the format string
};

float SliderHeight();

// Returns true while the value is being changed.
bool Slider(const char* id, const ImRect& bounds, float& value,
            const SliderOptions& options = {});

}  // namespace rs::ui
