#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include "ui/theme/Icons.h"

namespace rs::ui {

struct ModalOptions {
    const char* title = "";
    const char* description = nullptr;
    icons::Icon icon = icons::Icon::None;
    float width = 0.0f;        // 0 selects a sensible default
    bool showCloseButton = true;
    bool closeOnEscape = true;
};

struct ModalFrame {
    bool open = false;
    ImRect body;    // content region for the caller
    ImRect footer;  // action row, already divided from the body
};

// Queues a modal to open. Safe to call from anywhere inside the frame.
void OpenModal(const char* id);
void CloseModal();

// `bodyHeight` and `footerHeight` are the caller's content heights; the modal
// adds its own header, dividers and padding.
ModalFrame BeginModal(const char* id, const ModalOptions& options, float bodyHeight,
                      float footerHeight);
void EndModal(const ModalFrame& frame);

}  // namespace rs::ui
