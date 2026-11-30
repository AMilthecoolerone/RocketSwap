#include "ui/components/PageHeader.h"
#include "app/Localization.h"

#include <algorithm>
#include <cmath>

#include "ui/components/IconButton.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

// Actions sit on the title's optical centre line, not the block centre, so a
// two-line header keeps its buttons aligned with the title.
constexpr float kDescriptionWidthFactor = 0.62f;

}  // namespace

float PageHeaderHeight(const char* description, float width) {
    description = app::Tr(description);
    const theme::Metrics& m = theme::M();
    float height = type::LineHeight(type::Role::PageTitle);
    if (description != nullptr && *description != '\0') {
        height += m.sm + draw::TextWrappedHeight(type::Role::Secondary,
                                                  width * kDescriptionWidthFactor, description);
    }
    return std::round(std::max(height, ButtonHeight(ButtonSize::Medium)) + m.x4l);
}

int PageHeader(const ImRect& bounds, const char* title, const char* description,
               const std::vector<PageAction>& actions) {
    title = app::Tr(title); description = app::Tr(description);
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float dividerY = bounds.Max.y - m.lg;
    draw::HDivider(dl, bounds.Min.x, bounds.Max.x, dividerY, c.borderSubtle);

    const float titleHeight = type::LineHeight(type::Role::PageTitle);
    const float titleCenterY = bounds.Min.y + titleHeight * 0.5f;

    // --- actions, laid out right to left ---------------------------------
    int clicked = -1;
    float rightEdge = bounds.Max.x;
    const float actionHeight = ButtonHeight(ButtonSize::Medium);
    const float actionTop = std::round(titleCenterY - actionHeight * 0.5f);

    for (int i = static_cast<int>(actions.size()) - 1; i >= 0; --i) {
        const PageAction& action = actions[i];
        const bool iconOnly = action.label == nullptr || *action.label == '\0';

        float width;
        if (iconOnly) {
            width = actionHeight;
        } else {
            ButtonOptions options;
            options.variant = action.variant;
            options.leadingIcon = action.icon;
            width = ButtonWidth(action.label, options);
        }

        const ImRect box(std::round(rightEdge - width), actionTop, std::round(rightEdge),
                         actionTop + actionHeight);

        if (iconOnly) {
            IconButtonOptions options;
            options.variant = action.variant;
            options.disabled = action.disabled;
            options.tooltip = action.tooltip;
            if (IconButton(action.id, box, action.icon, options)) {
                clicked = i;
            }
        } else {
            ButtonOptions options;
            options.variant = action.variant;
            options.leadingIcon = action.icon;
            options.disabled = action.disabled;
            if (Button(action.id, box, action.label, options)) {
                clicked = i;
            }
        }
        rightEdge = box.Min.x - m.md;
    }

    // --- title block ------------------------------------------------------
    const float textLimit = std::max(120.0f, rightEdge - bounds.Min.x - m.x3l);

    draw::Text(dl, type::Role::PageTitle, ImVec2(bounds.Min.x, bounds.Min.y), c.textPrimary,
               draw::Truncate(type::Role::PageTitle, title, textLimit).c_str());

    if (description != nullptr && *description != '\0') {
        const float width = std::min(textLimit, bounds.GetWidth() * kDescriptionWidthFactor);
        draw::TextWrapped(dl, type::Role::Secondary,
                          ImVec2(bounds.Min.x, bounds.Min.y + titleHeight + m.sm), width,
                          c.textSecondary, description);
    }
    return clicked;
}

}  // namespace rs::ui
