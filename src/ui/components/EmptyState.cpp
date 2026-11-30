#include "ui/components/EmptyState.h"

#include <algorithm>
#include <cmath>

#include "ui/components/Button.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {

bool EmptyState(const char* id, const ImRect& bounds, const EmptyStateOptions& options) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float textWidth = std::min(bounds.GetWidth() - m.x4l, std::round(360.0f * scale));
    const float badge = options.compact ? std::round(40.0f * scale) : std::round(52.0f * scale);

    const bool hasDescription = options.description != nullptr && *options.description != '\0';
    const bool hasAction = options.actionLabel != nullptr && *options.actionLabel != '\0';
    const bool hasIcon = options.icon != icons::Icon::None;

    const float descriptionHeight =
        hasDescription ? draw::TextWrappedHeight(type::Role::Secondary, textWidth,
                                                 options.description)
                       : 0.0f;

    float total = type::LineHeight(type::Role::SectionTitle);
    if (hasIcon) {
        total += badge + m.xl;
    }
    if (hasDescription) {
        total += m.xs + descriptionHeight;
    }
    if (hasAction) {
        total += m.xl + ButtonHeight(ButtonSize::Medium);
    }

    float y = std::round(bounds.GetCenter().y - total * 0.5f);
    const float centerX = std::round(bounds.GetCenter().x);

    if (hasIcon) {
        // A recessed circle rather than a big illustration: it signals
        // "nothing here" without becoming the loudest thing on the page.
        const ImVec2 badgeCenter(centerX, y + badge * 0.5f);
        const ImRect badgeBox(centerX - badge * 0.5f, y, centerX + badge * 0.5f, y + badge);
        draw::Panel(dl, badgeBox, c.accentSubtle, c.accentBorder, m.radiusLg);
        icons::DrawCentered(dl, options.icon, badgeCenter, badge * 0.44f, c.accent);
        y += badge + m.xl;
    }

    const ImRect titleBox(bounds.Min.x, y, bounds.Max.x,
                          y + type::LineHeight(type::Role::SectionTitle));
    draw::TextIn(dl, type::Role::SectionTitle, titleBox, c.textPrimary, options.title,
                 draw::Align::Center, false);
    y += type::LineHeight(type::Role::SectionTitle);

    if (hasDescription) {
        y += m.xs;
        const ImRect descriptionBox(std::round(centerX - textWidth * 0.5f), y,
                                    std::round(centerX + textWidth * 0.5f),
                                    y + descriptionHeight);
        if (descriptionHeight <= type::LineHeight(type::Role::Secondary) + 1.0f) {
            draw::TextIn(dl, type::Role::Secondary, descriptionBox, c.textSecondary,
                         options.description, draw::Align::Center, false);
        } else {
            draw::TextWrapped(dl, type::Role::Secondary, descriptionBox.Min, textWidth,
                              c.textSecondary, options.description);
        }
        y += descriptionHeight;
    }

    if (hasAction) {
        y += m.xl;
        ButtonOptions button;
        button.variant = ButtonVariant::Primary;
        const float width = ButtonWidth(options.actionLabel, button);
        const ImRect box(std::round(centerX - width * 0.5f), y,
                         std::round(centerX + width * 0.5f), y + ButtonHeight(button.size));
        return Button(id, box, options.actionLabel, button);
    }
    return false;
}

}  // namespace rs::ui
