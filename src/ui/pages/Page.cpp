#include "ui/pages/Page.h"

#include <cmath>

#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/theme/Icons.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {

platform::Texture PageContext::Image(const std::string& relativePath) const {
    if (textures == nullptr || relativePath.empty()) {
        return {};
    }
    return textures->Get(assetsDir + "/" + relativePath);
}

ImRect PageContentRect(const ImRect& content, float maxWidth) {
    const theme::Metrics& m = theme::M();
    if (maxWidth <= 0.0f) {
        maxWidth = m.pageMaxWidth;
    }
    ImRect inner = Inset(content, m.pagePadX, m.pagePadY, m.pagePadX, 0.0f);
    // Wide monitors get a readable measure rather than a stretched line length.
    if (inner.GetWidth() > maxWidth) {
        const float excess = inner.GetWidth() - maxWidth;
        inner.Min.x += std::round(excess * 0.5f);
        inner.Max.x -= std::round(excess * 0.5f);
    }
    return inner;
}

ImRect PageColumn(float availableWidth, float maxWidth) {
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImRect full(origin.x, origin.y, origin.x + availableWidth, origin.y + 1.0e5f);
    return PageContentRect(full, maxWidth);
}

ImRect MiscToolColumn(float availableWidth) {
    ImRect area = PageColumn(availableWidth);
    area.Min.y += theme::M().xl - theme::M().pagePadY;
    return area;
}

float PageBottomPadding() {
    return theme::M().x5l;
}

void StatBlock(const ImRect& bounds, const char* label, const char* value, const char* detail,
               int trend) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();

    float y = bounds.Min.y;
    draw::Text(dl, type::Role::Overline, ImVec2(bounds.Min.x, y), c.textTertiary, label);
    y += type::LineHeight(type::Role::Overline) + m.sm;

    draw::Text(dl, type::Role::Numeric, ImVec2(bounds.Min.x, y), c.textPrimary, value);
    const float valueWidth = draw::TextSize(type::Role::Numeric, value).x;

    if (detail != nullptr && *detail != '\0') {
        const ImU32 tint = trend > 0 ? c.success : trend < 0 ? c.error : c.textTertiary;
        float x = bounds.Min.x + valueWidth + m.md;
        if (trend != 0) {
            icons::DrawCentered(
                dl, trend > 0 ? icons::Icon::ArrowUpRight : icons::Icon::ArrowDownRight,
                ImVec2(x + m.iconSm * 0.5f,
                       y + type::LineHeight(type::Role::Numeric) * 0.5f - 1.0f),
                m.iconSm, tint);
            x += m.iconSm + m.xxs;
        }
        draw::Text(dl, type::Role::Label,
                   ImVec2(x, y + type::LineHeight(type::Role::Numeric) * 0.5f -
                                 type::LineHeight(type::Role::Label) * 0.5f - 1.0f),
                   tint, detail);
    }
}

}  // namespace rs::ui
