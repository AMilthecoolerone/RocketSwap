#include "ui/components/NewYear.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>

#include "app/HolidayEvent.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/pages/Page.h"
#include "ui/theme/Theme.h"

namespace rs::ui {
namespace {

constexpr float kTau = 6.2831853f;

// images/new-year/scene.jpg, front.png, lit.png and glow.png share this size.
constexpr float kSceneWidth = 2000.0f;
constexpr float kSceneHeight = 157.0f;

// Regions of images/new-year/sprites.png (256 x 128).
constexpr ImVec4 kGlowUv{0.0f, 0.0f, 0.5f, 1.0f};
constexpr ImVec4 kSparkUv{0.5f, 0.0f, 1.0f, 0.25f};
constexpr ImVec4 kNearLanternUv{136 / 256.0f, 40 / 128.0f, 164 / 256.0f, 77 / 128.0f};
constexpr ImVec4 kFarLanternUv{176 / 256.0f, 40 / 128.0f, 187 / 256.0f, 54 / 128.0f};

constexpr unsigned kGold = 0xFFC35C;
constexpr unsigned kBlue = 0x5AA0FF;
constexpr unsigned kOrange = 0xFF7A2E;
constexpr unsigned kPink = 0xFF6BB0;
constexpr unsigned kWarmWhite = 0xFFECCD;

float Random(int a, int b = 0) {
    unsigned x = static_cast<unsigned>(a) * 747796405u + static_cast<unsigned>(b) * 2654435769u + 2891336453u;
    x = ((x >> ((x >> 28u) + 4u)) ^ x) * 277803737u;
    x = (x >> 22u) ^ x;
    return static_cast<float>(x & 0x00ffffffu) / 16777215.0f;
}

// Picture pixels to screen: fill the banner, crop the sides or the top as needed.
struct View {
    float zoom, left, top, scale;
    ImVec2 At(float x, float y) const { return {left + x * zoom, top + y * zoom}; }
};

struct LaunchSpot {
    float x, y, radius;
    unsigned outer, inner;
};

// Blue over the blue stands, orange over the orange stands, clear of the countdown.
constexpr LaunchSpot kSpots[] = {
    {232, 44, 46, kBlue, kWarmWhite}, {545, 34, 40, kGold, kGold},
    {640, 22, 36, kBlue, 0x5ACDFF},   {1395, 30, 42, kGold, kOrange},
    {1500, 46, 46, kOrange, kGold},   {90, 36, 34, kPink, kGold},
    {1610, 34, 36, kOrange, kWarmWhite},
};
constexpr int kSpotCount = static_cast<int>(IM_ARRAYSIZE(kSpots));

struct Burst {
    float x, y, radius, age;  // age is negative while the rocket climbs
    int seed;
    bool willow;
    unsigned outer, inner;
};

constexpr float kClimb = 0.85f;

float Flash(const Burst& b) {
    return b.age < 0.0f ? 0.0f : std::exp(-b.age * 2.3f) * std::min(1.0f, b.age * 18.0f);
}

// Every firework is a pure function of time, so nothing has to be stored per frame.
// Rockets keep the pace of the moment they were launched in.
int CollectBursts(double time, double showStart, std::array<Burst, kSpotCount * 2>& out) {
    int count = 0;
    const double showEnd = showStart + kNewYearShowSeconds;
    auto add = [&](int spot, double local, double period, int salt, bool show) {
        const double cycle = std::floor(local / period);
        const float age = static_cast<float>(local - cycle * period);
        const double launched = time - age;
        if (show ? launched >= showEnd : showStart >= 0.0 && launched >= showStart && launched < showEnd) return;
        const auto& s = kSpots[spot];
        const int seed = static_cast<int>(std::fmod(cycle, 100000.0)) * 17 + spot + salt;
        const float drift = spot == 2 ? 30.0f : 70.0f;
        out[count++] = {s.x + (Random(seed, 1) - 0.5f) * drift, s.y + (Random(seed, 2) - 0.5f) * 26.0f,
                        s.radius * (0.80f + 0.45f * Random(seed, 4)) * (show ? 1.18f : 1.0f),
                        age - kClimb, seed, Random(seed, 5) > 0.62f, s.outer, s.inner};
    };
    for (int i = 0; i < kSpotCount; ++i) {
        if (i % 2 == 0) {
            const double period = 4.6 + Random(i, 3) * 2.4;
            add(i, time + Random(i, 9) * period, period, 0, false);
        }
        if (showStart >= 0.0) {
            const double local = time - showStart + 0.55 - Random(i, 19) * 0.9;
            if (local >= 0.0) add(i, local, 2.9 + Random(i, 13) * 0.9, 900, true);
        }
    }
    return count;
}

void Sprite(ImDrawList* dl, ImTextureID texture, ImVec2 center, ImVec2 half, const ImVec4& uv, ImU32 color) {
    dl->AddImage(texture, center - half, center + half, {uv.x, uv.y}, {uv.z, uv.w}, color);
}

void Glow(ImDrawList* dl, ImTextureID sprites, ImVec2 center, float radius, ImU32 color) {
    Sprite(dl, sprites, center, {radius, radius}, kGlowUv, color);
}

void Streak(ImDrawList* dl, ImTextureID sprites, ImVec2 tail, ImVec2 head, float halfWidth, ImU32 color) {
    ImVec2 along = head - tail;
    const float length = std::sqrt(along.x * along.x + along.y * along.y);
    if (length < 0.01f) return;
    along = along * (1.0f / length);
    const ImVec2 side(-along.y * halfWidth, along.x * halfWidth);
    head += along * halfWidth;
    dl->AddImageQuad(sprites, tail - side, head - side, head + side, tail + side,
                     {kSparkUv.x, kSparkUv.y}, {kSparkUv.z, kSparkUv.y},
                     {kSparkUv.z, kSparkUv.w}, {kSparkUv.x, kSparkUv.w}, color);
}

void DrawBurst(ImDrawList* dl, ImTextureID sprites, const View& view, const Burst& b) {
    using theme::Hex;
    const float s = view.scale;
    const ImVec2 center = view.At(b.x, b.y);
    if (b.age < 0.0f) {
        const float u = 1.0f + b.age / kClimb;
        const float rise = 1.0f - std::pow(1.0f - u, 2.2f);
        const float ground = view.At(0, 128).y;
        auto height = [&](float at) { return ground + (center.y - ground) * std::max(0.0f, at); };
        const ImVec2 head(center.x, height(rise));
        Streak(dl, sprites, {center.x + std::sin(u * 9.0f + b.seed) * 1.2f * s, height(rise - 0.18f)}, head,
               1.8f * s, Hex(kGold, 0.75f * (1.0f - u * 0.5f)));
        Glow(dl, sprites, head, 5.0f * s, Hex(kWarmWhite, 0.9f));
        return;
    }
    const float life = b.willow ? 2.7f : 2.0f;
    if (b.age > life) return;
    const float radius = b.radius * s;
    if (b.age < 0.4f) {
        const float fade = 1.0f - b.age / 0.4f;
        Glow(dl, sprites, center, radius * 0.95f, Hex(b.willow ? kGold : b.outer, fade * fade * 0.8f));
    }
    const int sparks = b.willow ? 58 : 64;
    const float drag = b.willow ? 1.8f : 2.8f;
    const float gravity = (b.willow ? 15.0f : 9.0f) * s;
    for (int i = 0; i < sparks; ++i) {
        const float sparkLife = life * (0.72f + 0.28f * Random(i, b.seed + 7));
        if (b.age > sparkLife) continue;
        // Directions spread over a sphere, seen from the front.
        const float up = Random(b.seed, i + 20) * 2.0f - 1.0f;
        const float around = std::cos(Random(b.seed, i + 220) * kTau) * std::sqrt(1.0f - up * up);
        const bool core = i % 4 == 0;
        const float reach = radius * (core ? 0.52f : 0.92f + 0.12f * Random(i, b.seed));
        auto position = [&](float at) {
            const float d = (1.0f - std::exp(-drag * at)) * reach;
            return ImVec2(center.x + around * d, center.y + up * d + gravity * at * at * 0.5f);
        };
        const float progress = b.age / sparkLife;
        float alpha = std::pow(1.0f - progress, 0.8f) * std::min(1.0f, 0.35f + b.age * 3.0f);
        if (progress > 0.6f && Random(static_cast<int>((b.age + i) * 17.0f), i) < 0.45f) alpha *= 0.5f;
        const unsigned color = progress < 0.05f ? kWarmWhite : b.willow ? kGold : core ? b.inner : b.outer;
        const float trail = std::max(0.05f, (b.willow ? 0.55f : 0.26f) - 0.10f * b.age);
        const ImVec2 head = position(b.age);
        const ImVec2 tail = position(std::max(0.0f, b.age - trail));
        const float width = (b.willow ? 0.85f : 1.0f) * (1.0f - 0.35f * progress) * s;
        // Soft color around a hot core.
        const ImU32 hot = theme::Mix(Hex(color), Hex(0xFFFFFF), 0.62f);
        Streak(dl, sprites, tail, head, 4.6f * width, Hex(color, alpha * 0.55f));
        Streak(dl, sprites, tail, head, 2.0f * width, theme::WithAlpha(hot, alpha));
        Glow(dl, sprites, head, 7.0f * width, Hex(color, alpha * 0.45f));
        Glow(dl, sprites, head, 2.6f * width, theme::WithAlpha(hot, alpha));
    }
}

void DrawLanterns(ImDrawList* dl, ImTextureID sprites, const ImRect& b, const View& view, double time, bool nearby) {
    using theme::Hex;
    const float s = view.scale;
    const float width = kSceneWidth * view.zoom;
    const float travel = b.GetHeight() + 34.0f * s;
    const int count = nearby ? 5 : 28;
    for (int i = 0; i < count; ++i) {
        const int seed = nearby ? 500 + i : i;
        const float speed = (nearby ? 5.2f : 2.6f) * (0.75f + 0.5f * Random(seed, 1)) * s;
        const double period = travel / speed;
        const double local = time + Random(seed, 2) * period;
        const double cycle = std::floor(local / period);
        const float climb = static_cast<float>((local - cycle * period) / period);
        // The golden ratio keeps lanterns evenly spread, and each trip up uses a new spot.
        const double spot = i * 0.618034 + std::fmod(cycle, 100000.0) * 0.377 + (nearby ? 0.08 : 0.31);
        float x = static_cast<float>(spot - std::floor(spot)) * width + view.left;
        const float fromCenter = x - b.GetCenter().x;
        if (nearby && std::abs(fromCenter) < 205.0f * s) x += fromCenter < 0.0f ? -215.0f * s : 215.0f * s;
        const auto wave = [&](double rate, float offset) { return static_cast<float>(std::sin(time * rate + offset)); };
        const float size = (nearby ? 8.5f + 4.0f * Random(seed, 6) : 3.2f + 2.6f * Random(seed, 6)) * s;
        const ImVec2 center(x + wave(0.35, static_cast<float>(seed)) * 5.0f * s,
                            b.Max.y + 14.0f * s - climb * travel);
        const float flicker = 0.86f + 0.14f * wave(7.0, seed * 3.0f) * wave(3.1, static_cast<float>(seed));
        Glow(dl, sprites, center, size * (nearby ? 2.6f : 3.0f), Hex(0xFF963C, (nearby ? 0.62f : 0.50f) * flicker));
        Sprite(dl, sprites, center, {size * 0.5f, size * 0.66f}, nearby ? kNearLanternUv : kFarLanternUv,
               Hex(0xFFFFFF, nearby ? 1.0f : 0.92f));
    }
}

// Lights the temples and the crowd around a burst, fading out to both sides.
void DrawFlashLight(ImDrawList* dl, ImTextureID lit, const View& view, const Burst& b) {
    constexpr int columns = 12;
    constexpr float reach = 380.0f;
    const float flash = Flash(b);
    if (flash < 0.02f) return;
    const ImU32 tint = theme::Mix(theme::Hex(0xFFFFFF), theme::Hex(b.willow ? kGold : b.outer), 0.30f);
    dl->PushTexture(lit);
    dl->PrimReserve(columns * 6, (columns + 1) * 2);
    const ImDrawIdx first = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
    for (int i = 0; i <= columns; ++i) {
        const float offset = (static_cast<float>(i) / columns * 2.0f - 1.0f);
        const float falloff = (1.0f - offset * offset) * (1.0f - offset * offset);
        const float x = std::clamp(b.x + offset * reach, 0.0f, kSceneWidth);
        const ImU32 color = theme::WithAlpha(tint, 0.62f * flash * falloff);
        dl->PrimWriteVtx(view.At(x, 0), {x / kSceneWidth, 0.0f}, color);
        dl->PrimWriteVtx(view.At(x, kSceneHeight), {x / kSceneWidth, 1.0f}, color);
    }
    for (int i = 0; i < columns; ++i) {
        const int corner = i * 2;
        for (const int index : {0, 2, 3, 0, 3, 1})
            dl->PrimWriteIdx(static_cast<ImDrawIdx>(first + corner + index));
    }
    dl->PopTexture();
}

void DrawCameraFlashes(ImDrawList* dl, ImTextureID sprites, const View& view, double time, int count) {
    for (int i = 0; i < count; ++i) {
        const double period = 1.1 + Random(i, 41) * 2.6;
        const double local = time / period + Random(i, 42);
        const float age = static_cast<float>((local - std::floor(local)) * period);
        if (age > 0.22f) continue;
        const int seed = static_cast<int>(std::fmod(std::floor(local), 100000.0)) * 7 + i;
        const bool orangeSide = Random(seed, 43) > 0.62f;
        const float x = orangeSide ? 1455.0f + Random(seed, 44) * 175.0f : 765.0f + Random(seed, 44) * 350.0f;
        const float size = (5.0f + 5.0f * Random(seed, 46)) * std::sin(age / 0.22f * kTau * 0.5f) * view.scale;
        Glow(dl, sprites, view.At(x, 136.0f + Random(seed, 45) * 17.0f), size, theme::Hex(0xEBF0FF, 0.95f));
    }
}

void DrawScene(ImDrawList* dl, const ImRect& b, double time, double showStart, bool still, PageContext& context) {
    using theme::Hex;
    const auto scene = context.Image("images/new-year/scene.jpg");
    const auto front = context.Image("images/new-year/front.png");
    const auto lit = context.Image("images/new-year/lit.png");
    const auto glow = context.Image("images/new-year/glow.png");
    const auto sprites = context.Image("images/new-year/sprites.png");
    dl->AddRectFilledMultiColor(b.Min, b.Max, Hex(0x0E1030), Hex(0x0E1030), Hex(0x34234F), Hex(0x34234F));
    if (!scene.valid() || !front.valid() || !lit.valid() || !glow.valid() || !sprites.valid()) return;

    View view{};
    view.scale = theme::Active().scale();
    view.zoom = std::max(b.GetWidth() / kSceneWidth, b.GetHeight() / kSceneHeight);
    view.left = b.GetCenter().x - kSceneWidth * view.zoom * 0.5f;
    view.top = b.Min.y + (b.GetHeight() - kSceneHeight * view.zoom) * 0.75f;
    auto layer = [&](const platform::Texture& texture, float alpha) {
        dl->AddImage(texture.id, view.At(0, 0), view.At(kSceneWidth, kSceneHeight), {0, 0}, {1, 1},
                     Hex(0xFFFFFF, alpha));
    };

    layer(scene, 1.0f);
    std::array<Burst, kSpotCount * 2> bursts;
    const int burstCount = still ? 0 : CollectBursts(time, showStart, bursts);
    for (int i = 0; i < burstCount; ++i)
        if (const float flash = Flash(bursts[i]); flash >= 0.01f)
            Glow(dl, sprites.id, view.At(bursts[i].x, bursts[i].y), bursts[i].radius * 4.2f * view.scale,
                 Hex(bursts[i].willow ? kGold : bursts[i].outer, 0.42f * flash));
    for (int i = 0; i < burstCount; ++i) DrawBurst(dl, sprites.id, view, bursts[i]);
    DrawLanterns(dl, sprites.id, b, view, time, false);
    layer(front, 1.0f);
    for (int i = 0; i < burstCount; ++i) DrawFlashLight(dl, lit.id, view, bursts[i]);
    layer(glow, 0.50f + 0.07f * static_cast<float>(std::sin(time * 5.1) * std::sin(time * 1.7)));
    const bool show = showStart >= 0.0 && time - showStart < kNewYearShowSeconds;
    if (!still) DrawCameraFlashes(dl, sprites.id, view, time, show ? 40 : 14);
    DrawLanterns(dl, sprites.id, b, view, time, true);

    // Calm the middle so the numbers stay easy to read.
    constexpr float stops[] = {0.0f, 0.375f, 0.5f, 0.375f, 0.0f};
    const float step = 165.0f * view.scale;
    for (int i = 0; i < 4; ++i) {
        const float x = b.GetCenter().x + (i - 2) * step;
        const ImU32 left = Hex(0x090818, stops[i]), right = Hex(0x090818, stops[i + 1]);
        dl->AddRectFilledMultiColor({x, b.Min.y}, {x + step, b.Max.y}, left, right, right, left);
    }
}

void ShadowText(ImDrawList* dl, type::Role role, const ImRect& box, ImU32 color, const char* text, draw::Align align) {
    const float offset = std::max(1.0f, std::round(theme::Active().scale()));
    draw::TextIn(dl, role, {box.Min.x, box.Min.y + offset, box.Max.x, box.Max.y + offset},
                 theme::Hex(0x050412, 0.7f), text, align);
    draw::TextIn(dl, role, box, color, text, align);
}

}  // namespace

NewYearBannerAction DrawNewYearBanner(const ImRect& b, app::NewYear date, double showStart, bool holidayEvent, PageContext& context) {
    using theme::Hex;
    using type::Role;
    const auto& m = theme::M();
    const float s = theme::Active().scale();
    const bool still = theme::Active().motion().reduced;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(b.Min, b.Max, true);
    DrawScene(dl, b, still ? 0.0 : ImGui::GetTime(), showStart, still, context);

    ImRect content = b;
    float right = b.Max.x - m.lg;
    const auto pill = [&](const char* id, const char* label) {
        const float width = type::Measure(Role::ButtonSmall, label).x + 24.0f * s;
        const ImVec2 corner(right - width, b.Max.y - m.sm - 24.0f * s);
        const ImRect box(corner, corner + ImVec2(width, 24.0f * s));
        right = box.Min.x - m.sm;
        ImGui::SetCursorScreenPos(box.Min);
        const bool clicked = ImGui::InvisibleButton(id, box.GetSize());
        const bool hover = ImGui::IsItemHovered();
        if (hover) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        draw::Panel(dl, box, Hex(hover ? 0x2A2140 : 0x0E0B1E, hover ? 0.95f : 0.82f),
                    Hex(0xFFDA89, hover ? 0.9f : 0.45f), m.radiusMd);
        draw::TextIn(dl, Role::ButtonSmall, box, Hex(0xFFF8ED), label, draw::Align::Center);
        return clicked;
    };
    auto action = NewYearBannerAction::None;
    if (holidayEvent && pill("##newYearHolidayEvent", "Holiday '26 event")) action = NewYearBannerAction::Event;
    const std::string branding = std::string("New Year: ") + app::HolidayEvent::BrandingShortLabel(
        app::HolidayEvent::ActiveBranding(app::BrandingSeason::NewYear));
    if (pill("##newYearBranding", branding.c_str())) action = NewYearBannerAction::Branding;
    // Narrow windows: center the countdown in the space left of the buttons instead.
    if (b.GetCenter().x + 170.0f * s > right - m.md) content.Max.x = right;

    const auto gold = Hex(0xFFDA89);
    const auto white = Hex(0xFFF8ED);
    const float cx = content.GetCenter().x;
    const float cy = b.GetCenter().y;
    char text[48];
    if (date.celebrating()) {
        std::snprintf(text, sizeof(text), "Happy New Year %d!", date.year);
        ShadowText(dl, Role::Overline, {content.Min.x, cy - 24*s, content.Max.x, cy - 10*s}, gold,
                   "ROCKETSWAP", draw::Align::Center);
        ShadowText(dl, Role::NumericLarge, {content.Min.x, cy - 12*s, content.Max.x, cy + 25*s}, white,
                   text, draw::Align::Center);
    } else {
        const int t = date.secondsLeft;
        const int values[] = {t / 86400, t / 3600 % 24, t / 60 % 60, t % 60};
        constexpr const char* labels[] = {"DAYS", "HRS", "MIN", "SEC"};
        const float left = cx - 166.0f * s;
        std::snprintf(text, sizeof(text), "%d", date.year);
        ShadowText(dl, Role::Overline, {left, cy - 24*s, left + 104*s, cy - 10*s}, gold,
                   "COUNTDOWN TO", draw::Align::Left);
        ShadowText(dl, Role::NumericLarge, {left, cy - 12*s, left + 104*s, cy + 25*s}, white, text, draw::Align::Left);
        for (int i = 0; i < 4; ++i) {
            const float x = left + (104.0f + 57.0f * i) * s;
            std::snprintf(text, sizeof(text), "%02d", values[i]);
            ShadowText(dl, Role::Numeric, {x, cy - 23*s, x + 57*s, cy + 7*s}, white, text, draw::Align::Center);
            ShadowText(dl, Role::Overline, {x, cy + 6*s, x + 57*s, cy + 22*s}, gold, labels[i], draw::Align::Center);
            if (i) draw::VDivider(dl, x, cy - 18*s, cy + 20*s, Hex(0xFFFFFF, 0.2f));
        }
    }
    draw::HDivider(dl, b.Min.x, b.Max.x, b.Max.y - s, Hex(0xFFFFFF, 0.10f));
    dl->PopClipRect();
    return action;
}

}  // namespace rs::ui
