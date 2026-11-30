#include "ui/pages/WheelTrimPage.h"
#include "backend/WheelTrim.h"
#include "ui/components/Panel.h"
#include "ui/components/Button.h"
#include "ui/components/ColorWheel.h"
#include "ui/components/SearchField.h"
#include "ui/components/Slider.h"
#include "ui/components/Toggle.h"
#include "ui/components/Toast.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace rs::ui {
namespace {
bool ParseHex6(std::string value, float rgb[3]) {
    if (!value.empty() && value.front() == '#') value.erase(0, 1);
    if (value.size() != 6 ||
        !std::all_of(value.begin(), value.end(), [](unsigned char ch) { return std::isxdigit(ch) != 0; }))
        return false;
    for (int i = 0; i < 3; ++i)
        rgb[i] = std::stoi(value.substr(i * 2, 2), nullptr, 16) / 255.0f;
    return true;
}
std::string FormatHex6(const float rgb[3]) {
    char out[8];
    std::snprintf(out, sizeof(out), "%02X%02X%02X",
                  std::clamp(static_cast<int>(rgb[0] * 255.0f + 0.5f), 0, 255),
                  std::clamp(static_cast<int>(rgb[1] * 255.0f + 0.5f), 0, 255),
                  std::clamp(static_cast<int>(rgb[2] * 255.0f + 0.5f), 0, 255));
    return out;
}
}  // namespace

