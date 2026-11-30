#include "ui/components/Pagination.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "ui/components/IconButton.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

// Builds the visible page list with gaps, e.g. 1 … 6 7 [8] 9 10 … 24.
// A negative entry marks an ellipsis.
std::vector<int> PageWindow(int page, int pageCount) {
    std::vector<int> pages;
    if (pageCount <= 7) {
        for (int i = 0; i < pageCount; ++i) {
            pages.push_back(i);
        }
        return pages;
    }
    const int first = 0;
    const int last = pageCount - 1;
    const int from = std::clamp(page - 1, first + 1, last - 3);
    const int to = std::clamp(page + 1, first + 3, last - 1);

    pages.push_back(first);
    if (from > first + 1) {
        pages.push_back(-1);
    }
    for (int i = from; i <= to; ++i) {
        pages.push_back(i);
    }
    if (to < last - 1) {
        pages.push_back(-1);
    }
    pages.push_back(last);
    return pages;
}

}  // namespace

float PaginationHeight() {
    return theme::M().controlSm;
}

bool Pagination(const char* id, const ImRect& bounds, int& page, int pageSize, int totalItems,
                const char* noun) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const int pageCount = std::max(1, (totalItems + pageSize - 1) / pageSize);
    page = std::clamp(page, 0, pageCount - 1);

    const int first = totalItems == 0 ? 0 : page * pageSize + 1;
    const int lastItem = std::min(totalItems, (page + 1) * pageSize);

    char summary[96];
    std::snprintf(summary, sizeof(summary), "%d\xE2\x80\x93%d of %d %s", first, lastItem,
                  totalItems, noun);
    draw::TextIn(dl, type::Role::Secondary, bounds, c.textTertiary, summary, draw::Align::Left);

    ImGui::PushID(id);
    bool changed = false;

    const float button = theme::M().controlSm;
    const float gap = m.xs;
    const std::vector<int> pages = PageWindow(page, pageCount);

    float width = button * 2.0f + gap * 2.0f;  // prev + next
    width += (button + gap) * static_cast<float>(pages.size());

    // Keep the page list visually anchored in the middle of the available
    // area. The range summary remains on the left for quick context.
    float x = std::round(bounds.GetCenter().x - width * 0.5f);
    const float y = std::round(bounds.GetCenter().y - button * 0.5f);

    IconButtonOptions arrow;
    arrow.variant = ButtonVariant::Secondary;
    arrow.size = ButtonSize::Small;
    arrow.disabled = page <= 0;
    if (IconButton("##prev", ImRect(x, y, x + button, y + button), icons::Icon::ChevronLeft,
                   arrow)) {
        --page;
        changed = true;
    }
    x += button + gap * 2.0f;

    for (size_t i = 0; i < pages.size(); ++i) {
        const ImRect box(x, y, x + button, y + button);
        if (pages[i] < 0) {
            draw::TextIn(dl, type::Role::Secondary, box, c.textTertiary, "\xE2\x80\xA6",
                         draw::Align::Center);
        } else {
            ImGui::PushID(static_cast<int>(i));
            const Interaction state = Interactive("##page", box);
            ImGui::PopID();

            const bool isCurrent = pages[i] == page;
            const ImU32 fill = isCurrent ? c.accentSubtle
                                         : theme::WithAlpha(c.surfaceHover, state.hover);
            draw::Rect(dl, box, fill, m.radiusSm);
            if (isCurrent) {
                draw::RectOutline(dl, box, c.accentBorder, m.radiusSm);
            }

            char label[8];
            std::snprintf(label, sizeof(label), "%d", pages[i] + 1);
            draw::TextIn(dl, type::Role::Label, box,
                         isCurrent ? c.accent
                                   : theme::Mix(c.textSecondary, c.textPrimary, state.hover),
                         label, draw::Align::Center);
            draw::FocusRing(dl, box, m.radiusSm, state.focus);

            if (state.pressed && !isCurrent) {
                page = pages[i];
                changed = true;
            }
        }
        x += button + gap;
    }

    x += gap;
    arrow.disabled = page >= pageCount - 1;
    if (IconButton("##next", ImRect(x, y, x + button, y + button), icons::Icon::ChevronRight,
                   arrow)) {
        ++page;
        changed = true;
    }

    ImGui::PopID();
    return changed;
}

}  // namespace rs::ui
