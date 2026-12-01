// Rectangle algebra for manual layout.
//
// Pages compose by slicing a content rectangle rather than by relying on
// ImGui's cursor flow, which is what keeps them responsive at any window size.
#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>

namespace rs::ui {

inline ImRect RectFrom(const ImVec2& topLeft, const ImVec2& size) {
    return ImRect(topLeft, ImVec2(topLeft.x + size.x, topLeft.y + size.y));
}

inline ImRect Inset(const ImRect& r, float amount) {
    return ImRect(r.Min.x + amount, r.Min.y + amount, r.Max.x - amount, r.Max.y - amount);
}

inline ImRect Inset(const ImRect& r, float x, float y) {
    return ImRect(r.Min.x + x, r.Min.y + y, r.Max.x - x, r.Max.y - y);
}

inline ImRect Inset(const ImRect& r, float left, float top, float right, float bottom) {
    return ImRect(r.Min.x + left, r.Min.y + top, r.Max.x - right, r.Max.y - bottom);
}

inline ImRect Offset(const ImRect& r, float dx, float dy) {
    return ImRect(r.Min.x + dx, r.Min.y + dy, r.Max.x + dx, r.Max.y + dy);
}

// Removes `amount` from the given edge and returns the removed strip.
// The source rectangle shrinks in place, so a page reads top-to-bottom.
inline ImRect TakeTop(ImRect& r, float amount) {
    const float split = std::min(r.Max.y, r.Min.y + amount);
    const ImRect taken(r.Min.x, r.Min.y, r.Max.x, split);
    r.Min.y = split;
    return taken;
}

inline ImRect TakeBottom(ImRect& r, float amount) {
    const float split = std::max(r.Min.y, r.Max.y - amount);
    const ImRect taken(r.Min.x, split, r.Max.x, r.Max.y);
    r.Max.y = split;
    return taken;
}

inline ImRect TakeLeft(ImRect& r, float amount) {
    const float split = std::min(r.Max.x, r.Min.x + amount);
    const ImRect taken(r.Min.x, r.Min.y, split, r.Max.y);
    r.Min.x = split;
    return taken;
}

inline ImRect TakeRight(ImRect& r, float amount) {
    const float split = std::max(r.Min.x, r.Max.x - amount);
    const ImRect taken(split, r.Min.y, r.Max.x, r.Max.y);
    r.Max.x = split;
    return taken;
}

inline void SkipTop(ImRect& r, float amount) {
    r.Min.y = std::min(r.Max.y, r.Min.y + amount);
}

// Centres a box of `size` inside `outer`.
inline ImRect CenterIn(const ImRect& outer, const ImVec2& size) {
    const ImVec2 center = outer.GetCenter();
    return ImRect(std::round(center.x - size.x * 0.5f), std::round(center.y - size.y * 0.5f),
                  std::round(center.x + size.x * 0.5f), std::round(center.y + size.y * 0.5f));
}

// Aligns a box of `size` vertically centred against the left edge of `outer`.
inline ImRect LeftCenter(const ImRect& outer, const ImVec2& size, float inset = 0.0f) {
    const float y = std::round(outer.GetCenter().y - size.y * 0.5f);
    return ImRect(outer.Min.x + inset, y, outer.Min.x + inset + size.x, y + size.y);
}

inline ImRect RightCenter(const ImRect& outer, const ImVec2& size, float inset = 0.0f) {
    const float y = std::round(outer.GetCenter().y - size.y * 0.5f);
    return ImRect(outer.Max.x - inset - size.x, y, outer.Max.x - inset, y + size.y);
}

inline ImRect Snap(const ImRect& r) {
    return ImRect(std::round(r.Min.x), std::round(r.Min.y), std::round(r.Max.x),
                  std::round(r.Max.y));
}

// True when any part of the rectangle falls inside the current window's clip
// region. Long lists use this to skip paint work for off-screen rows, which is
// what keeps a catalogue of thousands of items cheap to draw.
inline bool InView(const ImRect& r) {
    const ImRect& clip = ImGui::GetCurrentWindowRead()->ClipRect;
    return r.Max.y >= clip.Min.y && r.Min.y <= clip.Max.y && r.Max.x >= clip.Min.x &&
           r.Min.x <= clip.Max.x;
}

// Uniform grid metrics: given an available width and a preferred cell width,
// returns the column count and the exact cell width that fills the row.
struct GridSpec {
    int columns = 1;
    float cellWidth = 0.0f;
    float gap = 0.0f;
};

inline GridSpec ComputeGrid(float availableWidth, float preferredCellWidth, float gap,
                            int minColumns = 1, int maxColumns = 64) {
    GridSpec spec;
    spec.gap = gap;
    const float unit = std::max(1.0f, preferredCellWidth + gap);
    spec.columns = std::clamp(static_cast<int>((availableWidth + gap) / unit), minColumns,
                              maxColumns);
    spec.cellWidth =
        (availableWidth - gap * static_cast<float>(spec.columns - 1)) /
        static_cast<float>(spec.columns);
    return spec;
}

}  // namespace rs::ui