void WheelTrimPage::Draw(const ImRect& content, PageContext&) {
    const auto& m = theme::M();
    const auto& c = theme::C();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##wheelTrim", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = MiscToolColumn(content.GetWidth());
    auto config = backend::LoadWheelTrim();
    auto* dl = ImGui::GetWindowDrawList();
    auto save = [&] {
        std::string error;
        if (!backend::SaveWheelTrim(config, error))
            PushToast(ToastTone::Error, "Wheel Trim", error.c_str());
    };

    float color[3]{0.64f, 0.47f, 1.0f};
    ParseHex6(config.color, color);
    if (hexInput_.empty()) hexInput_ = FormatHex6(color);

    const float headerH = std::round(44.f * scale);
    const float pickerH = std::round(138.f * scale);
    const float swatchH = std::round(24.f * scale);
    const float hexRowH = SearchFieldHeight();
    const float speedRowH = std::round(46.f * scale);
    const float bodyContentH = config.rainbow
        ? speedRowH
        : (pickerH + m.md + swatchH + m.md + hexRowH);
    const float panelH = m.lg * 2.f + headerH + m.md + bodyContentH;

    const ImRect panel = TakeTop(area, panelH);
    Surface(panel);
    ImRect body = Inset(panel, m.xl, m.lg);

    // Unified header bar: Enable toggle on left, mode switcher on right
    ImRect header = TakeTop(body, headerH);
    ButtonOptions rainbowBtn;
    rainbowBtn.size = ButtonSize::Small;
    rainbowBtn.variant = config.rainbow ? ButtonVariant::Primary : ButtonVariant::Secondary;
    ButtonOptions solidBtn;
    solidBtn.size = ButtonSize::Small;
    solidBtn.variant = !config.rainbow ? ButtonVariant::Primary : ButtonVariant::Secondary;
    const float solidW = ButtonWidth("Custom color", solidBtn);
    const float rainbowW = ButtonWidth("Rainbow", rainbowBtn);
    const float btnH = ButtonHeight(ButtonSize::Small);
    const ImRect solidBox = RightCenter(header, ImVec2(solidW, btnH));
    const ImRect rainbowBox(solidBox.Min.x - m.xs - rainbowW, solidBox.Min.y,
                            solidBox.Min.x - m.xs, solidBox.Max.y);
    if (Button("##trimRGB", rainbowBox, "Rainbow", rainbowBtn)) {
        config.rainbow = true;
        save();
    }
    if (Button("##trimSolid", solidBox, "Custom color", solidBtn)) {
        config.rainbow = false;
        save();
    }
    header.Max.x = rainbowBox.Min.x - m.lg;

    const ImRect toggleBox = LeftCenter(header, ToggleSize());
    if (Toggle("##trimEnabled", toggleBox, config.enabled)) save();
    draw::TextIn(dl, type::Role::BodyStrong,
                 ImRect(toggleBox.Max.x + m.sm, header.Min.y, header.Max.x, header.Max.y),
                 c.textPrimary, "Enable");

    SkipTop(body, m.sm);
    RowDivider(body, 0.f);
    SkipTop(body, m.sm);

    if (config.rainbow) {
        ImRect row = TakeTop(body, speedRowH);
        const float labelW = std::round(124.f * scale);
        draw::TextIn(dl, type::Role::BodyStrong,
                     ImRect(row.Min.x, row.Min.y, row.Min.x + labelW, row.Max.y),
                     config.enabled ? c.textPrimary : c.textDisabled, "Rainbow speed");
        float speed = std::clamp((30.f - config.period) / 29.f * 100.f, 0.f, 100.f);
        ButtonOptions resetOpt;
        resetOpt.size = ButtonSize::Small;
        resetOpt.variant = ButtonVariant::Ghost;
        resetOpt.disabled = !config.enabled || std::abs(config.period - 6.f) < 0.05f;
        const float resetW = std::max(std::round(66.f * scale), ButtonWidth("Restore", resetOpt));
        const ImRect resetBox = RightCenter(row, ImVec2(resetW, btnH));
        if (Button("##trimSpeedReset", resetBox, "Restore", resetOpt)) {
            config.period = 6.f;
            save();
        }
        SliderOptions options;
        options.min = 0.f; options.max = 100.f; options.step = 1.f;
        options.displayScale = 1.f; options.format = "%.0f%%";
        options.disabled = !config.enabled;
        const ImRect sliderBox(row.Min.x + labelW + m.md,
                               row.GetCenter().y - SliderHeight() * 0.5f,
                               resetBox.Min.x - m.md,
                               row.GetCenter().y + SliderHeight() * 0.5f);
        if (Slider("##trimSpeed", sliderBox, speed, options)) {
            config.period = 30.f - 29.f * (speed / 100.f);
            save();
        }
    } else {
        if (ColorWheel("##trimColor", TakeTop(body, pickerH), color)) {
            config.color = FormatHex6(color);
            hexInput_ = config.color;
            save();
        }
        SkipTop(body, m.md);
        static constexpr unsigned int kTrimSwatches[] = {
            0xFFFFFF, 0x00E5FF, 0x3B82F6, 0x8B5CF6, 0xEC4899,
            0xEF4444, 0xF97316, 0xFACC15, 0x22C55E, 0x111827,
        };
        if (ColorSwatches("##trimSwatches", TakeTop(body, swatchH), color, kTrimSwatches, 10)) {
            config.color = FormatHex6(color);
            hexInput_ = config.color;
            save();
        }
        SkipTop(body, m.md);
        ImRect hexRow = TakeTop(body, hexRowH);
        const float chipSz = std::round(24.f * scale);
        const ImRect chipBox = LeftCenter(hexRow, ImVec2(chipSz, chipSz));
        draw::Rect(dl, chipBox,
                   ImGui::ColorConvertFloat4ToU32(ImVec4(color[0], color[1], color[2], 1.f)),
                   std::round(5.f * scale));
        draw::RectOutline(dl, chipBox, c.borderStrong, std::round(5.f * scale));
        const float hexLabelW = std::round(38.f * scale);
        draw::TextIn(dl, type::Role::Caption,
                     ImRect(chipBox.Max.x + m.md, hexRow.Min.y, chipBox.Max.x + m.md + hexLabelW, hexRow.Max.y),
                     c.textSecondary, "HEX");
        TextFieldOptions hexOpt;
        hexOpt.placeholder = "RRGGBB";
        hexOpt.maxLength = 6;
        const float fieldX = chipBox.Max.x + m.md + hexLabelW;
        const ImRect fieldBox(fieldX, hexRow.Min.y, std::min(fieldX + 148.f * scale, hexRow.Max.x), hexRow.Max.y);
        if (TextField("##trimHex", fieldBox, hexInput_, hexOpt)) {
            float parsed[3]{};
            if (ParseHex6(hexInput_, parsed)) {
                config.color = FormatHex6(parsed);
                save();
            }
        }
    }

    ReserveTo(area.Min.y + PageBottomPadding());
    EndScrollArea();
}
}
