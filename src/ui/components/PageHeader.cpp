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

constexpr float kDescriptionWidthFactor = 0.78f;

float TitleRowHeight() {
    return std::max(type::LineHeight(type::Role::PageTitle), ButtonHeight(ButtonSize::Medium));
}

}  // namespace

float PageHeaderHeight(const char* description, float width) {
    description = app::Tr(description);
    const theme::Metrics& m = theme::M();
    float height = TitleRowHeight();
    if (description != nullptr && *description != '\0') {
        height += m.sm + draw::TextWrappedHeight(type::Role::Secondary,
                                                  width * kDescriptionWidthFactor, description);
    }
    return std::ceil(height + m.x4l);
}

int PageHeader(const ImRect& bounds, const char* title, const char* description,
               const std::vector<PageAction>& actions) {
    title = app::Tr(title); description = app::Tr(description);
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float titleHeight = TitleRowHeight();
    const float titleCenterY = bounds.Min.y + titleHeight * 0.5f;
    const float actionHeight = ButtonHeight(ButtonSize::Medium);
    const float actionTop = std::round(titleCenterY - actionHeight * 0.5f);
    std::vector<float> widths;
    widths.reserve(actions.size());
    float fixedWidth = 0.0f;
    float labelWidth = 0.0f;
    for (const PageAction& action : actions) {
        if (action.label != nullptr && *action.label != '\0') {
            ButtonOptions options;
            options.variant = action.variant;
            options.leadingIcon = action.icon;
            const float width = ButtonWidth(action.label, options);
            widths.push_back(width);
            labelWidth += width;
        } else {
            widths.push_back(actionHeight);
            fixedWidth += actionHeight;
        }
        fixedWidth += m.md;
    }
    const float fitting = labelWidth > 0.0f ?
        std::clamp((bounds.GetWidth() * 0.60f - fixedWidth) / labelWidth, 0.0f, 1.0f) : 1.0f;

    int clicked = -1;
    float rightEdge = bounds.Max.x;
    for (int i = static_cast<int>(actions.size()) - 1; i >= 0; --i) {
        const PageAction& action = actions[i];
        const bool iconOnly = action.label == nullptr || *action.label == '\0';
        const float width = iconOnly ? actionHeight : std::max(actionHeight, widths[i] * fitting);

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

    draw::TextIn(dl, type::Role::PageTitle,
                 ImRect(bounds.Min.x, bounds.Min.y, rightEdge, bounds.Min.y + titleHeight),
                 c.textPrimary, title);

    if (description != nullptr && *description != '\0') {
        draw::TextWrapped(dl, type::Role::Secondary,
                          ImVec2(bounds.Min.x, bounds.Min.y + titleHeight + m.sm),
                          bounds.GetWidth() * kDescriptionWidthFactor,
                          c.textSecondary, description);
    }
    draw::HDivider(dl, bounds.Min.x, bounds.Max.x, bounds.Max.y - m.lg, c.borderSubtle);
    return clicked;
}

}  // namespace rs::ui
