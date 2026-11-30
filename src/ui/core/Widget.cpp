#include "ui/core/Widget.h"

#include "ui/core/Anim.h"
#include "ui/theme/Theme.h"

#include <algorithm>

namespace rs::ui {
namespace {

// Animation channels; keep unique per widget id.
constexpr int kChannelHover = 0;
constexpr int kChannelPress = 1;
constexpr int kChannelFocus = 2;

}  // namespace

Interaction Interactive(ImGuiID id, const ImRect& bounds, bool disabled, ImGuiButtonFlags flags) {
    Interaction result;
    result.id = id;
    result.bounds = bounds;
    result.disabled = disabled;

    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems) {
        return result;
    }

    ImGuiItemFlags extraFlags = 0;
    if (disabled) {
        extraFlags |= ImGuiItemFlags_Disabled;
    }
    // Cards and rows routinely have their own buttons drawn on top of them.
    // Allowing overlap makes the last item submitted — which is the one painted
    // on top — win the hover, so a button inside a clickable card works.
    ImGui::SetNextItemAllowOverlap();
    if (!ImGui::ItemAdd(bounds, id, nullptr, extraFlags)) {
        return result;
    }
    result.visible = true;

    bool hovered = false;
    bool held = false;
    const bool pressed = ImGui::ButtonBehavior(
        bounds, id, &hovered, &held, flags | ImGuiButtonFlags_PressedOnClick |
                                         ImGuiButtonFlags_MouseButtonLeft);

    if (!disabled) {
        result.hovered = hovered;
        result.held = held;
        result.pressed = pressed;
        result.doubleClicked = hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
        result.rightClicked = hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right);
        result.focused = ImGui::GetFocusID() == id && ImGui::GetCurrentContext()->NavCursorVisible;
    }

    const theme::Motion& motion = theme::Active().motion();
    result.hover = anim::Value(id, kChannelHover, result.hovered ? 1.0f : 0.0f, motion.hover);
    result.press = anim::Value(id, kChannelPress, result.held ? 1.0f : 0.0f, motion.press);
    result.focus = anim::Value(id, kChannelFocus, result.focused ? 1.0f : 0.0f, motion.hover);

    if (result.hovered && !disabled) {
        SetCursor(Cursor::Hand);
    }
    return result;
}

Interaction Interactive(const char* strId, const ImRect& bounds, bool disabled,
                        ImGuiButtonFlags flags) {
    return Interactive(ImGui::GetID(strId), bounds, disabled, flags);
}

Interaction Hoverable(const char* strId, const ImRect& bounds) {
    Interaction result;
    result.id = ImGui::GetID(strId);
    result.bounds = bounds;

    ImGuiWindow* window = ImGui::GetCurrentWindow();
    ImGui::SetNextItemAllowOverlap();
    if (window->SkipItems || !ImGui::ItemAdd(bounds, result.id)) {
        return result;
    }
    result.visible = true;
    result.hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_None);
    result.hover =
        anim::Value(result.id, kChannelHover, result.hovered ? 1.0f : 0.0f,
                    theme::Active().motion().hover);
    return result;
}

void SetCursor(Cursor cursor) {
    switch (cursor) {
        case Cursor::Hand: ImGui::SetMouseCursor(ImGuiMouseCursor_Hand); break;
        case Cursor::Text: ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput); break;
        case Cursor::ResizeEW: ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW); break;
        case Cursor::ResizeNS: ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS); break;
        case Cursor::Arrow:
        default: ImGui::SetMouseCursor(ImGuiMouseCursor_Arrow); break;
    }
}

void ReserveSpace(const ImVec2& size) {
    ImGui::Dummy(ImVec2(std::max(0.0f, size.x), std::max(0.0f, size.y)));
}

void ReserveTo(float bottomY) {
    const float current = ImGui::GetCursorScreenPos().y;
    if (bottomY > current) {
        ImGui::Dummy(ImVec2(0.0f, bottomY - current));
    }
}

}  // namespace rs::ui
