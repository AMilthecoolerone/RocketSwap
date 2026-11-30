#include "ui/components/ColorWheel.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "ui/core/Draw.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"

namespace rs::ui {
namespace {

void ShadeVertsHorizontal(ImDrawList* dl, int vtxStart, int vtxEnd,
                          float x0, float x1, ImU32 colLeft, ImU32 colRight) {
    const float span = std::max(1.0f, x1 - x0);
    const int r0 = static_cast<int>((colLeft >> IM_COL32_R_SHIFT) & 0xFF);
    const int g0 = static_cast<int>((colLeft >> IM_COL32_G_SHIFT) & 0xFF);
    const int b0 = static_cast<int>((colLeft >> IM_COL32_B_SHIFT) & 0xFF);
    const int r1 = static_cast<int>((colRight >> IM_COL32_R_SHIFT) & 0xFF);
    const int g1 = static_cast<int>((colRight >> IM_COL32_G_SHIFT) & 0xFF);
    const int b1 = static_cast<int>((colRight >> IM_COL32_B_SHIFT) & 0xFF);
    for (int i = vtxStart; i < vtxEnd; ++i) {
        ImDrawVert& vtx = dl->VtxBuffer[i];
        const float t = std::clamp((vtx.pos.x - x0) / span, 0.0f, 1.0f);
        const int a = static_cast<int>((vtx.col >> IM_COL32_A_SHIFT) & 0xFF);
        const int r = static_cast<int>(r0 + (r1 - r0) * t + 0.5f);
        const int g = static_cast<int>(g0 + (g1 - g0) * t + 0.5f);
        const int b = static_cast<int>(b0 + (b1 - b0) * t + 0.5f);
        vtx.col = IM_COL32(r, g, b, a);
    }
}

void ShadeVertsVerticalBlack(ImDrawList* dl, int vtxStart, int vtxEnd,
                             float y0, float y1) {
    const float span = std::max(1.0f, y1 - y0);
    for (int i = vtxStart; i < vtxEnd; ++i) {
        ImDrawVert& vtx = dl->VtxBuffer[i];
        const float t = std::clamp((vtx.pos.y - y0) / span, 0.0f, 1.0f);
        const int baseA = static_cast<int>((vtx.col >> IM_COL32_A_SHIFT) & 0xFF);
        const int a = static_cast<int>(baseA * t + 0.5f);
        vtx.col = IM_COL32(0, 0, 0, a);
    }
}

}  // namespace

bool ColorWheel(const char* id, const ImRect& area, float rgb[3]) {
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    float h = 0.0f, s = 0.0f, v = 0.0f;
    ImGui::ColorConvertRGBtoHSV(rgb[0], rgb[1], rgb[2], h, s, v);

    // Remember the last chosen hue per widget so dragging to white/black does not snap hue to red.
    ImGuiStorage* storage = ImGui::GetStateStorage();
    const ImGuiID hueKey = ImGui::GetID((std::string(id) + "##hue").c_str());
    const float storedHue = storage->GetFloat(hueKey, -1.0f);
    if (s > 0.002f && v > 0.002f) {
        storage->SetFloat(hueKey, h);
    } else if (storedHue >= 0.0f) {
        h = storedHue;
    }

    const float hueH = std::round(14.0f * scale);
    const float gap = std::round(10.0f * scale);
    const float left = std::floor(area.Min.x);
    const float right = std::floor(area.Max.x);
    const float top = std::floor(area.Min.y);
    const float svHeight = std::max(std::round(64.0f * scale), std::floor(area.GetHeight() - hueH - gap));
    const ImRect svRect(left, top, right, top + svHeight);
    const ImRect hueRect(left, svRect.Max.y + gap, right, svRect.Max.y + gap + hueH);
    const float radius = std::round(6.0f * scale);
    const float hueRadius = hueH * 0.5f;

    // 1. Saturation x Brightness gradient canvas using AA rounded-rect vertex shading
    //    so corners never bleed or look blurry outside the border.
    const ImU32 pureHue = ImColor::HSV(h, 1.0f, 1.0f);
    const ImU32 white = IM_COL32(255, 255, 255, 255);

    const int svPass1 = dl->VtxBuffer.Size;
    dl->AddRectFilled(svRect.Min, svRect.Max, white, radius, ImDrawFlags_RoundCornersAll);
    ShadeVertsHorizontal(dl, svPass1, dl->VtxBuffer.Size, svRect.Min.x, svRect.Max.x, white, pureHue);

    const int svPass2 = dl->VtxBuffer.Size;
    dl->AddRectFilled(svRect.Min, svRect.Max, white, radius, ImDrawFlags_RoundCornersAll);
    ShadeVertsVerticalBlack(dl, svPass2, dl->VtxBuffer.Size, svRect.Min.y, svRect.Max.y);

    draw::RectOutline(dl, svRect, IM_COL32(255, 255, 255, 34), radius, 1.0f);

    // 2. Smooth 6-stop horizontal Hue pill bar with rounded end caps and zero corner bleed.
    static constexpr ImU32 kHueStops[7] = {
        IM_COL32(255, 48, 48, 255),
        IM_COL32(255, 232, 48, 255),
        IM_COL32(48, 235, 96, 255),
        IM_COL32(48, 224, 255, 255),
        IM_COL32(72, 96, 255, 255),
        IM_COL32(236, 56, 255, 255),
        IM_COL32(255, 48, 48, 255),
    };
    const float hueW = hueRect.GetWidth();
    for (int i = 0; i < 6; ++i) {
        const float x0 = (i == 0) ? hueRect.Min.x : std::round(hueRect.Min.x + hueW * static_cast<float>(i) / 6.0f);
        const float x1 = (i == 5) ? hueRect.Max.x : std::round(hueRect.Min.x + hueW * static_cast<float>(i + 1) / 6.0f);
        const ImDrawFlags corners = (i == 0) ? ImDrawFlags_RoundCornersLeft
                                  : (i == 5) ? ImDrawFlags_RoundCornersRight
                                             : ImDrawFlags_RoundCornersNone;
        const float segR = (i == 0 || i == 5) ? hueRadius : 0.0f;
        const int vStart = dl->VtxBuffer.Size;
        dl->AddRectFilled(ImVec2(x0, hueRect.Min.y), ImVec2(x1, hueRect.Max.y), white, segR, corners);
        ShadeVertsHorizontal(dl, vStart, dl->VtxBuffer.Size, x0, x1, kHueStops[i], kHueStops[i + 1]);
    }
    draw::RectOutline(dl, hueRect, IM_COL32(255, 255, 255, 38), hueRadius, 1.0f);

    // 3. Pointer interaction.
    bool changed = false;
    ImGui::SetCursorScreenPos(svRect.Min);
    ImGui::InvisibleButton((std::string(id) + "sv").c_str(), svRect.GetSize());
    if (ImGui::IsItemActive()) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const float ns = std::clamp((mouse.x - svRect.Min.x) / std::max(1.0f, svRect.GetWidth()), 0.0f, 1.0f);
        const float nv = std::clamp(1.0f - (mouse.y - svRect.Min.y) / std::max(1.0f, svRect.GetHeight()), 0.0f, 1.0f);
        if (std::abs(ns - s) > 1e-4f || std::abs(nv - v) > 1e-4f) {
            s = ns;
            v = nv;
            changed = true;
        }
    }

