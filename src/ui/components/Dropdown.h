#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include <string>
#include <vector>

#include "ui/theme/Icons.h"

namespace rs::ui {

enum class DropdownFlag { None, England, Spain, France, Germany };

struct DropdownOptions {
    const char* placeholder = "Select";
    icons::Icon leadingIcon = icons::Icon::None;
    bool disabled = false;
    bool searchable = false;
    // Menu scrolls once it would exceed this height. 0 uses a sensible cap.
    float maxMenuHeight = 0.0f;
    // Optional swatch column, one packed 0xRRGGBB per item.
    const std::vector<unsigned int>* swatches = nullptr;
    // Optional country flag drawn directly by the renderer. This avoids
    // Windows replacing flag emoji sequences with two-letter country codes.
    const std::vector<DropdownFlag>* flags = nullptr;
};

float DropdownHeight();

// Returns true when the selection changed.
bool Dropdown(const char* id, const ImRect& bounds, const std::vector<std::string>& items,
              int& selected, const DropdownOptions& options = {});

}  // namespace rs::ui
