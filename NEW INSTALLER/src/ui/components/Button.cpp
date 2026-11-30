#include "ui/components/Button.h"

#include <algorithm>
#include <cmath>

#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

struct SizeSpec {
    float height;
    float paddingX;
    float iconGap;
    float iconSize;
    type::Role role;
    float rounding;
};

SizeSpec SpecFor(ButtonSize size) {
    const theme::Metrics& m = theme::M();
    switch (size) {
        case ButtonSize::Small:
            return {m.controlSm, m.lg - 2.0f, m.sm, m.iconSm, type::Role::ButtonSmall,
                    m.radiusSm};
        case ButtonSize::Large:
            return {m.controlLg, m.xl + 2.0f, m.md, m.iconLg, type::Role::Button, m.radiusMd};
        case ButtonSize::Medium:
        default:
            return {m.controlMd, m.xl - 2.0f, m.sm + 1.0f, m.iconMd, type::Role::Button,
                    m.radiusSm};
    }
}

struct Colors {
    ImU32 fill;
    ImU32 border;
    ImU32 content;
};

Colors ResolveColors(const ButtonOptions& options, float hover, float press) {
    const theme::Palette& c = theme::C();
    Colors out{};

    switch (options.variant) {
        case ButtonVariant::Primary:
            out.fill = theme::Mix(theme::Mix(c.accent, c.accentHover, hover), c.accentActive,
                                  press);
            out.border = 0;
            out.content = c.onAccent;
            break;
        case ButtonVariant::Secondary:
            out.fill = theme::Mix(c.surfaceRaised, c.surfaceHover, std::max(hover, press * 0.6f));
            out.border = theme::Mix(c.border, c.borderStrong, hover * 0.75f);
            out.content = c.textPrimary;
            break;
        case ButtonVariant::Ghost:
            out.fill = theme::WithAlpha(c.surfaceHover, std::max(hover, press));
            out.border = 0;
            out.content = theme::Mix(c.textSecondary, c.textPrimary, hover);
            break;
        case ButtonVariant::Subtle:
            out.fill = theme::Mix(c.accentSubtle, c.accentBorder, hover * 0.55f);
            out.border = theme::Mix(c.accentBorder, c.accent, hover * 0.35f);
            out.content = c.accent;
            break;
        case ButtonVariant::Danger:
            out.fill = theme::Mix(c.errorSubtle, c.error, hover * 0.85f);
            out.border = theme::Mix(c.errorBorder, c.error, hover);
            out.content = theme::Mix(c.error, c.textPrimary, hover);
            break;
    }

    if (options.selected && options.variant != ButtonVariant::Primary) {
        out.fill = theme::Mix(out.fill, c.accentSubtle, 0.85f);
        out.border = theme::Mix(out.border, c.accentBorder, 0.85f);
        out.content = c.accent;
    }

    if (options.disabled) {
        // Disabled controls keep their shape but drop to a flat, low-contrast
        // treatment so they read as inert rather than merely dim.
        out.fill = options.variant == ButtonVariant::Ghost ? 0 : c.surface;
        out.border = options.variant == ButtonVariant::Ghost ? 0 : c.borderSubtle;
        out.content = c.textDisabled;
    }
    return out;
}

}  // namespace

float ButtonHeight(ButtonSize size) {
    return SpecFor(size).height;
}

float ButtonWidth(const char* label, const ButtonOptions& options) {
    const SizeSpec spec = SpecFor(options.size);
    float width = spec.paddingX * 2.0f;
    if (label != nullptr && *label != '\0') {
        width += draw::TextSize(spec.role, label).x;
    }
    if (options.leadingIcon != icons::Icon::None) {
        width += spec.iconSize + (label != nullptr && *label != '\0' ? spec.iconGap : 0.0f);
    }
    if (options.trailingIcon != icons::Icon::None) {
        width += spec.iconSize + (label != nullptr && *label != '\0' ? spec.iconGap : 0.0f);
    }
    return std::max(width, options.minWidth);
}

bool Button(const char* id, const ImRect& bounds, const char* label,
            const ButtonOptions& options) {
    const SizeSpec spec = SpecFor(options.size);
    const Interaction state = Interactive(id, Snap(bounds), options.disabled);
    if (!state.visible) {
        return false;
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const Colors colors = ResolveColors(options, state.hover, state.press);

    // Pressing sinks the surface by a fraction of a pixel rather than scaling
    // it: at these sizes a scale reads as a wobble, an inset reads as a press.
    const float sink = state.press * 0.75f * theme::Active().scale();
    const float lift = state.hover * (1.0f - state.press) * 0.35f * theme::Active().scale();
    ImRect box = Inset(state.bounds, sink);
    box.Min.y -= lift;
    box.Max.y -= lift;

    draw::Rect(dl, box, colors.fill, spec.rounding);
    if ((colors.border & IM_COL32_A_MASK) != 0) {
        draw::RectOutline(dl, box, colors.border, spec.rounding);
    }
    if (state.hover > 0.01f && !options.disabled) {
        draw::HDivider(dl, box.Min.x + spec.rounding, box.Max.x - spec.rounding,
                       box.Min.y + theme::M().borderWidth,
                       theme::WithAlpha(theme::C().textPrimary, state.hover * 0.055f));
    }
    draw::FocusRing(dl, box, spec.rounding, state.focus);

    // Content is laid out as a centred row of [icon] [label] [icon].
    const bool hasLabel = label != nullptr && *label != '\0';
    const float labelWidth = hasLabel ? draw::TextSize(spec.role, label).x : 0.0f;
    float contentWidth = labelWidth;
    if (options.leadingIcon != icons::Icon::None) {
        contentWidth += spec.iconSize + (hasLabel ? spec.iconGap : 0.0f);
    }
    if (options.trailingIcon != icons::Icon::None) {
        contentWidth += spec.iconSize + (hasLabel ? spec.iconGap : 0.0f);
    }

    float cursorX = std::round(box.GetCenter().x - contentWidth * 0.5f);
    const float centerY = box.GetCenter().y;

    if (options.leadingIcon != icons::Icon::None) {
        icons::DrawCentered(dl, options.leadingIcon,
                            ImVec2(cursorX + spec.iconSize * 0.5f, centerY), spec.iconSize,
                            colors.content);
        cursorX += spec.iconSize + (hasLabel ? spec.iconGap : 0.0f);
    }
    if (hasLabel) {
        draw::Text(dl, spec.role, ImVec2(cursorX, draw::TextBaselineY(spec.role, box)),
                   colors.content, label);
        cursorX += labelWidth + (options.trailingIcon != icons::Icon::None ? spec.iconGap : 0.0f);
    }
    if (options.trailingIcon != icons::Icon::None) {
        icons::DrawCentered(dl, options.trailingIcon,
                            ImVec2(cursorX + spec.iconSize * 0.5f, centerY), spec.iconSize,
                            colors.content);
    }

    return state.pressed;
}

}  // namespace rs::ui
