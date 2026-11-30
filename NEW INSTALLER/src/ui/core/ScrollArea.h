// Scrollable region with inertia-free smooth wheel scrolling and a slim
// overlay scrollbar that fades in only while it is relevant.
//
// ImGui's own scrollbar is suppressed; the wheel is integrated manually so the
// motion matches the rest of the shell instead of jumping a fixed number of
// lines per notch.
#pragma once

#include <imgui.h>
#include <imgui_internal.h>

namespace rs::ui {

struct ScrollAreaOptions {
    // Extra room reserved on the right so content never sits under the bar.
    float gutter = 0.0f;
    // Draw a hairline at the top edge once the content has scrolled away.
    bool showScrolledDivider = false;
    // Fade content out at whichever edge it continues past, so a grid dissolves
    // into the page instead of being sliced by the region's boundary.
    bool fadeEdges = false;
};

// Returns false when the region is fully clipped; End must still be called.
bool BeginScrollArea(const char* id, const ImVec2& size, const ScrollAreaOptions& options = {});
void EndScrollArea();

// Current scroll offset of the innermost scroll area, in pixels.
float CurrentScrollY();

// True when the innermost scroll area is resting at its bottom.
bool AtBottom();

// Requests a smooth scroll to the bottom of the innermost scroll area.
// Call from inside the region; it feeds the same target the wheel drives.
void ScrollToBottom();

}  // namespace rs::ui
