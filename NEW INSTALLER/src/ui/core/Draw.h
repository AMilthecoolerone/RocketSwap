// Painting primitives shared by every component.
//
// These wrap ImDrawList with theme-aware defaults: hairlines that stay one
// physical pixel, text that respects the type scale's tracking and optical
// centring, and a layered soft shadow for floating surfaces.
#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include <string>

#include "ui/theme/Typography.h"

namespace rs::ui::draw {

enum class Align { Left, Center, Right };

// ---------------------------------------------------------------------------
// Surfaces
// ---------------------------------------------------------------------------

void Rect(ImDrawList* dl, const ImRect& r, ImU32 fill, float rounding = 0.0f,
          ImDrawFlags corners = ImDrawFlags_RoundCornersAll);

void RectOutline(ImDrawList* dl, const ImRect& r, ImU32 color, float rounding = 0.0f,
                 float thickness = 0.0f,
                 ImDrawFlags corners = ImDrawFlags_RoundCornersAll);

// Fill plus a one-pixel inset hairline — the standard panel treatment.
void Panel(ImDrawList* dl, const ImRect& r, ImU32 fill, ImU32 border, float rounding);

// Layered soft shadow for menus, modals and toasts.
void Shadow(ImDrawList* dl, const ImRect& r, float rounding, float spread,
            float opacity = 1.0f, const ImVec2& offset = ImVec2(0.0f, 4.0f));

// Keyboard focus indicator, drawn just outside the control's box.
void FocusRing(ImDrawList* dl, const ImRect& r, float rounding, float alpha = 1.0f);

void HDivider(ImDrawList* dl, float x0, float x1, float y, ImU32 color);
void VDivider(ImDrawList* dl, float x, float y0, float y1, ImU32 color);

// ---------------------------------------------------------------------------
// Text
// ---------------------------------------------------------------------------

ImVec2 TextSize(type::Role role, const char* text, const char* end = nullptr);

// Draws at a top-left position.
void Text(ImDrawList* dl, type::Role role, const ImVec2& pos, ImU32 color, const char* text,
          const char* end = nullptr);

// Draws inside a box with horizontal alignment, optical vertical centring and
// automatic middle-truncation when the string does not fit.
void TextIn(ImDrawList* dl, type::Role role, const ImRect& box, ImU32 color, const char* text,
            Align align = Align::Left, bool verticalCenter = true, bool ellipsis = true);

// Word-wrapped paragraph. Returns the height consumed.
float TextWrapped(ImDrawList* dl, type::Role role, const ImVec2& pos, float wrapWidth,
                  ImU32 color, const char* text);

float TextWrappedHeight(type::Role role, float wrapWidth, const char* text);

// Vertical offset that optically centres a single line of this role in `box`.
float TextBaselineY(type::Role role, const ImRect& box);

// Truncates to `maxWidth`, appending an ellipsis. Returns the display string.
std::string Truncate(type::Role role, const char* text, float maxWidth);

// ---------------------------------------------------------------------------
// Images
// ---------------------------------------------------------------------------

// Draws a texture inside `box`, preserving aspect ratio (letterboxed).
void ImageContain(ImDrawList* dl, ImTextureID texture, const ImVec2& textureSize,
                  const ImRect& box, ImU32 tint = IM_COL32_WHITE, float padding = 0.0f);

// Draws a texture filling `box`, cropping the overflow.
void ImageCover(ImDrawList* dl, ImTextureID texture, const ImVec2& textureSize, const ImRect& box,
                float rounding = 0.0f, ImU32 tint = IM_COL32_WHITE,
                ImDrawFlags corners = ImDrawFlags_RoundCornersAll);

}  // namespace rs::ui::draw
