#include "ui/components/Checkbox.h"

#include <algorithm>
#include <cmath>

#include "ui/core/Anim.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/Widget.h"
#include "ui/theme/Icons.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

void PaintBox(ImDrawList* dl, const ImRect& box, bool value, const CheckboxOptions& options,
              const Interaction& state) {
    const theme::Palette& c = theme::C();
    const float rounding = std::max(3.0f, theme::M().radiusXs * theme::Active().scale() * 0.5f +
                                              theme::M().radiusXs * 0.5f);
    const bool marked = value || options.indeterminate;
    const float on = anim::Value(state.id, 7, marked ? 1.0f : 0.0f,
                                 theme::Active().motion().selection);

    const ImU32 emptyFill = theme::Mix(c.surfaceRaised, c.surfaceHover, state.hover);
    const ImU32 fullFill = theme::Mix(c.accent, c.accentHover, state.hover);
    const ImU32 fill = options.disabled ? c.surface : theme::Mix(emptyFill, fullFill, on);

    draw::Rect(dl, box, fill, rounding);
    if (on < 0.98f) {
        const ImU32 border = options.disabled
                                 ? c.borderSubtle
                                 : theme::Mix(c.borderStrong, c.textTertiary, state.hover);
        draw::RectOutline(dl, box, theme::WithAlpha(border, 1.0f - on), rounding);
    }

    if (on > 0.02f) {
        const ImU32 glyph =
            theme::WithAlpha(options.disabled ? c.textDisabled : c.onAccent, on);
        const float size = box.GetWidth() * 0.86f;
        icons::DrawCentered(dl, options.indeterminate ? icons::Icon::Minus : icons::Icon::Check,
                            box.GetCenter(), size, glyph,
                            std::max(1.4f, 2.0f * theme::Active().scale()));
    }
    draw::FocusRing(dl, box, rounding, state.focus);
}

}  // namespace

float CheckboxSize() {
    return std::round(17.0f * theme::Active().scale());
}

bool Checkbox(const char* id, const ImRect& bounds, bool& value,
              const CheckboxOptions& options) {
    const float size = CheckboxSize();
    const ImRect box = Snap(LeftCenter(bounds, ImVec2(size, size)));
    const Interaction state = Interactive(id, box, options.disabled);
    if (!state.visible) {
        return false;
    }
    bool changed = false;
    if (state.pressed) {
        value = !value;
        changed = true;
    }
    PaintBox(ImGui::GetWindowDrawList(), box, value, options, state);
    return changed;
}

bool CheckboxWithLabel(const char* id, const ImRect& bounds, const char* label, bool& value,
                       const CheckboxOptions& options) {
    const theme::Metrics& m = theme::M();
    const float size = CheckboxSize();

    // The whole row is the hit target, which is what users expect from a
    // labelled checkbox.
    const Interaction state = Interactive(id, Snap(bounds), options.disabled);
    if (!state.visible) {
        return false;
    }
    bool changed = false;
    if (state.pressed) {
        value = !value;
        changed = true;
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImRect box = Snap(LeftCenter(bounds, ImVec2(size, size)));
    PaintBox(dl, box, value, options, state);

    ImRect text = bounds;
    text.Min.x = box.Max.x + m.md;
    const theme::Palette& c = theme::C();
    draw::TextIn(dl, type::Role::Body, text,
                 options.disabled ? c.textDisabled
                                  : theme::Mix(c.textSecondary, c.textPrimary,
                                               std::max(state.hover, value ? 1.0f : 0.0f)),
                 label, draw::Align::Left);
    return changed;
}

}  // namespace rs::ui
