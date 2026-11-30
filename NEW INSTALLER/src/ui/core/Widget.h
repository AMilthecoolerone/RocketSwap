// The single interaction primitive every component is built on.
//
// Hit-testing, keyboard focus and clipping come from ImGui's item system;
// everything visible is then drawn by us. Components receive a fully resolved
// Interaction, including pre-smoothed hover / press / focus factors, so their
// paint code stays declarative.
#pragma once

#include <imgui.h>
#include <imgui_internal.h>

namespace rs::ui {

enum class Cursor {
    Arrow,
    Hand,
    Text,
    ResizeEW,
    ResizeNS,
};

struct Interaction {
    ImGuiID id = 0;
    ImRect bounds;

    bool visible = false;       // survived clipping; false means "skip painting"
    bool hovered = false;
    bool held = false;
    bool pressed = false;       // completed click
    bool rightClicked = false;
    bool doubleClicked = false;
    bool focused = false;       // keyboard focus
    bool disabled = false;

    // Smoothed 0..1 factors, safe to use directly as blend weights.
    float hover = 0.0f;
    float press = 0.0f;
    float focus = 0.0f;

    explicit operator bool() const { return pressed; }
};

// Registers an interactive box and resolves its state.
// Call after computing the box; paint using the returned factors.
Interaction Interactive(const char* strId, const ImRect& bounds, bool disabled = false,
                        ImGuiButtonFlags flags = 0);
Interaction Interactive(ImGuiID id, const ImRect& bounds, bool disabled = false,
                        ImGuiButtonFlags flags = 0);

// A non-clickable box that still reports hover — used by rows and cards that
// only need a hover wash, and by tooltip anchors.
Interaction Hoverable(const char* strId, const ImRect& bounds);

void SetCursor(Cursor cursor);

// Reserves layout space so ImGui's cursor keeps advancing while we position
// things manually. Pages that slice rectangles call this once per section.
void ReserveSpace(const ImVec2& size);
void ReserveTo(float bottomY);

}  // namespace rs::ui