    ImGui::SetCursorScreenPos(hueRect.Min);
    ImGui::InvisibleButton((std::string(id) + "hue").c_str(), hueRect.GetSize());
    if (ImGui::IsItemActive()) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const float nh = std::clamp((mouse.x - hueRect.Min.x) / std::max(1.0f, hueRect.GetWidth()), 0.0f, 0.9999f);
        if (std::abs(nh - h) > 1e-4f) {
            h = nh;
            storage->SetFloat(hueKey, h);
            if (s < 0.01f) s = 0.85f;
            if (v < 0.05f) v = 1.0f;
            changed = true;
        }
    }

    if (changed) {
        ImGui::ColorConvertHSVtoRGB(h, s, v, rgb[0], rgb[1], rgb[2]);
    }

    // 4. Crisp pixel-snapped markers.
    const float dotR = std::round(6.0f * scale);
    const ImVec2 svMarker(std::round(svRect.Min.x + s * svRect.GetWidth()),
                          std::round(svRect.Min.y + (1.0f - v) * svRect.GetHeight()));
    dl->AddCircleFilled(svMarker, dotR + std::round(1.0f * scale), IM_COL32(0, 0, 0, 140), 28);
    dl->AddCircleFilled(svMarker, dotR, ImGui::ColorConvertFloat4ToU32(ImVec4(rgb[0], rgb[1], rgb[2], 1.0f)), 28);
    dl->AddCircle(svMarker, dotR, IM_COL32(255, 255, 255, 250), 28, std::max(1.5f, std::round(2.0f * scale)));

    const float thumbR = std::round(hueH * 0.5f + 1.0f * scale);
    const float hueX = std::clamp(std::round(hueRect.Min.x + h * hueRect.GetWidth()),
                                  hueRect.Min.x + thumbR, hueRect.Max.x - thumbR);
    const ImVec2 hueCenter(hueX, std::round(hueRect.GetCenter().y));
    dl->AddCircleFilled(hueCenter, thumbR + 1.0f, IM_COL32(0, 0, 0, 140), 24);
    dl->AddCircleFilled(hueCenter, thumbR, IM_COL32(255, 255, 255, 255), 24);
    dl->AddCircleFilled(hueCenter, std::max(2.0f, thumbR - std::round(2.0f * scale)), pureHue, 24);

    return changed;
}

