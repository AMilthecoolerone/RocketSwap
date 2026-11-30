#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include <vector>

#include "ui/components/Button.h"
#include "ui/theme/Icons.h"

namespace rs::ui {

struct PageAction {
    const char* id = "";
    const char* label = nullptr;   // nullptr renders an icon-only button
    icons::Icon icon = icons::Icon::None;
    ButtonVariant variant = ButtonVariant::Secondary;
    bool disabled = false;
    const char* tooltip = nullptr;
};

// Height of the header block, including its bottom margin.
float PageHeaderHeight(const char* description, float width);

// Draws the title block and its trailing action row.
// Returns the index of the action that was pressed, or -1.
int PageHeader(const ImRect& bounds, const char* title, const char* description,
               const std::vector<PageAction>& actions = {});

}  // namespace rs::ui
