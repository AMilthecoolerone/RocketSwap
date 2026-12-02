#pragma once

#include "ui/pages/MiscellaneousPage.h"
#include "ui/pages/Page.h"

namespace rs::backend {
struct OverlayConfig;
}

namespace rs::ui {

class OverlaysPage final : public IPage {
public:
    void Draw(const ImRect& content, PageContext& context) override;

private:
    // One self-contained card per overlay: header + a live, draggable preview on
    // a mock game screen + inline opacity/size controls.
    void DrawOverlayCard(const ImRect& card, backend::OverlayConfig& overlay, int index);
    void DrawWorkshopMenuTab(const ImRect& area, PageContext& context);
    InputOverlayPage inputOverlay_;
    int selectedTab_ = 0;
    int selectedOverlay_ = 0;
};

}  // namespace rs::ui
