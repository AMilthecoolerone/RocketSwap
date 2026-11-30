#include "ui/core/ScrollArea.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "ui/core/Anim.h"
#include "ui/core/Draw.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"

namespace rs::ui {
namespace {

struct AreaState {
    ScrollAreaOptions options;
    ImGuiID id = 0;
    bool open = false;
};

std::vector<AreaState> g_stack;

constexpr float kWheelStep = 62.0f;   // pixels per wheel notch at 1x
constexpr float kTrackWidth = 12.0f;
constexpr float kThumbWidth = 5.0f;
constexpr float kThumbWidthHover = 7.0f;
constexpr float kThumbMinLength = 32.0f;

}  // namespace

bool BeginScrollArea(const char* id, const ImVec2& size, const ScrollAreaOptions& options) {
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    const bool visible = ImGui::BeginChild(
        id, size, ImGuiChildFlags_None,
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar |
            ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings);

    AreaState state;
    state.options = options;
    state.id = ImGui::GetCurrentWindow()->ID;
    state.open = visible;
    g_stack.push_back(state);

    if (!visible) {
        return false;
    }

    ImGuiWindow* window = ImGui::GetCurrentWindow();
    const float maxScroll = std::max(0.0f, window->ScrollMax.y);

    ImGuiStorage* storage = ImGui::GetStateStorage();
    float* target = storage->GetFloatRef(ImGui::GetID("##scrollTarget"), window->Scroll.y);

    // A drag on the thumb writes the target directly; the wheel nudges it.
    if (maxScroll > 0.0f && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) {
        const float wheel = ImGui::GetIO().MouseWheel;
        if (wheel != 0.0f) {
            *target -= wheel * kWheelStep * theme::Active().scale();
        }
    }
    *target = std::clamp(*target, 0.0f, maxScroll);

    const float smoothed =
        theme::Active().motion().reduced
            ? *target
            : anim::Approach(window->Scroll.y, *target, 26.0f, ImGui::GetIO().DeltaTime);
    ImGui::SetScrollY(smoothed);

    return true;
}

void EndScrollArea() {
    if (g_stack.empty()) {
        ImGui::EndChild();
        ImGui::PopStyleVar(2);
        return;
    }
    const AreaState state = g_stack.back();
    g_stack.pop_back();

    if (!state.open) {
        ImGui::EndChild();
        ImGui::PopStyleVar(2);
        return;
    }

    ImGuiWindow* window = ImGui::GetCurrentWindow();
    const theme::Palette& colors = theme::C();
    const float scale = theme::Active().scale();
    const ImRect inner = window->InnerRect;
    const float maxScroll = std::max(0.0f, window->ScrollMax.y);
    const float viewport = inner.GetHeight();

    if (state.options.fadeEdges && maxScroll > 0.5f) {
        const float height = std::round(28.0f * scale);
        const ImU32 solid = colors.canvas;
        const ImU32 clear = theme::WithAlpha(colors.canvas, 0.0f);

        const float above = std::clamp(window->Scroll.y / height, 0.0f, 1.0f);
        if (above > 0.01f) {
            window->DrawList->AddRectFilledMultiColor(
                inner.Min, ImVec2(inner.Max.x, inner.Min.y + height),
                theme::WithAlpha(solid, above), theme::WithAlpha(solid, above), clear, clear);
        }
        const float below =
            std::clamp((maxScroll - window->Scroll.y) / height, 0.0f, 1.0f);
        if (below > 0.01f) {
            window->DrawList->AddRectFilledMultiColor(
                ImVec2(inner.Min.x, inner.Max.y - height), inner.Max, clear, clear,
                theme::WithAlpha(solid, below), theme::WithAlpha(solid, below));
        }
    }

    if (state.options.showScrolledDivider) {
        const float shown = std::clamp(window->Scroll.y / (12.0f * scale), 0.0f, 1.0f);
        if (shown > 0.01f) {
            draw::HDivider(window->DrawList, inner.Min.x, inner.Max.x, inner.Min.y,
                           theme::WithAlpha(colors.border, shown));
        }
    }

    if (maxScroll > 0.5f && viewport > 0.0f) {
        const float trackWidth = kTrackWidth * scale;
        const ImRect track(inner.Max.x - trackWidth, inner.Min.y, inner.Max.x, inner.Max.y);

        const float contentHeight = viewport + maxScroll;
        const float thumbLength =
            std::max(kThumbMinLength * scale, viewport * (viewport / contentHeight));
        const float travel = viewport - thumbLength;
        const float progress = maxScroll > 0.0f ? window->Scroll.y / maxScroll : 0.0f;
        const float thumbTop = track.Min.y + travel * progress;

        const ImRect thumbHit(track.Min.x, thumbTop, track.Max.x, thumbTop + thumbLength);
        const Interaction grab = Interactive(ImGui::GetID("##scrollThumb"), thumbHit);

        ImGuiStorage* storage = ImGui::GetStateStorage();
        float* target = storage->GetFloatRef(ImGui::GetID("##scrollTarget"), window->Scroll.y);

        if (grab.held && travel > 0.0f) {
            const float delta = ImGui::GetIO().MouseDelta.y;
            if (delta != 0.0f) {
                *target = std::clamp(*target + delta * (maxScroll / travel), 0.0f, maxScroll);
            }
            SetCursor(Cursor::Arrow);
        }

        // Visible while hovered, dragged, or briefly after any scroll movement.
        const bool nearTrack = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
        const float presence = anim::Value(ImGui::GetID("##scrollPresence"), 3,
                                           (nearTrack || grab.held) ? 1.0f : 0.45f, 14.0f);
        const float width =
            (kThumbWidth + (kThumbWidthHover - kThumbWidth) * grab.hover) * scale;
        const float right = track.Max.x - 3.0f * scale;
        const ImRect thumb(right - width, thumbTop, right, thumbTop + thumbLength);

        const ImU32 color = theme::Mix(colors.scrollbar, colors.scrollbarHover,
                                       std::max(grab.hover, grab.press));
        draw::Rect(window->DrawList, thumb, theme::WithAlpha(color, presence), width * 0.5f);
    }

    ImGui::EndChild();
    ImGui::PopStyleVar(2);
}

float CurrentScrollY() {
    return ImGui::GetCurrentWindow()->Scroll.y;
}

bool AtBottom() {
    const ImGuiWindow* window = ImGui::GetCurrentWindow();
    return window->Scroll.y >= window->ScrollMax.y - 4.0f;
}

void ScrollToBottom() {
    // Writes the shared target rather than Scroll directly, so the motion goes
    // through the same smoothing as a wheel scroll.
    ImGuiStorage* storage = ImGui::GetStateStorage();
    float* target = storage->GetFloatRef(ImGui::GetID("##scrollTarget"), 0.0f);
    *target = ImGui::GetCurrentWindow()->ScrollMax.y;
}

}  // namespace rs::ui
