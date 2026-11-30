#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include "ui/theme/Icons.h"

namespace rs::ui {

struct EmptyStateOptions {
    icons::Icon icon = icons::Icon::Search;
    const char* title = "Nothing here";
    const char* description = nullptr;
    const char* actionLabel = nullptr;  // nullptr hides the button
    bool compact = false;
};

// Centres the state inside `bounds`. Returns true when the action is pressed.
bool EmptyState(const char* id, const ImRect& bounds, const EmptyStateOptions& options);

}  // namespace rs::ui
