#include "ui/components/IconButton.h"

#include <algorithm>

#include "ui/components/Tooltip.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"

namespace rs::ui {
namespace {

float GlyphSize(ButtonSize size) {
    const theme::Metrics& m = theme::M();
    switch (size) {
        case ButtonSize::Small: return m.iconSm;
        case ButtonSize::Large: return m.iconLg + 2.0f;
        case ButtonSize::Medium:
        default: return m.iconMd;
    }
}

}  // namespace

float IconButtonSize(ButtonSize size) {
    return ButtonHeight(size);
}

bool IconButton(const char* id, const ImRect& bounds, icons::Icon icon,
                const IconButtonOptions& options) {
    const Interaction state = Interactive(id, Snap(bounds), options.disabled);
    if (!state.visible) {
        return false;
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const theme::Palette& c = theme::C();
    const float rounding =
        options.circular ? state.bounds.GetWidth() * 0.5f : theme::M().radiusSm;

    ImU32 fill = 0;
    ImU32 border = 0;
    ImU32 glyph = c.textSecondary;

    switch (options.variant) {
        case ButtonVariant::Ghost:
            fill = theme::WithAlpha(c.surfaceHover, std::max(state.hover, state.press * 1.2f));
            glyph = theme::Mix(c.textSecondary, c.textPrimary, state.hover);
            break;
        case ButtonVariant::Secondary:
            fill = theme::Mix(c.surfaceRaised, c.surfaceHover, state.hover);
            border = theme::Mix(c.border, c.borderStrong, state.hover);
            glyph = theme::Mix(c.textSecondary, c.textPrimary, state.hover);
            break;
        case ButtonVariant::Subtle:
            fill = theme::Mix(c.accentSubtle, c.accentBorder, state.hover * 0.5f);
            border = c.accentBorder;
            glyph = c.accent;
            break;
        case ButtonVariant::Danger:
            fill = theme::WithAlpha(c.errorSubtle, std::max(0.001f, state.hover));
            glyph = theme::Mix(c.textSecondary, c.error, std::max(0.35f, state.hover));
            break;
        case ButtonVariant::Primary:
            fill = theme::Mix(theme::Mix(c.accent, c.accentHover, state.hover), c.accentActive,
                              state.press);
            glyph = c.onAccent;
            break;
    }

    if (options.selected) {
        fill = theme::Mix(fill, c.accentSubtle, 0.9f);
        border = theme::Mix(border, c.accentBorder, 0.9f);
        glyph = c.accent;
    }
    if (options.disabled) {
        fill = 0;
        border = options.variant == ButtonVariant::Secondary ? c.borderSubtle : 0;
        glyph = c.textDisabled;
    }

    draw::Rect(dl, state.bounds, fill, rounding);
    if ((border & IM_COL32_A_MASK) != 0) {
        draw::RectOutline(dl, state.bounds, border, rounding);
    }
    draw::FocusRing(dl, state.bounds, rounding, state.focus);

    icons::DrawCentered(dl, icon, state.bounds.GetCenter(), GlyphSize(options.size), glyph);

    if (options.tooltip != nullptr && !options.disabled) {
        Tooltip(state, options.tooltip);
    }
    return state.pressed;
}

}  // namespace rs::ui
