#pragma once
#include "ui/pages/Page.h"
#include <array>
#include <vector>

namespace rs::ui {
class DonationsPage final : public IPage {
public:
    void Draw(const ImRect& content, PageContext& context) override;
private:
    struct RoleAnimation {
        std::string file;
        int columns = 1;
        int cell = 96;
        std::vector<int> ends;
    };
    std::array<RoleAnimation, 3> animations_;
    bool animationsLoaded_ = false;
};
}  // namespace rs::ui
