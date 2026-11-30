#include "ui/components/Tooltip.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "ui/core/Anim.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

constexpr float kDelaySeconds = 0.42f;
// After a tooltip has been shown, moving to a neighbouring control shows the
// next one immediately for this long.
constexpr float kChainWindow = 0.6f;

struct State {
    ImGuiID hoveredId = 0;
    float dwell = 0.0f;
    float sinceLastShown = 100.0f;
    bool shownThisFrame = false;

    ImGuiID pendingId = 0;
    std::string text;
    std::string shortcut;
    ImRect anchor;
    bool hasPending = false;
};

State g_state;

void Request(ImGuiID id, const ImRect& bounds, const char* text, const char* shortcut) {
    if (text == nullptr || *text == '\0') {
        return;
    }
    const float dt = ImGui::GetIO().DeltaTime;

    if (g_state.hoveredId != id) {
        g_state.hoveredId = id;
        g_state.dwell = 0.0f;
    } else {
        g_state.dwell += dt;
    }

    const float required = g_state.sinceLastShown < kChainWindow ? 0.0f : kDelaySeconds;
    if (g_state.dwell < required) {
        return;
    }

    g_state.pendingId = id;
    g_state.text = text;
    g_state.shortcut = shortcut != nullptr ? shortcut : "";
    g_state.anchor = bounds;
    g_state.hasPending = true;
}

}  // namespace

void Tooltip(const Interaction& anchor, const char* text, const char* shortcut) {
    if (anchor.hovered && anchor.visible) {
        Request(anchor.id, anchor.bounds, text, shortcut);
    } else if (g_state.hoveredId == anchor.id) {
        g_state.hoveredId = 0;
        g_state.dwell = 0.0f;
    }
}

void TooltipForRect(const char* id, const ImRect& bounds, const char* text,
                    const char* shortcut) {
    const Interaction hover = Hoverable(id, bounds);
    Tooltip(hover, text, shortcut);
}

void EndTooltipFrame() {
    const float dt = ImGui::GetIO().DeltaTime;

    if (!g_state.hasPending) {
        g_state.sinceLastShown += dt;
        if (g_state.hoveredId == 0) {
            g_state.dwell = 0.0f;
        }
        return;
    }
    g_state.sinceLastShown = 0.0f;

    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();

    const float padX = m.md + 1.0f;
    const float padY = m.sm;
    const float gap = m.md;

    const ImVec2 textSize = draw::TextSize(type::Role::Secondary, g_state.text.c_str());
    const float shortcutWidth =
        g_state.shortcut.empty()
            ? 0.0f
            : draw::TextSize(type::Role::Caption, g_state.shortcut.c_str()).x + gap;

    const ImVec2 size(std::round(textSize.x + shortcutWidth + padX * 2.0f),
                      std::round(type::LineHeight(type::Role::Secondary) + padY * 2.0f));

    // Prefer sitting below the anchor, centred; flip above when there is no
    // room, and clamp horizontally to the window.
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float margin = m.md;
    float x = g_state.anchor.GetCenter().x - size.x * 0.5f;
    float y = g_state.anchor.Max.y + m.sm;
    if (y + size.y > viewport->Pos.y + viewport->Size.y - margin) {
        y = g_state.anchor.Min.y - size.y - m.sm;
    }
    x = std::clamp(x, viewport->Pos.x + margin, viewport->Pos.x + viewport->Size.x - size.x - margin);
    y = std::clamp(y, viewport->Pos.y + margin, viewport->Pos.y + viewport->Size.y - size.y - margin);

    const float appear =
        anim::Value(ImGui::GetID("##tooltipAppear"), 0, 1.0f, theme::Active().motion().layer);
    const float lift = (1.0f - appear) * 4.0f * theme::Active().scale();

    const ImRect box(std::round(x), std::round(y - lift), std::round(x + size.x),
                     std::round(y + size.y - lift));

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    draw::Shadow(dl, box, m.radiusSm, 10.0f * theme::Active().scale(), appear * 0.8f,
                 ImVec2(0.0f, 3.0f));
    draw::Rect(dl, box, theme::WithAlpha(c.surfaceRaised, appear), m.radiusSm);
    draw::RectOutline(dl, box, theme::WithAlpha(c.borderStrong, appear), m.radiusSm);

    const ImRect inner = Inset(box, padX, padY);
    draw::TextIn(dl, type::Role::Secondary, inner, theme::WithAlpha(c.textPrimary, appear),
                 g_state.text.c_str(), draw::Align::Left);
    if (!g_state.shortcut.empty()) {
        draw::TextIn(dl, type::Role::Caption, inner, theme::WithAlpha(c.textTertiary, appear),
                     g_state.shortcut.c_str(), draw::Align::Right);
    }

    g_state.hasPending = false;
}

}  // namespace rs::ui
