// Text entry.
//
// The frame, icons and placeholder are drawn by us; the caret, selection,
// clipboard and IME handling come from ImGui's InputText, restyled to be
// invisible so only our chrome shows.
#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include <string>

#include "ui/theme/Icons.h"

namespace rs::ui {

struct SearchFieldOptions {
    const char* placeholder = "Search";
    bool showClearButton = true;
    bool disabled = false;
    // Draws the "/" affordance on the right while the field is empty.
    bool showShortcutHint = false;
};

float SearchFieldHeight();

// Returns true on any edit. `value` is updated in place.
bool SearchField(const char* id, const ImRect& bounds, std::string& value,
                 const SearchFieldOptions& options = {});

struct TextFieldOptions {
    const char* placeholder = "";
    icons::Icon leadingIcon = icons::Icon::None;
    bool disabled = false;
    bool password = false;
    int maxLength = 0;  // 0 = unlimited
};

bool TextField(const char* id, const ImRect& bounds, std::string& value,
               const TextFieldOptions& options = {});

// True while any text field owns keyboard input; the shell uses this to hold
// back single-key shortcuts.
bool AnyTextFieldActive();

}  // namespace rs::ui
