#pragma once

#include <cstddef>

#include "ui/pages/Page.h"

namespace rs::ui {

class ConsolePage final : public IPage {
public:
    void Draw(const ImRect& content, PageContext& context) override;

private:
    // Used to tell "a new entry arrived" from "the reader scrolled", so the
    // view only follows the tail when it was already at the tail.
    std::size_t lastEntryCount_ = 0;
};

}  // namespace rs::ui
