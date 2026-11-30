// Navigation model.
//
// One table describes the sidebar, the keyboard shortcuts and the dashboard's
// quick links, so the three can never disagree about what exists.
#pragma once

#include <vector>

#include "app/AppState.h"
#include "ui/theme/Icons.h"

namespace rs::ui {

struct NavEntry {
    app::PageId page;
    const char* label;
    icons::Icon icon;
    const char* group;     // section label; nullptr continues the previous one
    const char* shortcut;  // display string, e.g. "Ctrl 1"
    const char* imagePath = nullptr;  // optional raster artwork in place of the vector icon
};

const std::vector<NavEntry>& NavEntries();
const NavEntry& NavEntryFor(app::PageId page);

// Applies Ctrl+1..9 and Ctrl+, shortcuts. No effect while a text field has
// keyboard focus.
void ApplyNavigationShortcuts(app::AppState& state);

}  // namespace rs::ui