bool ColorSwatches(const char* id, const ImRect& area, float rgb[3],
                   const unsigned int* swatches, int count) {
    if (count <= 0) return false;
    const float scale = theme::Active().scale();
    const auto& c = theme::C();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float gap = std::round(6.0f * scale);
    const float left = std::floor(area.Min.x);
    const float right = std::floor(area.Max.x);
    const float top = std::floor(area.Min.y);
    const float cellH = std::floor(area.GetHeight());
    const float cellW = (right - left - gap * static_cast<float>(count - 1)) / static_cast<float>(count);
    const float rounding = std::round(5.0f * scale);
    const int curR = std::clamp(static_cast<int>(rgb[0] * 255.0f + 0.5f), 0, 255);
    const int curG = std::clamp(static_cast<int>(rgb[1] * 255.0f + 0.5f), 0, 255);
    const int curB = std::clamp(static_cast<int>(rgb[2] * 255.0f + 0.5f), 0, 255);

    bool changed = false;
    ImGui::PushID(id);
    for (int i = 0; i < count; ++i) {
        const unsigned int hex = swatches[i];
        const int sr = static_cast<int>((hex >> 16) & 255);
        const int sg = static_cast<int>((hex >> 8) & 255);
        const int sb = static_cast<int>(hex & 255);
        const float x0 = std::round(left + static_cast<float>(i) * (cellW + gap));
        const float x1 = (i == count - 1) ? right : std::round(x0 + cellW);
        const ImRect box(x0, top, x1, top + cellH);

        ImGui::PushID(i);
        const auto hit = Interactive("##swatch", box);
        ImGui::PopID();

        dl->AddRectFilled(box.Min, box.Max, IM_COL32(sr, sg, sb, 255), rounding, ImDrawFlags_RoundCornersAll);
        const bool active = std::abs(sr - curR) <= 2 && std::abs(sg - curG) <= 2 && std::abs(sb - curB) <= 2;
        if (active) {
            draw::RectOutline(dl, box, c.textPrimary, rounding, std::max(2.0f, std::round(2.0f * scale)));
            draw::RectOutline(dl, ImRect(box.Min.x + 2.0f, box.Min.y + 2.0f, box.Max.x - 2.0f, box.Max.y - 2.0f),
                              IM_COL32(0, 0, 0, 140), std::max(1.0f, rounding - 2.0f), 1.0f);
        } else if (hit.hovered) {
            draw::RectOutline(dl, box, theme::WithAlpha(c.textPrimary, 0.80f), rounding, 1.5f);
        } else {
            draw::RectOutline(dl, box, IM_COL32(255, 255, 255, 36), rounding, 1.0f);
        }
        if (hit.pressed) {
            rgb[0] = sr / 255.0f;
            rgb[1] = sg / 255.0f;
            rgb[2] = sb / 255.0f;
            changed = true;
        }
    }
    ImGui::PopID();
    return changed;
}

}  // namespace rs::ui
