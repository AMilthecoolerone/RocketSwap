#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include "ui/theme/Icons.h"

namespace rs::ui {

enum class ButtonVariant {
    Primary,    // one per view at most — the accent fill
    Secondary,  // the default: raised surface with a hairline
    Ghost,      // toolbar actions; no chrome until hovered
    Subtle,     // accent-tinted, for secondary emphasis
    Danger,
};

enum class ButtonSize { Small, Medium, Large };

struct ButtonOptions {
    ButtonVariant variant = ButtonVariant::Secondary;
    ButtonSize size = ButtonSize::Medium;
    icons::Icon leadingIcon = icons::Icon::None;
    icons::Icon trailingIcon = icons::Icon::None;
    bool disabled = false;
    bool selected = false;   // renders in a persistent "on" state
    float minWidth = 0.0f;
    ImU32 primaryColor = 0;  // optional fill for a distinct primary action
};

// Intrinsic size of a button, for laying out toolbars right-to-left.
float ButtonHeight(ButtonSize size);
float ButtonWidth(const char* label, const ButtonOptions& options = {});

// Draws into an explicit rectangle. Returns true on click.
bool Button(const char* id, const ImRect& bounds, const char* label,
            const ButtonOptions& options = {});

}  // namespace rs::ui
