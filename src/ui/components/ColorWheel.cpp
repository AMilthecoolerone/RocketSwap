#include "ui/components/ColorWheel.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "ui/core/Draw.h"
#include "ui/theme/Theme.h"

namespace rs::ui {

bool ColorWheel(const char* id, const ImRect& area, float rgb[3]) {
    constexpr float kPi = 3.14159265358979323846f;
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float h = 0.0f, s = 0.0f, v = 0.0f;
    ImGui::ColorConvertRGBtoHSV(rgb[0], rgb[1], rgb[2], h, s, v);

    const float sliderW = std::round(22.0f * scale);
    const float gap = std::round(18.0f * scale);
    float disc = std::min(area.GetWidth() - sliderW - gap, area.GetHeight());
    disc = std::max(disc, 60.0f * scale);
    const ImVec2 center(area.Min.x + disc * 0.5f, area.Min.y + disc * 0.5f);
    const float radius = disc * 0.5f - std::round(3.0f * scale);

    constexpr int segments = 96;
    const ImVec2 uv = ImGui::GetIO().Fonts->TexUvWhitePixel;
    const ImU32 centerColor = ImColor::HSV(0.0f, 0.0f, 1.0f);
    dl->PrimReserve(segments * 3, segments * 3);
    for (int i = 0; i < segments; ++i) {
        const float a0 = static_cast<float>(i) / segments * 2.0f * kPi;
        const float a1 = static_cast<float>(i + 1) / segments * 2.0f * kPi;
        const ImVec2 p0(center.x + std::cos(a0) * radius, center.y + std::sin(a0) * radius);
        const ImVec2 p1(center.x + std::cos(a1) * radius, center.y + std::sin(a1) * radius);
        dl->PrimVtx(center, uv, centerColor);
        dl->PrimVtx(p0, uv, ImColor::HSV(static_cast<float>(i) / segments, 1.0f, 1.0f));
        dl->PrimVtx(p1, uv, ImColor::HSV(static_cast<float>(i + 1) / segments, 1.0f, 1.0f));
    }
    dl->AddCircle(center, radius, IM_COL32(0, 0, 0, 90), segments, std::round(1.5f * scale));

    const ImVec2 sliderMin(area.Min.x + disc + gap, center.y - radius);
    const ImVec2 sliderMax(sliderMin.x + sliderW, center.y + radius);
    const ImU32 fullColor = ImColor::HSV(h, s, 1.0f);
    dl->AddRectFilledMultiColor(sliderMin, sliderMax, fullColor, fullColor,
                                IM_COL32(0, 0, 0, 255), IM_COL32(0, 0, 0, 255));
    draw::RectOutline(dl, ImRect(sliderMin, sliderMax), IM_COL32(0, 0, 0, 90),
                      std::round(3.0f * scale));

    bool changed = false;
    ImGui::SetCursorScreenPos(area.Min);
    ImGui::InvisibleButton((std::string(id) + "disc").c_str(), ImVec2(disc, disc));
    if (ImGui::IsItemActive()) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const float dx = mouse.x - center.x, dy = mouse.y - center.y;
        float hue = std::atan2(dy, dx) / (2.0f * kPi);
        if (hue < 0.0f) hue += 1.0f;
        const float saturation = std::clamp(std::sqrt(dx * dx + dy * dy) / radius, 0.0f, 1.0f);
        if (hue != h || saturation != s) { h = hue; s = saturation; changed = true; }
    }

    ImGui::SetCursorScreenPos(sliderMin);
    ImGui::InvisibleButton((std::string(id) + "value").c_str(),
                           ImVec2(sliderW, sliderMax.y - sliderMin.y));
    if (ImGui::IsItemActive()) {
        const float brightness = std::clamp(
            1.0f - (ImGui::GetIO().MousePos.y - sliderMin.y) / (sliderMax.y - sliderMin.y),
            0.0f, 1.0f);
        if (brightness != v) { v = brightness; changed = true; }
    }

    const float angle = h * 2.0f * kPi;
    const ImVec2 marker(center.x + std::cos(angle) * s * radius,
                        center.y + std::sin(angle) * s * radius);
    dl->AddCircleFilled(marker, std::round(6.0f * scale), IM_COL32(255, 255, 255, 255));
    dl->AddCircle(marker, std::round(6.0f * scale), IM_COL32(0, 0, 0, 170), 20,
                  std::round(2.0f * scale));
    const float valueY = sliderMin.y + (1.0f - v) * (sliderMax.y - sliderMin.y);
    const ImVec2 valueMin(sliderMin.x - std::round(3.0f * scale), valueY - std::round(2.0f * scale));
    const ImVec2 valueMax(sliderMax.x + std::round(3.0f * scale), valueY + std::round(2.0f * scale));
    dl->AddRectFilled(valueMin, valueMax, IM_COL32(255, 255, 255, 255), std::round(2.0f * scale));
    dl->AddRect(valueMin, valueMax, IM_COL32(0, 0, 0, 170), std::round(2.0f * scale));

    if (changed) ImGui::ColorConvertHSVtoRGB(h, s, v, rgb[0], rgb[1], rgb[2]);
    return changed;
}

}  // namespace rs::ui
