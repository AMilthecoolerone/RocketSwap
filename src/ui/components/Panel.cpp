#include "ui/components/Panel.h"
#include "app/Localization.h"

#include <algorithm>
#include <cmath>

#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {

void Surface(const ImRect& bounds, SurfaceLevel level, float rounding) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const theme::Palette& c = theme::C();
    if (rounding < 0.0f) {
        rounding = theme::M().radiusLg;
    }
    switch (level) {
        case SurfaceLevel::Flat:
            draw::RectOutline(dl, bounds, c.borderSubtle, rounding);
            break;
        case SurfaceLevel::Inset:
            draw::Panel(dl, bounds, c.surfaceInset, c.borderSubtle, rounding);
            break;
        case SurfaceLevel::Raised:
        default:
            draw::Panel(dl, bounds, c.surface, c.borderSubtle, rounding);
            break;
    }
}

float SectionHeadingHeight(const char* title, const char* description, float width,
                           const char* overline) {
    const theme::Metrics& m = theme::M();
    title = app::Tr(title); description = app::Tr(description); overline = app::Tr(overline);
    float height = 0.0f;
    if (overline != nullptr && *overline != '\0') {
        height += type::LineHeight(type::Role::Overline) + m.xs;
    }
    if (title != nullptr && *title != '\0') {
        height += type::LineHeight(type::Role::SectionTitle);
    }
    if (description != nullptr && *description != '\0') {
        height += m.xxs + draw::TextWrappedHeight(type::Role::Secondary, width, description);
    }
    return std::round(height);
}

void SectionHeading(const ImRect& bounds, const char* title, const char* description,
                    const char* overline) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();

    title = app::Tr(title); description = app::Tr(description); overline = app::Tr(overline);
    float y = bounds.Min.y;
    if (overline != nullptr && *overline != '\0') {
        draw::Text(dl, type::Role::Overline, ImVec2(bounds.Min.x, y), c.textTertiary, overline);
        y += type::LineHeight(type::Role::Overline) + m.xs;
    }
    if (title != nullptr && *title != '\0') {
        draw::Text(dl, type::Role::SectionTitle, ImVec2(bounds.Min.x, y), c.textPrimary, title);
        y += type::LineHeight(type::Role::SectionTitle);
    }
    if (description != nullptr && *description != '\0') {
        y += m.xxs;
        draw::TextWrapped(dl, type::Role::Secondary, ImVec2(bounds.Min.x, y), bounds.GetWidth(),
                          c.textSecondary, description);
    }
}

float ListRowHeight(const char* description, float textWidth) {
    const theme::Metrics& m = theme::M();
    if (description == nullptr || *description == '\0') {
        return m.rowHeight;
    }
    const float body = type::LineHeight(type::Role::BodyStrong) +
                       draw::TextWrappedHeight(type::Role::Secondary, textWidth, description);
    return std::max(m.rowHeight, std::round(body + m.lg * 2.0f));
}

ImRect ListRow(const ImRect& bounds, const char* title, const char* description,
               float controlWidth, bool disabled, float controlHeight) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();

    const ImRect padded = Inset(bounds, m.xl, 0.0f);
    // Controls keep their own height and sit centred in the row. Toggles and
    // sliders re-centre themselves inside whatever they are given, so the
    // default suits every control in the library.
    if (controlHeight <= 0.0f) {
        controlHeight = m.controlMd;
    }
    const ImRect control =
        RightCenter(padded, ImVec2(controlWidth, std::min(controlHeight, bounds.GetHeight())));

    const float textRight = controlWidth > 0.0f ? control.Min.x - m.x3l : padded.Max.x;
    const float textWidth = std::max(40.0f, textRight - padded.Min.x);

    const bool hasDescription = description != nullptr && *description != '\0';
    const float titleHeight = type::LineHeight(type::Role::BodyStrong);
    const float descriptionHeight =
        hasDescription ? draw::TextWrappedHeight(type::Role::Secondary, textWidth, description)
                       : 0.0f;
    const float blockHeight = titleHeight + (hasDescription ? m.xxs + descriptionHeight : 0.0f);

    float y = std::round(bounds.GetCenter().y - blockHeight * 0.5f);
    draw::Text(dl, type::Role::BodyStrong, ImVec2(padded.Min.x, y),
               disabled ? c.textDisabled : c.textPrimary, title);
    if (hasDescription) {
        y += titleHeight + m.xxs;
        draw::TextWrapped(dl, type::Role::Secondary, ImVec2(padded.Min.x, y), textWidth,
                          disabled ? c.textDisabled : c.textSecondary, description);
    }

    return control;
}

void RowDivider(const ImRect& bounds, float insetX) {
    draw::HDivider(ImGui::GetWindowDrawList(), bounds.Min.x + insetX, bounds.Max.x - insetX,
                   bounds.Min.y, theme::C().borderSubtle);
}

void KeyValue(const ImRect& bounds, const char* key, const char* value, float keyWidth) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const theme::Palette& c = theme::C();
    if (keyWidth <= 0.0f) {
        keyWidth = std::round(bounds.GetWidth() * 0.42f);
    }
    ImRect left = bounds;
    ImRect right = bounds;
    left.Max.x = bounds.Min.x + keyWidth;
    right.Min.x = bounds.Min.x + keyWidth + theme::M().lg;

    draw::TextIn(dl, type::Role::Secondary, left, c.textSecondary, key, draw::Align::Left);
    draw::TextIn(dl, type::Role::BodyStrong, right, c.textPrimary, value, draw::Align::Right);
}

}  // namespace rs::ui
