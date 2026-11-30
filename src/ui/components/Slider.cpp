#include "ui/components/Slider.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "ui/core/Anim.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

float Quantise(float value, const SliderOptions& options) {
    if (options.step > 0.0f) {
        value = options.min + std::round((value - options.min) / options.step) * options.step;
    }
    return std::clamp(value, options.min, options.max);
}

}  // namespace

float SliderHeight() {
    return theme::M().controlMd;
}

bool Slider(const char* id, const ImRect& bounds, float& value, const SliderOptions& options) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();

    char valueText[32] = {0};
    if (options.showValue) {
        std::snprintf(valueText, sizeof(valueText), options.format, value * options.displayScale);
    }

    ImRect track = Snap(bounds);
    ImRect valueBox;
    if (options.showValue) {
        const float width = options.valueColumnWidth > 0.0f
                                ? options.valueColumnWidth
                                : std::round(60.0f * scale);
        valueBox = TakeRight(track, width);
        track.Max.x -= m.lg;
    }

    // The hit area covers the full track height so the control is easy to grab.
    const Interaction state = Interactive(id, track, options.disabled);
    if (!state.visible) {
        return false;
    }

    const float knobRadius = std::round(6.0f * scale);
    const float railHeight = std::max(3.0f, std::round(6.0f * scale));
    const float railLeft = track.Min.x + knobRadius;
    const float railRight = track.Max.x - knobRadius;
    const float railWidth = std::max(1.0f, railRight - railLeft);

    bool changed = false;
    if (state.held && !options.disabled) {
        const float t = std::clamp((ImGui::GetIO().MousePos.x - railLeft) / railWidth, 0.0f, 1.0f);
        const float next = Quantise(options.min + (options.max - options.min) * t, options);
        if (next != value) {
            value = next;
            changed = true;
        }
    }

    const float range = std::max(0.0001f, options.max - options.min);
    const float progress = std::clamp((value - options.min) / range, 0.0f, 1.0f);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float centerY = std::round(track.GetCenter().y);
    const ImRect rail(railLeft, centerY - railHeight * 0.5f, railRight,
                      centerY + railHeight * 0.5f);

    draw::Rect(dl, rail, options.disabled ? c.surface : c.surfaceActive, railHeight * 0.5f);
    if (progress > 0.001f) {
        const ImRect filled(rail.Min.x, rail.Min.y, rail.Min.x + railWidth * progress, rail.Max.y);
        draw::Rect(dl, filled,
                   options.disabled ? c.textDisabled
                                    : theme::Mix(c.accent, c.accentHover, state.hover),
                   railHeight * 0.5f);
    }

    const float grow = anim::Value(state.id, 9, state.held ? 1.0f : state.hovered ? 0.5f : 0.0f,
                                   theme::Active().motion().hover);
    const ImVec2 knob(std::round(railLeft + railWidth * progress), centerY);

    const float thumbWidth = 5.0f * scale;
    const float thumbHeight = (16.0f + grow * 2.0f) * scale;
    const ImRect thumb(knob.x - thumbWidth * .5f, centerY - thumbHeight * .5f,
                       knob.x + thumbWidth * .5f, centerY + thumbHeight * .5f);
    // A restrained vertical grip keeps the rail legible without a white ball.
    draw::Rect(dl, thumb, options.disabled ? c.textDisabled : c.textPrimary, 2.5f * scale);
    if (state.focus > 0.01f) {
        draw::FocusRing(dl, thumb, 2.5f * scale, state.focus);
    }

    if (options.showValue) {
        draw::TextIn(dl, type::Role::Label, valueBox,
                     options.disabled ? c.textDisabled : c.textSecondary, valueText,
                     draw::Align::Right);
    }
    return changed;
}

}  // namespace rs::ui
