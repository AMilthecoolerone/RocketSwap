#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include "ui/pages/Page.h"

namespace rs::ui {

// Width of the sidebar for the current collapsed state.
float SidebarWidth(const app::AppState& state);

// Draws the full-height navigation rail. Navigation is written back into
// context.state.
void Sidebar(const ImRect& bounds, PageContext& context);

}  // namespace rs::ui
