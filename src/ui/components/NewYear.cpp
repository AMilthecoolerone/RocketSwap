#include "ui/components/NewYear.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "ui/core/AnimatedBackground.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/theme/Theme.h"

namespace rs::ui {
namespace {

void DrawSkyline(ImDrawList* dl, const ImRect& b, float s, float time) {
    using theme::Hex;
    dl->AddRectFilledMultiColor(b.Min, b.Max, Hex(0x10112C), Hex(0x151339),
                                Hex(0x3E2468), Hex(0x20234C));
    for (int i = 0; i < 95; ++i) {
        const float x = b.Min.x + std::fmod(i * 137.f * s, b.GetWidth());
        const float y = b.Min.y + (i * 43 % 67) * s;
        const float a = 0.32f + 0.22f * std::sin(i + time * 1.6f);
        dl->AddCircleFilled({x, y}, (i % 7 ? 0.65f : 1.2f) * s, Hex(0xFFF0CA, a), 6);
    }
    // Two layers of rooftops, with scattered warm windows and radio masts.
    for (int layer = 0; layer < 2; ++layer) {
        float x = b.Min.x;
        const auto ink = Hex(layer ? 0x0B0B20 : 0x141434);
        for (int i = 0; x < b.Max.x; ++i) {
            const int seed = (i * 47 + layer * 31) % 101;
            const float width = (6 + seed % 13) * s;
            const float y = b.Max.y - (3 + seed % (layer ? 7 : 14)) * s;
            dl->AddRectFilled({x, y}, {x + width, b.Max.y}, ink);
            if (seed % 11 == 0) dl->AddLine({x + 3*s, y}, {x + 3*s, y - 6*s}, ink, s);
            for (int j = 0; j < 3; ++j)
                if ((seed >> j) & 1)
                    dl->AddRectFilled({x + (1 + 2*j)*s, y + 2*s}, {x + (2 + 2*j)*s, y + 3*s},
                                      Hex(0xFFD680, 0.55f));
            x += width;
        }
    }
}

}  // namespace

NewYearAction DrawNewYearBanner(const ImRect& b, NewYear date, bool eventActive, bool playing) {
    using theme::Hex;
    using type::Role;
    const auto& m = theme::M();
    const float s = theme::Active().scale();
    const bool reduced = theme::Active().motion().reduced;
    const float time = reduced ? 0.f : static_cast<float>(ImGui::GetTime());
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(b.Min, b.Max, true);
    DrawSkyline(dl, b, s, time);
    const auto gold = Hex(0xFFDA89);
    const auto white = Hex(0xFFF8ED);
    const float cy = b.GetCenter().y - 4*s;
    ImRect content(b.Min.x + m.lg, cy - 16*s, b.Max.x - m.lg, cy + 16*s);
    NewYearAction result = NewYearAction::None;
    auto button = [&](const char* label, NewYearAction action, bool primary = false) {
        const float w = type::Measure(Role::ButtonSmall, label).x + m.xl;
        const ImRect box = TakeRight(content, w);
        ImGui::SetCursorScreenPos(box.Min);
        ImGui::PushID(static_cast<int>(action));
        if (ImGui::InvisibleButton("##newYear", box.GetSize())) result = action;
        const bool hover = ImGui::IsItemHovered();
        if (hover) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::PopID();
        draw::Panel(dl, box, primary ? (hover ? white : gold) : Hex(hover ? 0x463767 : 0x211D42),
                    primary ? gold : Hex(0x726394), m.radiusMd);
        draw::TextIn(dl, Role::ButtonSmall, box, primary ? Hex(0x211433) : white, label, draw::Align::Center);
        content.Max.x -= m.sm;
    };
    if (!reduced) button(playing ? "Stop show" : "Light the sky", NewYearAction::Fireworks, true);
    if (eventActive) button("Holiday '26", NewYearAction::Event);
    button("Christmas", NewYearAction::Christmas);

    const float room = content.GetWidth() / s;
    if (room >= 380.f) {
        const auto slot = TakeLeft(content, 68*s);
        DrawBurst(dl, slot.GetCenter(), 39*s, gold, 0.44f, 1.f);
        DrawBurst(dl, slot.GetCenter() + ImVec2(20*s, -11*s), 18*s, Hex(0xC2A3FF), 0.55f, 1.f);
        content.Min.x += m.sm;
    }
    char year[48];
    const int t = date.secondsLeft;
    std::snprintf(year, sizeof(year), t ? "%d" : "Happy New Year %d!", date.year);
    auto headline = content;
    if (t) headline = TakeLeft(content, 104*s);
    draw::TextIn(dl, Role::Overline, {headline.Min.x, cy-24*s, headline.Max.x, cy-10*s},
                 gold, t ? "COUNTDOWN TO" : "ROCKETSWAP");
    draw::TextIn(dl, room < 380.f ? Role::Numeric : Role::NumericLarge,
                 {headline.Min.x, cy-12*s, headline.Max.x, cy+25*s}, white, year);
    if (t && content.GetWidth() >= 176*s) {
        const int values[] = {t / 86400, t / 3600 % 24, t / 60 % 60, t % 60};
        constexpr const char* labels[] = {"DAYS", "HRS", "MIN", "SEC"};
        const float cell = std::min(57*s, content.GetWidth()/4);
        for (int i = 0; i < 4; ++i) {
            const auto slot = TakeLeft(content, cell);
            char number[8];
            std::snprintf(number, sizeof(number), "%02d", values[i]);
            draw::TextIn(dl, Role::Numeric, {slot.Min.x, cy-23*s, slot.Max.x, cy+7*s},
                         white, number, draw::Align::Center);
            draw::TextIn(dl, Role::Overline, {slot.Min.x, cy+6*s, slot.Max.x, cy+22*s},
                         gold, labels[i], draw::Align::Center);
            if (i) draw::VDivider(dl, slot.Min.x, cy-12*s, cy+12*s, Hex(0x776293));
        }
    }
    if (!t) content.Min.x += type::Measure(Role::NumericLarge, year).x + m.md;
    if (content.GetWidth() > 130*s) {
        const float x = content.GetCenter().x;
        DrawBurst(dl, {x, cy-4*s}, 56*s, Hex(0xB49AFF), std::fmod(0.45f + time * 0.38f, 1.f), 0.85f);
        DrawBurst(dl, {x+35*s, cy+6*s}, 30*s, gold, std::fmod(0.32f + time * 0.46f, 1.f), 0.9f);
    }
    draw::HDivider(dl, b.Min.x, b.Max.x, b.Max.y-s, Hex(0xFBD588, 0.65f));
    dl->PopClipRect();
    return result;
}

}  // namespace rs::ui
