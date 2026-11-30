#include "ui/components/SearchField.h"

#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>

#include "ui/components/IconButton.h"
#include "ui/core/Anim.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

// Runs the ImGui input with every piece of its own styling neutralised, so
// what the user sees is entirely the frame we painted underneath.
struct InvisibleInputStyle {
    InvisibleInputStyle() {
        const theme::Palette& c = theme::C();
        ImGui::PushStyleColor(ImGuiCol_FrameBg, 0);
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, 0);
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, 0);
        ImGui::PushStyleColor(ImGuiCol_Text, c.textPrimary);
        ImGui::PushStyleColor(ImGuiCol_TextDisabled, c.textTertiary);
        ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, theme::WithAlpha(c.accent, 0.30f));
        ImGui::PushStyleColor(ImGuiCol_NavCursor, 0);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
    }
    ~InvisibleInputStyle() {
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(7);
    }
};

bool g_anyActiveThisFrame = false;
bool g_anyActiveLastFrame = false;
int g_lastFrame = -1;

void MarkActive(bool active) {
    const int frame = ImGui::GetFrameCount();
    if (frame != g_lastFrame) {
        g_anyActiveLastFrame = g_anyActiveThisFrame;
        g_anyActiveThisFrame = false;
        g_lastFrame = frame;
    }
    g_anyActiveThisFrame = g_anyActiveThisFrame || active;
}

struct FieldPaint {
    ImRect box;
    bool active = false;
    float focus = 0.0f;
};

FieldPaint PaintFrame(const char* id, const ImRect& bounds, bool disabled) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const theme::Palette& c = theme::C();
    const float rounding = theme::M().radiusSm;

    const ImGuiID inputId = ImGui::GetID(id);
    const bool active = ImGui::GetActiveID() == inputId;
    const bool hovered = ImGui::IsMouseHoveringRect(bounds.Min, bounds.Max) && !disabled;

    const float focus = anim::Value(inputId, 4, active ? 1.0f : 0.0f,
                                    theme::Active().motion().hover);
    const float hover = anim::Value(inputId, 5, hovered ? 1.0f : 0.0f,
                                    theme::Active().motion().hover);

    const ImU32 fill = disabled ? c.surface
                                : theme::Mix(c.surfaceInset, c.surfaceRaised, hover * 0.45f);
    const ImU32 border = disabled
                             ? c.borderSubtle
                             : theme::Mix(theme::Mix(c.border, c.borderStrong, hover), c.accent,
                                          focus * 0.68f);

    draw::Rect(dl, bounds, fill, rounding);
    draw::RectOutline(dl, bounds, border, rounding);
    draw::FocusRing(dl, bounds, rounding, focus * 0.55f);

    FieldPaint paint;
    paint.box = bounds;
    paint.active = active;
    paint.focus = focus;
    return paint;
}

bool RunInput(const char* id, const ImRect& textBox, std::string& value, const char* placeholder,
              bool disabled, bool password, int maxLength) {
    InvisibleInputStyle style;
    type::Scoped font(type::Role::Body);

    ImGui::SetCursorScreenPos(
        ImVec2(textBox.Min.x, std::round(textBox.GetCenter().y - ImGui::GetFontSize() * 0.5f)));
    ImGui::SetNextItemWidth(std::max(1.0f, textBox.GetWidth()));

    ImGuiInputTextFlags flags = ImGuiInputTextFlags_NoUndoRedo * 0;
    if (password) {
        flags |= ImGuiInputTextFlags_Password;
    }
    if (disabled) {
        flags |= ImGuiInputTextFlags_ReadOnly;
    }

    bool changed = false;
    ImGui::BeginDisabled(disabled);
    if (placeholder != nullptr && *placeholder != '\0') {
        changed = ImGui::InputTextWithHint(id, placeholder, &value, flags);
    } else {
        changed = ImGui::InputText(id, &value, flags);
    }
    ImGui::EndDisabled();

    if (maxLength > 0 && static_cast<int>(value.size()) > maxLength) {
        value.resize(static_cast<size_t>(maxLength));
        changed = true;
    }

    MarkActive(ImGui::IsItemActive());
    if (ImGui::IsItemHovered()) {
        SetCursor(Cursor::Text);
    }
    return changed;
}

}  // namespace

float SearchFieldHeight() {
    return theme::M().controlMd;
}

bool SearchField(const char* id, const ImRect& bounds, std::string& value,
                 const SearchFieldOptions& options) {
    const theme::Metrics& m = theme::M();
    const theme::Palette& c = theme::C();
    const ImRect box = Snap(bounds);

    const FieldPaint paint = PaintFrame(id, box, options.disabled);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float padX = m.lg - 1.0f;
    ImRect content = Inset(box, padX, 0.0f);

    // Leading glyph brightens once the field has focus or content.
    const ImU32 glyph =
        theme::Mix(c.textTertiary, c.textSecondary, std::max(paint.focus, value.empty() ? 0.0f : 1.0f));
    icons::DrawCentered(dl, icons::Icon::Search,
                        ImVec2(content.Min.x + m.iconMd * 0.5f, box.GetCenter().y), m.iconMd,
                        glyph);
    content.Min.x += m.iconMd + m.md;

    bool changed = false;
    const bool showClear = options.showClearButton && !value.empty() && !options.disabled;
    if (showClear) {
        const float size = m.controlSm - 4.0f;
        const ImRect clearBox = RightCenter(content, ImVec2(size, size), 0.0f);
        content.Max.x = clearBox.Min.x - m.sm;
        IconButtonOptions clearOptions;
        clearOptions.size = ButtonSize::Small;
        clearOptions.circular = true;
        clearOptions.tooltip = "Clear";
        ImGui::PushID(id);
        if (IconButton("##clear", clearBox, icons::Icon::Close, clearOptions)) {
            value.clear();
            changed = true;
        }
        ImGui::PopID();
    } else if (options.showShortcutHint && value.empty()) {
        const char* hint = "/";
        const float width = std::round(m.xxl);
        const ImRect chip = RightCenter(content, ImVec2(width, m.controlSm - 6.0f));
        draw::Rect(dl, chip, c.surface, m.radiusXs);
        draw::RectOutline(dl, chip, c.borderSubtle, m.radiusXs);
        draw::TextIn(dl, type::Role::Caption, chip, c.textTertiary, hint, draw::Align::Center);
        content.Max.x = chip.Min.x - m.sm;
    }

    changed |= RunInput(id, content, value, options.placeholder, options.disabled, false, 0);
    return changed;
}

bool TextField(const char* id, const ImRect& bounds, std::string& value,
               const TextFieldOptions& options) {
    const theme::Metrics& m = theme::M();
    const ImRect box = Snap(bounds);

    PaintFrame(id, box, options.disabled);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    ImRect content = Inset(box, m.lg - 1.0f, 0.0f);
    if (options.leadingIcon != icons::Icon::None) {
        icons::DrawCentered(dl, options.leadingIcon,
                            ImVec2(content.Min.x + m.iconMd * 0.5f, box.GetCenter().y), m.iconMd,
                            theme::C().textTertiary);
        content.Min.x += m.iconMd + m.md;
    }

    return RunInput(id, content, value, options.placeholder, options.disabled, options.password,
                    options.maxLength);
}

bool AnyTextFieldActive() {
    return g_anyActiveThisFrame || g_anyActiveLastFrame;
}

}  // namespace rs::ui
