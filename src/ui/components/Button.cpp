#include "ui/components/Button.h"
#include "app/Localization.h"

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
        case ButtonVariant::Primary: {
            const ImU32 base = options.primaryColor != 0 ? options.primaryColor : c.accent;
            const ImU32 over = options.primaryColor != 0
                ? theme::Mix(base, c.textPrimary, 0.12f) : c.accentHover;
            const ImU32 active = options.primaryColor != 0
                ? theme::Mix(base, c.canvas, 0.15f) : c.accentActive;
            out.fill = theme::Mix(theme::Mix(base, over, hover), active, press);
            out.border = 0;
            out.content = options.primaryColor != 0
                ? (theme::RelativeLuminance(base) > 0.45f ? c.canvasDeep : theme::Hex(0xFFFFFF))
                : c.onAccent;
            break;
        }
        case ButtonVariant::Secondary:
            out.fill = theme::Mix(c.surface, c.surfaceHover, std::max(hover, press * 0.6f));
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
    label = app::Tr(label);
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
    label = app::Tr(label);
    const SizeSpec spec = SpecFor(options.size);
    const Interaction state = Interactive(id, Snap(bounds), options.disabled);
    if (!state.visible) {
        return false;
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const Colors colors = ResolveColors(options, state.hover, state.press);

    // Stable geometry; color and focus communicate interaction.
    const ImRect box = state.bounds;

    draw::Rect(dl, box, colors.fill, spec.rounding);
    if ((colors.border & IM_COL32_A_MASK) != 0) {
        draw::RectOutline(dl, box, colors.border, spec.rounding);
    }
    draw::FocusRing(dl, box, spec.rounding, state.focus);

    const int iconCount = (options.leadingIcon != icons::Icon::None) +
                          (options.trailingIcon != icons::Icon::None);
    const bool hasLabel = label != nullptr && *label != '\0';
    const float iconWidth = spec.iconSize * iconCount;
    const float gapWidth = hasLabel ? spec.iconGap * iconCount : 0.0f;
    const float maxLabelWidth = std::max(0.0f, box.GetWidth() - iconWidth - gapWidth -
                                                    spec.paddingX * 2.0f);
    std::string truncated;
    float labelWidth = hasLabel ? draw::TextSize(spec.role, label).x : 0.0f;
    // Allow a pixel for the snapping applied to the button bounds.
    if (labelWidth > maxLabelWidth + 1.0f) {
        truncated = draw::Truncate(spec.role, label, maxLabelWidth);
        label = truncated.c_str();
        labelWidth = draw::TextSize(spec.role, label).x;
    }
    const bool showLabel = labelWidth > 0.0f;
    const float contentWidth = iconWidth + (showLabel ? labelWidth + gapWidth : 0.0f);

    dl->PushClipRect(box.Min, box.Max, true);
    float cursorX = std::round(box.GetCenter().x - contentWidth * 0.5f);
    const float centerY = box.GetCenter().y;

    if (options.leadingIcon != icons::Icon::None) {
        icons::DrawCentered(dl, options.leadingIcon,
                            ImVec2(cursorX + spec.iconSize * 0.5f, centerY), spec.iconSize,
                            colors.content);
        cursorX += spec.iconSize + (showLabel ? spec.iconGap : 0.0f);
    }
    if (showLabel) {
        draw::Text(dl, spec.role, ImVec2(cursorX, draw::TextBaselineY(spec.role, box)),
                   colors.content, label);
        cursorX += labelWidth + (options.trailingIcon != icons::Icon::None ? spec.iconGap : 0.0f);
    }
    if (options.trailingIcon != icons::Icon::None) {
        icons::DrawCentered(dl, options.trailingIcon,
                            ImVec2(cursorX + spec.iconSize * 0.5f, centerY), spec.iconSize,
                            colors.content);
    }
    dl->PopClipRect();

    return state.pressed;
}

}  // namespace rs::ui
