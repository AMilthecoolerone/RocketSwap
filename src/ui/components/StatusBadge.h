#pragma once

#include <imgui.h>
#include <imgui_internal.h>

namespace rs::ui {

enum class BadgeTone {
    Neutral,
    Accent,
    Success,
    Warning,
    Error,
    Info,
    Custom,  // uses BadgeOptions::rgb
};

struct BadgeOptions {
    BadgeTone tone = BadgeTone::Neutral;
    bool dot = false;      // leading status dot
    bool solid = false;    // filled instead of tinted
    bool compact = false;
    unsigned int rgb = 0;  // for BadgeTone::Custom
};

float BadgeHeight(const BadgeOptions& options = {});
float BadgeWidth(const char* label, const BadgeOptions& options = {});

// Draws left-aligned at `topLeft`; returns the width consumed.
float StatusBadge(const ImVec2& topLeft, const char* label, const BadgeOptions& options = {});

// Draws inside an explicit box, vertically centred.
void StatusBadgeIn(const ImRect& bounds, const char* label, const BadgeOptions& options = {});

}  // namespace rs::ui
