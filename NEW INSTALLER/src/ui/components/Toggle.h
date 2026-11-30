#pragma once

#include <imgui.h>
#include <imgui_internal.h>

namespace rs::ui {

struct ToggleOptions {
    bool disabled = false;
    bool compact = false;
};

ImVec2 ToggleSize(const ToggleOptions& options = {});

// Draws vertically centred inside `bounds`, right-aligned when the box is
// wider than the switch. Returns true when the value changed.
bool Toggle(const char* id, const ImRect& bounds, bool& value,
            const ToggleOptions& options = {});

}  // namespace rs::ui
