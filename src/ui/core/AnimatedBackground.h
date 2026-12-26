#pragma once

#include <imgui.h>
#include <imgui_internal.h>
#include <string>
#include <vector>

namespace rs::ui {

// Indices are persisted; append new styles without reordering existing ones.
inline constexpr int kSnowBackground = 3;
inline constexpr int kOffBackground = 0;
inline constexpr int kFireworksBackground = 4;
inline constexpr int kAnimatedBackgroundCount = 5;
void DrawFireworks(ImDrawList* dl, const ImRect& bounds, double seconds, bool finale);
void DrawFirework(ImDrawList* dl, ImVec2 center, float launchY, float radius,
                  ImU32 color, float phase, float opacity);
const std::vector<std::string>& AnimatedBackgroundNames();
void DrawSnowflake(ImDrawList* drawList, const ImVec2& center, float radius, ImU32 color);

void DrawAnimatedBackground(ImDrawList* drawList, const ImRect& bounds,
                            double elapsedSeconds, int style, bool celebrating);

}  // namespace rs::ui
