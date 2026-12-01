#include "ui/components/Toggle.h"

#include <algorithm>
#include <cmath>

#include "ui/core/Anim.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"

namespace rs::ui {

ImVec2 ToggleSize(const ToggleOptions& options) {
    const float scale = theme::Active().scale();
    return options.compact ? ImVec2(std::round(32.0f * scale), std::round(18.0f * scale))
                         : ImVec2(std::round(38.0f * scale), std::round(22.0f * scale));
}

bool Toggle(const char* id, const ImRect& bounds, bool& value, const ToggleOptions& options) {
    const ImVec2 size = ToggleSize(options);
    const ImRect box = Snap(RightCenter(bounds, size));

    const Interaction state = Interactive(id, box, options.disabled);
    if (!state.visible) {
        return false;
    }

    bool changed = false;
    if (state.pressed) {
        value = !value;
        changed = true;
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const theme::Palette& c = theme::C();
    const float on = anim::Value(state.id, 6, value ? 1.0f : 0.0f,
                                 theme::Active().motion().selection);

    const float radius = box.GetHeight() * 0.5f;
    const ImU32 offTrack = theme::Mix(c.surfaceRaised, c.borderStrong, state.hover * 0.45f);
    const ImU32 onTrack = theme::Mix(c.accent, c.accentHover, state.hover);
    const ImU32 track = options.disabled ? c.surface : theme::Mix(offTrack, onTrack, on);

    draw::Rect(dl, box, track, radius);
    if (on < 0.98f) {
        draw::RectOutline(dl, box, theme::WithAlpha(c.border, 1.0f - on), radius);
    }

    // The knob squashes slightly while held, then settles - cheap, and it is
    // what makes the control feel physical rather than animated.
    const float inset = std::max(2.0f, std::round(2.5f * theme::Active().scale()));
    const float knobRadius = radius - inset;
    const float stretch = state.press * knobRadius * 0.35f;
    const float travelMin = box.Min.x + inset + knobRadius;
    const float travelMax = box.Max.x - inset - knobRadius;
    const float cx = travelMin + (travelMax - travelMin) * on;

    const ImU32 knob = options.disabled ? c.textDisabled : theme::Hex(0xFFFFFF);
    const ImRect knobBox(cx - knobRadius - stretch * (1.0f - on), box.GetCenter().y - knobRadius,
                         cx + knobRadius + stretch * on, box.GetCenter().y + knobRadius);
    draw::Rect(dl, knobBox, knob, knobRadius);

    draw::FocusRing(dl, box, radius, state.focus);
    return changed;
}

}  // namespace rs::ui
