#pragma once

#include <imgui.h>
#include <imgui_internal.h>
#include <string>
#include <vector>

namespace rs::ui {

// Indices are persisted; append new styles without reordering existing ones.
inline constexpr int kAnimatedBackgroundCount = 3;
const std::vector<std::string>& AnimatedBackgroundNames();

void DrawAnimatedBackground(ImDrawList* drawList, const ImRect& bounds,
                            double elapsedSeconds, int style);

}  // namespace rs::ui
