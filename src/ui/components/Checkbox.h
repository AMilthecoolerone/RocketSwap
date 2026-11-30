#pragma once

#include <imgui.h>
#include <imgui_internal.h>

namespace rs::ui {

struct CheckboxOptions {
    bool disabled = false;
    bool indeterminate = false;
};

float CheckboxSize();

// Box only, vertically centred at the left edge of `bounds`.
bool Checkbox(const char* id, const ImRect& bounds, bool& value,
              const CheckboxOptions& options = {});

// Box plus a clickable label filling `bounds`.
bool CheckboxWithLabel(const char* id, const ImRect& bounds, const char* label, bool& value,
                       const CheckboxOptions& options = {});

}  // namespace rs::ui
