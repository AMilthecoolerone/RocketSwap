// Navigation model.
//
// Navigation entries supply the labels and icons for the sidebar and dashboard.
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

// Applies Ctrl+1 through Ctrl+8, Ctrl+L and Ctrl+, outside text fields.
void ApplyNavigationShortcuts(app::AppState& state);

}  // namespace rs::ui
