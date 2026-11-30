#include "ui/components/Tabs.h"
#include "app/Localization.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "ui/core/Anim.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

std::string CountLabel(int count) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "%d", count);
    return buffer;
}

}  // namespace

float TabsHeight() {
    return std::round(38.0f * theme::Active().scale());
}

float TabsWidth(const std::vector<TabItem>& tabs) {
    const theme::Metrics& m = theme::M();
    float total = 0.0f;
    for (size_t i = 0; i < tabs.size(); ++i) {
        total += draw::TextSize(type::Role::BodyStrong, app::Tr(tabs[i].label.c_str())).x + m.xl;
        if (tabs[i].count >= 0) {
            total += m.sm + draw::TextSize(type::Role::Caption,
                                           CountLabel(tabs[i].count).c_str())
                                .x +
                     m.lg;
        }
        if (i + 1 < tabs.size()) {
            total += m.md;
        }
    }
    return std::round(total);
}

bool Tabs(const char* id, const ImRect& bounds, const std::vector<TabItem>& tabs, int& selected) {
    if (tabs.empty()) {
        return false;
    }
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImRect box = Snap(bounds);

    const float gap = m.md;
    const float countGap = m.sm;

    std::vector<float> widths(tabs.size());
    float totalWidth = 0.0f;
    for (size_t i = 0; i < tabs.size(); ++i) {
        float width = draw::TextSize(type::Role::BodyStrong, app::Tr(tabs[i].label.c_str())).x + m.xl;
        if (tabs[i].count >= 0) {
            width += countGap + draw::TextSize(type::Role::Caption,
                                               CountLabel(tabs[i].count).c_str())
                                    .x +
                     m.lg;
        }
        widths[i] = std::round(width);
        totalWidth += widths[i];
    }
    const float gaps = gap * static_cast<float>(tabs.size() - 1);
    const float fit = std::clamp((box.GetWidth() - gaps) / totalWidth, 0.0f, 1.0f);
    const float baseline = box.Max.y - m.borderWidth;
    draw::HDivider(dl, box.Min.x, box.Max.x, baseline, c.borderSubtle);

    ImGui::PushID(id);

    float x = box.Min.x;
    bool changed = false;

    for (int i = 0; i < static_cast<int>(tabs.size()); ++i) {
        const float width = widths[i] * fit;
        const ImRect tab(x, box.Min.y, x + width, box.Max.y);

        ImGui::PushID(i);
        const Interaction state = Interactive("##tab", tab);
        ImGui::PopID();

        const bool isSelected = i == selected;
        const ImRect tile = Inset(tab, m.xxs, m.xxs, m.xxs, m.xs);
        draw::Rect(dl, tile, theme::WithAlpha(c.surfaceHover, state.hover), m.radiusSm);
        if (isSelected && width > m.md * 2.0f)
            draw::Rect(dl, ImRect(tab.Min.x + m.md, baseline - m.borderWidth,
                                  tab.Max.x - m.md, box.Max.y), c.accent);
        draw::FocusRing(dl, tile, m.radiusSm, state.focus);

        const ImU32 label =
            isSelected ? c.accent : theme::Mix(c.textSecondary, c.textPrimary, state.hover);

        ImRect labelBox = Inset(tab, m.md, 0.0f);
        if (tabs[i].count >= 0) {
            const std::string count = CountLabel(tabs[i].count);
            const float countWidth =
                draw::TextSize(type::Role::Caption, count.c_str()).x + m.lg;
            if (labelBox.GetWidth() > countWidth + m.xxl) {
                const ImRect chip = RightCenter(labelBox, ImVec2(countWidth, m.iconLg));
                draw::Rect(dl, chip, isSelected ? c.accentSubtle : c.surface, m.radiusXs);
                draw::TextIn(dl, type::Role::Caption, chip, isSelected ? c.accent : c.textTertiary,
                             count.c_str(), draw::Align::Center);
                labelBox.Max.x = chip.Min.x - countGap;
            }
        }
        draw::TextIn(dl, type::Role::BodyStrong, labelBox, label, app::Tr(tabs[i].label.c_str()),
                     draw::Align::Left);

        if (state.pressed && i != selected) {
            selected = i;
            changed = true;
        }
        x += width + gap;
    }

    ImGui::PopID();
    return changed;
}

}  // namespace rs::ui
