#include "ui/components/StatusBadge.h"

#include <cmath>

#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

// The status treatment is deliberately box-free: a single colour-coded dot
// carries the state and the label reads as plain text. No fill, no capsule,
// no rounded outline hugging the words — those pills read as clutter when they
// repeat down a page.
ImU32 DotColor(const BadgeOptions& options) {
    const theme::Palette& c = theme::C();
    switch (options.tone) {
        case BadgeTone::Accent: return c.accent;
        case BadgeTone::Success: return c.success;
        case BadgeTone::Warning: return c.warning;
        case BadgeTone::Error: return c.error;
        case BadgeTone::Info: return c.info;
        case BadgeTone::Custom: return theme::Hex(options.rgb);
        case BadgeTone::Neutral:
        default: return c.textTertiary;
    }
}

// A dot always appears for a coloured status tone so the state is never carried
// by the label colour alone; a neutral tone shows one only when asked, so plain
// catalogue labels stay text-only.
bool ShowDot(const BadgeOptions& options) {
    return options.dot || options.tone != BadgeTone::Neutral;
}

float DotSize() {
    return std::max(4.0f, std::round(5.0f * theme::Active().scale()));
}

float DotGap() {
    return theme::M().sm;
}

}  // namespace

float BadgeHeight(const BadgeOptions& options) {
    const float scale = theme::Active().scale();
    return std::round((options.compact ? 18.0f : 22.0f) * scale);
}

float BadgeWidth(const char* label, const BadgeOptions& options) {
    float width = draw::TextSize(type::Role::Badge, label).x;
    if (ShowDot(options)) {
        width += DotSize() + DotGap();
    }
    // Ceil, never round: a half-pixel short would make the label truncate
    // against the very width it was measured from.
    return std::ceil(width);
}

float StatusBadge(const ImVec2& topLeft, const char* label, const BadgeOptions& options) {
    const float width = BadgeWidth(label, options);
    const float height = BadgeHeight(options);
    const ImRect box(std::round(topLeft.x), std::round(topLeft.y), std::round(topLeft.x + width),
                     std::round(topLeft.y + height));
    StatusBadgeIn(box, label, options);
    return width;
}

void StatusBadgeIn(const ImRect& bounds, const char* label, const BadgeOptions& options) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const theme::Palette& c = theme::C();

    ImRect inner = bounds;
    if (ShowDot(options)) {
        const float radius = DotSize() * 0.5f;
        dl->AddCircleFilled(ImVec2(inner.Min.x + radius, bounds.GetCenter().y), radius,
                            DotColor(options), 24);
        inner.Min.x += DotSize() + DotGap();
    }
    draw::TextIn(dl, type::Role::Badge, inner, c.textSecondary, label, draw::Align::Left);
}

}  // namespace rs::ui
