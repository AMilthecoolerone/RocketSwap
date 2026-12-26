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
        theme::Mix(c.canvas, c.surfaceRaised, 0.10f),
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

void DrawSnow(ImDrawList* dl, const ImRect& bounds, double time, float scale) {
    const float width = bounds.GetWidth();
    const float height = bounds.GetHeight();
    const float margin = 12.0f * scale;
    const float travel = height + margin * 2.0f;
    constexpr int count = 96;
    for (int i = 0; i < count; ++i) {
        const float depth = Hash(i * 11 + 97);
        const float speed = (34.0f + depth * 44.0f) * scale;
        const float x = Hash(i * 17 + 7) * width +
            static_cast<float>(std::sin(time * 0.58 + i * 1.2)) * (5.0f + depth * 13.0f) * scale;
        const float y = static_cast<float>(std::fmod(time * speed + Hash(i * 13 + 31) * travel, travel));
        const ImVec2 center(bounds.Min.x + x, bounds.Min.y + y - margin);
        const ImU32 color = theme::Hex(0xEDF4FF, 0.20f + depth * 0.36f);
        if (i % 4 == 0) {
            DrawSnowflake(dl, center, (2.8f + depth * 3.2f) * scale, color);
        } else {
            dl->AddCircleFilled(center, (0.60f + depth * 1.10f) * scale, color, 8);
        }
    }
}

}  // namespace

// One cycle includes a rising rocket, ignition, and falling embers.
void DrawFirework(ImDrawList* dl, ImVec2 center, float launchY, float radius,
                  ImU32 color, float phase, float opacity) {
    constexpr float ascent = 0.25f;
    if (phase < ascent) {
        const float u = 1.f - phase / ascent;
        const float scale = theme::Active().scale();
        const ImVec2 start(radius * 0.22f, launchY - center.y);
        const ImVec2 head = center + start * (u * u);
        for (int j = 1; j <= 8; ++j) {
            const float trail = u + j * 0.025f;
            const float prev = trail - 0.025f;
            dl->AddLine(center + start * (prev * prev), center + start * (trail * trail),
                        theme::WithAlpha(color, opacity * (9 - j) / 9.f), 1.8f * scale);
        }
        dl->AddCircleFilled(head, 3.5f * scale, theme::WithAlpha(color, 0.3f * opacity), 12);
        dl->AddCircleFilled(head, 1.6f * scale, theme::WithAlpha(IM_COL32_WHITE, opacity), 8);
        return;
    }
    const float age = (phase - ascent) / (1.f - ascent);
    const float brightness = opacity * (1.f - age * age * age);
    // Warm core at ignition, then the individual trails take over.
    for (int ring = 1; ring <= 12; ++ring)
        dl->AddCircleFilled(center, radius * 0.022f * ring,
                            theme::WithAlpha(color, brightness * 0.05f * (1.f - age) * (1.f - age)), 20);
    const float scale = theme::Active().scale();
    for (int i = 0; i < 44; ++i) {
        const float angle = i * 2.399963f;
        const float speed = radius * (0.44f + 0.56f * Hash(i + 26));
        const ImVec2 velocity(std::cos(angle) * speed, std::sin(angle) * speed);
        auto position = [&](float t) {
            return center + velocity * (t * (2.f - t)) + ImVec2(0, radius * 0.46f * t * t);
        };
        const ImVec2 tip = position(age);
        const ImVec2 tail = position(std::max(0.f, age - 0.24f));
        const float alpha = brightness * (0.5f + 0.5f * Hash(i + 137));
        dl->AddLine(tail, tip, theme::WithAlpha(color, alpha * 0.46f), 2.f * scale);
        dl->AddLine(position(std::max(0.f, age - 0.12f)), tip, theme::WithAlpha(color, alpha), scale);
        if (i % 3 == 0)
            dl->AddCircleFilled(tip, 1.15f * scale, theme::WithAlpha(IM_COL32_WHITE, alpha), 6);
    }
}

void DrawFireworks(ImDrawList* dl, const ImRect& bounds, double seconds, bool finale) {
    constexpr unsigned colors[] = {0xFFCE72, 0xC89AFF, 0x6CE7FF, 0xFF94B1};
    const float scale = theme::Active().scale();
    const float interval = finale ? 0.38f : 0.95f;
    const float time = static_cast<float>(seconds);
    const int latest = static_cast<int>(time / interval);
    dl->PushClipRect(bounds.Min, bounds.Max, true);
    for (int i = latest; i >= latest - 6; --i) {
        if (finale && (i < 0 || i > 14)) continue;
        const float t = time - i * interval;
        if (t >= 2.25f) continue;
        const auto color = theme::Hex(colors[static_cast<unsigned>(i) % 4]);
        const float x = 0.06f + Hash(i * 19 + 3) * 0.36f;
        const ImVec2 center(bounds.Min.x + (i % 2 ? x : 1.f - x) * bounds.GetWidth(),
                            bounds.Min.y + (0.12f + Hash(i + 81) * 0.60f) * bounds.GetHeight());
        const float radius = (85.f + 85.f * Hash(i + 47)) * scale;
        DrawFirework(dl, center, bounds.Max.y, radius, color, t / 2.25f, finale ? 0.94f : 0.58f);
    }
    dl->PopClipRect();
}

const std::vector<std::string>& AnimatedBackgroundNames() {
    static const std::vector<std::string> names{
        "Off", "Constellation", "Starfield", "Christmas Snow", "New Year Sky"};
    return names;
}

void DrawSnowflake(ImDrawList* dl, const ImVec2& center, float radius, ImU32 color) {
    const std::array<ImVec2, 6> arms{
        ImVec2(0.0f, -1.0f), ImVec2(0.866f, -0.5f), ImVec2(0.866f, 0.5f),
        ImVec2(0.0f, 1.0f), ImVec2(-0.866f, 0.5f), ImVec2(-0.866f, -0.5f)};
    const float thickness = std::max(1.0f, radius * 0.12f);
    for (const auto& arm : arms) {
        const ImVec2 side(-arm.y, arm.x);
        const ImVec2 branch = center + arm * (radius * 0.55f);
        const ImVec2 tips = center + arm * (radius * 0.79f);
        dl->AddLine(center, center + arm * radius, color, thickness);
        dl->AddLine(branch, tips + side * (radius * 0.24f), color, thickness);
        dl->AddLine(branch, tips - side * (radius * 0.24f), color, thickness);
    }
}

void DrawAnimatedBackground(ImDrawList* dl, const ImRect& bounds, double elapsedSeconds, int style, bool celebrating) {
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
    if (style == kFireworksBackground) {
        dl->AddRectFilledMultiColor(bounds.Min, bounds.Max, theme::Hex(0x101128), theme::Hex(0x15122B),
                                    theme::Hex(0x211638), theme::Hex(0x101827));
        DrawStarfield(dl, bounds, time, c, scale);
        if (celebrating) DrawFireworks(dl, bounds, elapsedSeconds, false);
        dl->PopClipRect();
        return;
    }
    if (style == kSnowBackground) {
        DrawSnow(dl, bounds, elapsedSeconds, scale);
        dl->PopClipRect();
        return;
    }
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
