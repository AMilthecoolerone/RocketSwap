#include "ui/components/SegmentedControl.h"

#include <algorithm>
#include <cmath>

#include "ui/components/Tooltip.h"
#include "ui/core/Anim.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

type::Role RoleFor(const SegmentedOptions& options) {
    return options.compact ? type::Role::ButtonSmall : type::Role::Button;
}

float PaddingX(const SegmentedOptions& options) {
    return options.compact ? theme::M().lg : theme::M().xl;
}

}  // namespace

float SegmentedHeight(const SegmentedOptions& options) {
    return options.compact ? theme::M().controlSm : theme::M().controlMd;
}

float SegmentedWidth(const std::vector<std::string>& labels, const SegmentedOptions& options) {
    const float padding = std::max(2.0f, std::round(3.0f * theme::Active().scale()));
    float width = padding * 2.0f;
    for (size_t i = 0; i < labels.size(); ++i) {
        float segment = PaddingX(options) * 2.0f;
        if (options.iconOnly) {
            segment = SegmentedHeight(options) - padding * 2.0f + theme::M().md;
        } else {
            segment += draw::TextSize(RoleFor(options), labels[i].c_str()).x;
            if (i < options.icons.size() && options.icons[i] != icons::Icon::None) {
                segment += theme::M().iconSm + theme::M().sm;
            }
        }
        width += segment;
    }
    return std::round(width);
}

bool SegmentedControl(const char* id, const ImRect& bounds, const std::vector<std::string>& labels,
                      int& selected, const SegmentedOptions& options) {
    if (labels.empty()) {
        return false;
    }
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const ImRect box = Snap(bounds);
    const float rounding = m.radiusMd;
    const float padding = std::max(2.0f, std::round(3.0f * theme::Active().scale()));

    ImDrawList* dl = ImGui::GetWindowDrawList();
    draw::HDivider(dl, box.Min.x, box.Max.x, box.Max.y - 1.0f, c.borderSubtle);

    const ImRect inner = Inset(box, padding);
    const float count = static_cast<float>(labels.size());
    const float segmentWidth = inner.GetWidth() / count;

    ImGui::PushID(id);

    // The indicator slides between segments rather than cutting, which is the
    // one place a little motion genuinely helps comprehension.
    const ImGuiID indicatorId = ImGui::GetID("##indicator");
    const float target = static_cast<float>(std::clamp(selected, 0, static_cast<int>(count) - 1));
    const float animated =
        anim::Value(indicatorId, 10, target, theme::Active().motion().selection);

    const ImRect indicator(std::round(inner.Min.x + segmentWidth * animated), inner.Min.y,
                           std::round(inner.Min.x + segmentWidth * (animated + 1.0f)),
                           inner.Max.y);
    if (!options.disabled) {
        const float half = std::min(segmentWidth * 0.3f, 28.0f * theme::Active().scale());
        draw::Rect(dl, ImRect(indicator.GetCenter().x - half, box.Max.y - 2.0f,
                             indicator.GetCenter().x + half, box.Max.y), c.accent, 0.0f);
    }

    bool changed = false;
    for (int i = 0; i < static_cast<int>(labels.size()); ++i) {
        const ImRect segment(std::round(inner.Min.x + segmentWidth * i), inner.Min.y,
                             std::round(inner.Min.x + segmentWidth * (i + 1)), inner.Max.y);
        ImGui::PushID(i);
        const Interaction state = Interactive("##segment", segment, options.disabled);
        ImGui::PopID();

        const bool isSelected = i == selected;
        const ImU32 content =
            options.disabled ? c.textDisabled
                             : isSelected ? c.textPrimary
                                          : theme::Mix(c.textTertiary, c.textSecondary,
                                                       state.hover);

        const bool hasIcon = i < static_cast<int>(options.icons.size()) &&
                             options.icons[i] != icons::Icon::None;
        if (options.iconOnly && hasIcon) {
            icons::DrawCentered(dl, options.icons[i], segment.GetCenter(), m.iconMd, content);
            if (!labels[i].empty()) {
                Tooltip(state, labels[i].c_str());
            }
        } else {
            ImRect textBox = segment;
            if (hasIcon) {
                const float total =
                    m.iconSm + m.sm + draw::TextSize(RoleFor(options), labels[i].c_str()).x;
                const float startX = std::round(segment.GetCenter().x - total * 0.5f);
                icons::DrawCentered(dl, options.icons[i],
                                    ImVec2(startX + m.iconSm * 0.5f, segment.GetCenter().y),
                                    m.iconSm, content);
                textBox.Min.x = startX + m.iconSm + m.sm;
                draw::TextIn(dl, RoleFor(options), textBox, content, labels[i].c_str(),
                             draw::Align::Left);
            } else {
                draw::TextIn(dl, RoleFor(options), textBox, content, labels[i].c_str(),
                             draw::Align::Center);
            }
        }

        if (state.pressed && i != selected) {
            selected = i;
            changed = true;
        }
        draw::FocusRing(dl, segment, rounding - 1.0f, state.focus);
    }

    ImGui::PopID();
    return changed;
}

}  // namespace rs::ui
