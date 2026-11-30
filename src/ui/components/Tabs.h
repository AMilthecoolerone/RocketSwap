#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include <string>
#include <vector>

namespace rs::ui {

struct TabItem {
    std::string label;
    int count = -1;  // negative hides the counter
};

float TabsHeight();

// Total width the strip needs. Pages use this to decide whether to show the
// counters, or to fall back to a dropdown on narrow windows.
float TabsWidth(const std::vector<TabItem>& tabs);

// Underline tab strip with a sliding indicator. Returns true on change.
bool Tabs(const char* id, const ImRect& bounds, const std::vector<TabItem>& tabs, int& selected);

}  // namespace rs::ui
