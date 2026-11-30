#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include "ui/components/Button.h"
#include "ui/theme/Icons.h"

namespace rs::ui {

struct IconButtonOptions {
    ButtonVariant variant = ButtonVariant::Ghost;
    ButtonSize size = ButtonSize::Medium;
    bool disabled = false;
    bool selected = false;
    bool circular = false;
    // Shown after a short hover delay. Every icon-only control needs one.
    const char* tooltip = nullptr;
};

float IconButtonSize(ButtonSize size);

bool IconButton(const char* id, const ImRect& bounds, icons::Icon icon,
                const IconButtonOptions& options = {});

}  // namespace rs::ui
