#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include <string>
#include <vector>

#include "ui/theme/Icons.h"

namespace rs::ui {

struct SegmentedOptions {
    bool disabled = false;
    bool compact = false;
    // Optional icon per segment; pass an empty vector for text-only.
    std::vector<icons::Icon> icons;
    bool iconOnly = false;
};

float SegmentedHeight(const SegmentedOptions& options = {});
float SegmentedWidth(const std::vector<std::string>& labels, const SegmentedOptions& options = {});

// Returns true when the selection changed.
bool SegmentedControl(const char* id, const ImRect& bounds,
                      const std::vector<std::string>& labels, int& selected,
                      const SegmentedOptions& options = {});

}  // namespace rs::ui
