#include "ui/components/ItemCard.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "ui/core/Anim.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

// Fallback tile for items whose artwork has not been extracted: a recessed
// well with the item's initial and its category glyph. Reads as intentional
// rather than as a missing image.
void PaintFallback(ImDrawList* dl, const ImRect& box, const ItemCardData& data, float alpha) {
    const theme::Palette& c = theme::C();
    const float rounding = theme::M().radiusXs;
    draw::Rect(dl, box, theme::WithAlpha(c.surfaceInset, alpha), rounding);
    draw::RectOutline(dl, box, theme::WithAlpha(c.borderSubtle, alpha), rounding);

    const float size = std::min(box.GetWidth(), box.GetHeight());
    icons::DrawCentered(dl, data.fallbackIcon, box.GetCenter(), size * 0.34f,
                        theme::WithAlpha(c.textDisabled, alpha * 0.9f));
}

void PaintPaintDot(ImDrawList* dl, const ImVec2& center, float radius, unsigned int rgb) {
    dl->AddCircleFilled(center, radius + 1.5f, theme::C().surface, 20);
    dl->AddCircleFilled(center, radius, theme::Hex(rgb), 20);
    dl->AddCircle(center, radius, theme::WithAlpha(theme::Hex(0xFFFFFF), 0.22f), 20,
                  theme::M().borderWidth);
}

}  // namespace

float ItemCardHeight(float width) {
    const theme::Metrics& m = theme::M();
    // Full-bleed square artwork plus a caption strip. The artwork is the card's
    // top edge rather than a plate inside it: the source icons already carry an
    // opaque dark background, so nesting them in a well produced a black square
    // floating inside a panel.
    return std::round(width + m.lg * 2.0f + type::LineHeight(type::Role::CardTitle) +
                      type::LineHeight(type::Role::Caption) + m.xxs);
}

ItemCardResult ItemCard(const char* id, const ImRect& bounds, const ItemCardData& data) {
    ItemCardResult result;
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();

    const Interaction state = Interactive(id, Snap(bounds), data.disabled);
    if (!state.visible) {
        return result;
    }
    result.clicked = state.pressed;
    result.doubleClicked = state.doubleClicked;
    result.hovered = state.hovered;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float selected = anim::Value(state.id, 14, data.selected ? 1.0f : 0.0f,
                                       theme::Active().motion().selection);

    const float scale = theme::Active().scale();
    const ImRect box = state.bounds;
    const float rounding = m.radiusMd;
    const float alpha = data.disabled ? 0.45f : 1.0f;

    // Keep the catalogue neutral; rarity lives in the caption's colored dot.
    draw::Rect(dl, box, theme::Mix(c.surface, c.surfaceHover, state.hover * 0.55f), rounding);

    // --- artwork, flush with the card's top edge --------------------------
    const float art = box.GetWidth();
    const ImRect artBox(box.Min.x, box.Min.y, box.Max.x, box.Min.y + art);

    if (data.icon != ImTextureID_Invalid && data.iconSize.x > 0.0f) {
        draw::ImageCover(dl, data.icon, data.iconSize, artBox, rounding,
                         theme::WithAlpha(IM_COL32_WHITE, alpha),
                         ImDrawFlags_RoundCornersTop);
    } else {
        draw::Rect(dl, artBox, theme::WithAlpha(c.surfaceInset, alpha), rounding,
                   ImDrawFlags_RoundCornersTop);
        icons::DrawCentered(dl, data.fallbackIcon, artBox.GetCenter(), art * 0.28f,
                            theme::WithAlpha(c.textDisabled, alpha * 0.9f));
    }
    // Hairline between artwork and caption so the two never blur together on
    // dark art.
    draw::HDivider(dl, box.Min.x, box.Max.x, artBox.Max.y, c.borderSubtle);

    if (data.painted && data.paintRgb != 0) {
        PaintPaintDot(dl, ImVec2(artBox.Max.x - m.lg, artBox.Max.y - m.lg),
                      std::round(6.0f * scale), data.paintRgb);
    }
    if (data.equipped) {
        const float badge = std::round(20.0f * scale);
        const ImVec2 center(artBox.Max.x - m.md - badge * 0.5f, artBox.Min.y + m.md + badge * 0.5f);
        dl->AddCircleFilled(center, badge * 0.5f + 1.5f, c.surface, 24);
        dl->AddCircleFilled(center, badge * 0.5f, c.accent, 24);
        icons::DrawCentered(dl, icons::Icon::Check, center, badge * 0.62f, c.onAccent,
                            std::max(1.4f, 1.9f * scale));
    }

    // --- caption strip ----------------------------------------------------
    const ImRect strip(box.Min.x, artBox.Max.y, box.Max.x, box.Max.y);
    if (selected > 0.02f) {
        draw::Rect(dl, strip, theme::WithAlpha(c.accent, selected * 0.14f), rounding,
                   ImDrawFlags_RoundCornersBottom);
    }

    float y = strip.Min.y + m.lg;
    const ImRect nameBox(box.Min.x + m.lg, y, box.Max.x - m.lg,
                         y + type::LineHeight(type::Role::CardTitle));
    draw::TextIn(dl, type::Role::CardTitle, nameBox,
                 data.disabled ? c.textDisabled : c.textPrimary, data.name, draw::Align::Left,
                 true);
    y += type::LineHeight(type::Role::CardTitle) + m.xxs;

    if (data.subtitle != nullptr && *data.subtitle != '\0') {
        ImRect subBox(box.Min.x + m.lg, y, box.Max.x - m.lg,
                      y + type::LineHeight(type::Role::Caption));
        const float dot = std::round(6.0f * scale);
        dl->AddCircleFilled(ImVec2(subBox.Min.x + dot * 0.5f, subBox.GetCenter().y), dot * 0.5f,
                            theme::WithAlpha(theme::Hex(data.accentRgb), alpha), 12);
        subBox.Min.x += dot + m.sm;
        draw::TextIn(dl, type::Role::Caption, subBox,
                     selected > 0.5f ? c.textSecondary : c.textTertiary, data.subtitle,
                     draw::Align::Left);
    }

    // Outline last so it sits above the artwork's own edge.
    draw::RectOutline(dl, box,
                      theme::Mix(theme::Mix(c.borderSubtle, c.borderStrong, state.hover),
                                 c.accent, selected),
                      rounding, data.selected ? std::max(1.5f, 1.75f * scale) : m.borderWidth);
    draw::FocusRing(dl, box, rounding, state.focus);
    return result;
}

