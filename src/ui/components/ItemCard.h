#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include "ui/theme/Icons.h"

namespace rs::ui {

struct ItemCardData {
    const char* name = "";
    const char* subtitle = nullptr;
    ImTextureID icon = ImTextureID_Invalid;
    ImVec2 iconSize{0.0f, 0.0f};
    unsigned int accentRgb = 0x8A949C;  // rarity tint
    unsigned int paintRgb = 0;
    bool painted = false;
    bool selected = false;
    bool equipped = false;
    bool disabled = false;
    icons::Icon fallbackIcon = icons::Icon::Cube;
};

struct ItemCardResult {
    bool clicked = false;
    bool doubleClicked = false;
    bool hovered = false;
};

// A square-ish grid tile. Height is driven by the caller so a row stays even.
float ItemCardHeight(float width);

ItemCardResult ItemCard(const char* id, const ImRect& bounds, const ItemCardData& data);

// Compact list variant used when the item view is switched to rows.
ItemCardResult ItemRow(const char* id, const ImRect& bounds, const ItemCardData& data,
                       const char* trailingText = nullptr);

}  // namespace rs::ui
