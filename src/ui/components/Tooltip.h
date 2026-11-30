#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include "ui/core/Widget.h"

namespace rs::ui {

// Shows a tooltip after a short dwell on the given interaction.
// The delay is skipped while another tooltip is already on screen, which is
// what makes scanning a row of icon buttons feel immediate.
void Tooltip(const Interaction& anchor, const char* text, const char* shortcut = nullptr);

// Same, for regions that are not full interactions (table headers, chips).
void TooltipForRect(const char* id, const ImRect& bounds, const char* text,
                    const char* shortcut = nullptr);

// Called once per frame by the shell, after all pages have drawn.
void EndTooltipFrame();

}  // namespace rs::ui