ItemCardResult ItemRow(const char* id, const ImRect& bounds, const ItemCardData& data,
                       const char* trailingText) {
    ItemCardResult result;
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();

    const Interaction state = Interactive(id, Snap(bounds), data.disabled);
    if (!state.visible) {
        return result;
    }
    result.clicked = state.pressed;
    result.doubleClicked = state.doubleClicked;
    result.hovered = state.hovered;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float selected = anim::Value(state.id, 14, data.selected ? 1.0f : 0.0f,
                                       theme::Active().motion().selection);
    const ImRect box = state.bounds;
    const float rounding = m.radiusXs;

    const ImU32 fill = theme::Mix(theme::WithAlpha(c.surfaceHover, state.hover * 0.65f),
                                  theme::WithAlpha(c.textPrimary, 0.09f), selected);
    draw::Rect(dl, box, fill, rounding);
    draw::RectOutline(dl, box, theme::Mix(theme::Mix(c.borderSubtle,
        c.borderStrong, state.hover), theme::WithAlpha(c.textPrimary, 0.78f), selected), rounding,
        data.selected ? std::max(1.5f, 1.75f * theme::Active().scale()) : m.borderWidth);
    draw::FocusRing(dl, box, rounding, state.focus);

    ImRect content = Inset(box, m.lg, 0.0f);
    const float art = box.GetHeight() - m.md * 2.0f;
    const ImRect artBox = LeftCenter(content, ImVec2(art, art));

    if (data.icon != ImTextureID_Invalid && data.iconSize.x > 0.0f) {
        // Rounded and edge-to-edge: the source art is an opaque dark square, so
        // insetting it inside a well would read as a black hole in the row.
        draw::ImageCover(dl, data.icon, data.iconSize, artBox, m.radiusSm, IM_COL32_WHITE);
        draw::RectOutline(dl, artBox, c.borderSubtle, m.radiusSm);
    } else {
        PaintFallback(dl, artBox, data, 1.0f);
    }
    content.Min.x = artBox.Max.x + m.lg;

    if (trailingText != nullptr && *trailingText != '\0') {
        const float width = draw::TextSize(type::Role::Caption, trailingText).x;
        const ImRect trailing = RightCenter(content, ImVec2(width, box.GetHeight()));
        draw::TextIn(dl, type::Role::Caption, trailing, c.textTertiary, trailingText,
                     draw::Align::Right);
        content.Max.x = trailing.Min.x - m.xl;
    }

    const bool hasSubtitle = data.subtitle != nullptr && *data.subtitle != '\0';
    const float titleHeight = type::LineHeight(type::Role::CardTitle);
    const float subHeight = hasSubtitle ? type::LineHeight(type::Role::Caption) : 0.0f;
    float y = std::round(box.GetCenter().y - (titleHeight + subHeight) * 0.5f);

    draw::TextIn(dl, type::Role::CardTitle,
                 ImRect(content.Min.x, y, content.Max.x, y + titleHeight),
                 data.disabled ? c.textDisabled : c.textPrimary, data.name, draw::Align::Left,
                 false);
    if (hasSubtitle) {
        y += titleHeight;
        ImRect subBox(content.Min.x, y, content.Max.x, y + subHeight);
        const float dot = std::round(6.0f * theme::Active().scale());
        dl->AddCircleFilled(ImVec2(subBox.Min.x + dot * 0.5f, subBox.GetCenter().y), dot * 0.5f,
                            theme::Hex(data.accentRgb), 12);
        subBox.Min.x += dot + m.sm;
        draw::TextIn(dl, type::Role::Caption, subBox, c.textTertiary, data.subtitle,
                     draw::Align::Left);
    }

    if (data.painted && data.paintRgb != 0) {
        PaintPaintDot(dl, ImVec2(artBox.Max.x - m.xs, artBox.Max.y - m.xs),
                      std::round(5.0f * theme::Active().scale()), data.paintRgb);
    }
    return result;
}

}  // namespace rs::ui
