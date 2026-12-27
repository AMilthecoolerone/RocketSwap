#pragma once
#include "ui/pages/Page.h"

namespace rs::ui {
class CratesPage final : public IPage {
public:
    void Draw(const ImRect& content, PageContext& context) override;
};
}  // namespace rs::ui
