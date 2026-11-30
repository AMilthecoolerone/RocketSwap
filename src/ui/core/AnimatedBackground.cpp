#include "ui/core/AnimatedBackground.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "ui/theme/Theme.h"

namespace rs::ui {
namespace {

float Hash(int seed) {
    unsigned int x = static_cast<unsigned int>(seed) * 747796405u + 2891336453u;
    x = ((x >> ((x >> 28u) + 4u)) ^ x) * 277803737u;
    x = (x >> 22u) ^ x;
    return static_cast<float>(x & 0x00ffffffu) / 16777215.0f;
}

void DrawBase(ImDrawList* dl, const ImRect& bounds, const theme::Palette& c) {
    dl->AddRectFilledMultiColor(bounds.Min, bounds.Max,
        theme::Mix(c.canvas, c.surface, 0.16f),
        theme::Mix(c.canvas, c.accent, 0.035f),
        theme::Mix(c.canvasDeep, c.canvas, 0.92f), c.canvas);
}

void DrawStarfield(ImDrawList* dl, const ImRect& b, float time,
                   const theme::Palette& c, float scale) {
    constexpr int count = 190;
    for (int i = 0; i < count; ++i) {
        const float depth = 0.25f + 0.75f * Hash(i * 13 + 3);
        const float x = std::fmod(Hash(i * 7 + 1) + time * depth * 0.0035f, 1.0f);
        const float y = std::fmod(Hash(i * 11 + 5) + time * depth * 0.0015f, 1.0f);
        const ImVec2 point(b.Min.x + b.GetWidth() * x, b.Min.y + b.GetHeight() * y);
        const float twinkle = 0.65f + 0.35f * std::sin(time * (0.7f + depth) + i * 2.4f);
        const float alpha = (0.20f + depth * 0.32f) * twinkle;
        const ImU32 color = i % 7 == 0 ? c.accent : c.textSecondary;
        if (depth > 0.78f)
            dl->AddLine(ImVec2(point.x - 7.0f * depth * scale, point.y - 2.0f * depth * scale),
                        point, theme::WithAlpha(color, alpha * 0.42f), 1.0f);
        dl->AddCircleFilled(point, (0.55f + 1.0f * depth) * scale,
                            theme::WithAlpha(color, alpha), 8);
    }
}

}  // namespace

const std::vector<std::string>& AnimatedBackgroundNames() {
    static const std::vector<std::string> names{
        "Default", "Constellation", "Starfield"};
    return names;
}

void DrawAnimatedBackground(ImDrawList* dl, const ImRect& bounds, double elapsedSeconds, int style) {
    if (bounds.GetWidth() <= 0.0f || bounds.GetHeight() <= 0.0f) return;
    const theme::Palette& c = theme::C();
    const float scale = theme::Active().scale();
    const float time = theme::Active().motion().reduced ? 0.0f
                                                        : static_cast<float>(elapsedSeconds);
    dl->PushClipRect(bounds.Min, bounds.Max, true);
    if (style <= 0 || style >= kAnimatedBackgroundCount) {
        dl->AddRectFilled(bounds.Min, bounds.Max, c.canvas);
        dl->PopClipRect();
        return;
    }
    DrawBase(dl, bounds, c);
    if (style == 2) { DrawStarfield(dl, bounds, time, c, scale); dl->PopClipRect(); return; }

    constexpr int particles = 58;
    std::array<ImVec2, particles> points{};
    for (int i = 0; i < particles; ++i) {
        const float x = std::fmod(Hash(i * 7 + 1) + time *
            (0.008f + Hash(i * 3 + 8) * 0.006f), 1.0f);
        const float y = std::fmod(Hash(i * 11 + 3) + time *
            (0.003f + Hash(i * 5 + 6) * 0.004f), 1.0f);
        points[i] = ImVec2(bounds.Min.x + bounds.GetWidth() * x,
                           bounds.Min.y + bounds.GetHeight() * y);
    }
    const float link = std::min(bounds.GetWidth(), bounds.GetHeight()) * 0.22f;
    for (int i = 0; i < particles; ++i) {
        for (int j = i + 1; j < particles; ++j) {
            const float dx = points[i].x - points[j].x;
            const float dy = points[i].y - points[j].y;
            const float distance = std::sqrt(dx * dx + dy * dy);
            if (distance < link) {
                dl->AddLine(points[i], points[j],
                    theme::WithAlpha(c.accent, 0.18f * (1.0f - distance / link)), 1.0f);
            }
        }
        const float twinkle = 0.70f + 0.30f *
            std::sin(time * (0.55f + Hash(i + 30)) + i);
        dl->AddCircleFilled(points[i], (1.2f + Hash(i + 45)) * scale,
            theme::WithAlpha(c.textTertiary, 0.43f * twinkle), 8);
    }
    dl->PopClipRect();
}

}  // namespace rs::ui
