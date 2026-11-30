#pragma once

#include <imgui.h>
#include <imgui_internal.h>

namespace rs::ui {

// Modern rectangular Saturation/Brightness gradient pad with horizontal Hue spectrum bar.
bool ColorWheel(const char* id, const ImRect& area, float rgb[3]);

// Horizontal strip of curated one-click color swatches (0xRRGGBB values).
bool ColorSwatches(const char* id, const ImRect& area, float rgb[3],
                   const unsigned int* swatches, int count);

}  // namespace rs::ui
