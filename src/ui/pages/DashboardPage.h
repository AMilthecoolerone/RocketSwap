#pragma once

#include "ui/components/PublishedUpdates.h"
#include "ui/pages/Page.h"

namespace rs::ui {

class DashboardPage final : public IPage {
public:
    void Draw(const ImRect& content, PageContext& context) override;

private:
    PublishedUpdates publishedUpdates_;
};

}  // namespace rs::ui
