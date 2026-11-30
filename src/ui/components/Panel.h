// Structural containers.
//
// The design leans on background steps and hairlines rather than nesting a
// card inside a card, so these are intentionally plain: a surface, a heading
// and a settings row. Anything more decorative belongs on a page, not here.
#pragma once

#include <imgui.h>
#include <imgui_internal.h>

namespace rs::ui {

enum class SurfaceLevel {
    Flat,     // page background; hairline only
    Raised,   // panel surface with a hairline
    Inset,    // recessed well for previews and empty slots
};

void Surface(const ImRect& bounds, SurfaceLevel level = SurfaceLevel::Raised,
             float rounding = -1.0f);

// Section heading: optional overline, a title, and optional supporting copy.
// Returns the height consumed so pages can slice below it.
float SectionHeadingHeight(const char* title, const char* description, float width,
                           const char* overline = nullptr);
void SectionHeading(const ImRect& bounds, const char* title, const char* description,
                    const char* overline = nullptr);

// Settings-style row: label and description on the left, a control slot on the
// right. Returns the rectangle reserved for the control.
//
// `controlHeight` of 0 gives the control its natural height, vertically
// centred. Passing the row height instead would stretch buttons, dropdowns and
// fields to the full row, which reads as a stray box glued to the panel edge.
float ListRowHeight(const char* description, float textWidth);
ImRect ListRow(const ImRect& bounds, const char* title, const char* description,
               float controlWidth, bool disabled = false, float controlHeight = 0.0f);

// Hairline between rows, inset to match the row padding.
void RowDivider(const ImRect& bounds, float insetX = 0.0f);

// Compact label/value pair used in detail panes.
void KeyValue(const ImRect& bounds, const char* key, const char* value,
              float keyWidth = 0.0f);

}  // namespace rs::ui
