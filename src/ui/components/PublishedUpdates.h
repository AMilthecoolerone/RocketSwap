#pragma once

#include <cstddef>
#include <imgui_internal.h>

namespace rs::ui {

// Both pages share the published feed and its reader presentation.
class PublishedUpdates {
public:
    void DrawCards(ImRect& area, std::size_t maximumEntries = 2, bool allowRefresh = false);
    // Call outside the page's scroll child so the modal has a stable scope.
    void DrawReader();

private:
    int openUpdate_ = -1;
    bool openRequested_ = false;
};

}  // namespace rs::ui
