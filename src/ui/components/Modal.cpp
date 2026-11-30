#include "ui/components/Modal.h"
#include "app/Localization.h"

#include <algorithm>
#include <cmath>

#include "ui/components/IconButton.h"
#include "ui/core/Anim.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

float HeaderHeight(const ModalOptions& options, float width) {
    const theme::Metrics& m = theme::M();
    const float closeWidth = options.showCloseButton ? m.controlSm + m.lg : 0.0f;
    const float textWidth = std::max(m.x6l, width - m.xxl * 2.0f - closeWidth);
    float height = draw::TextWrappedHeight(type::Role::SectionTitle, textWidth, app::Tr(options.title));
    if (options.description != nullptr && *options.description != '\0')
        height += m.sm + draw::TextWrappedHeight(type::Role::Secondary, textWidth, app::Tr(options.description));
    return std::round(height + m.xl * 2.0f);

}

}  // namespace

void OpenModal(const char* id) {
    ImGui::OpenPopup(id);
}

void CloseModal() {
    ImGui::CloseCurrentPopup();
}

ModalFrame BeginModal(const char* id, const ModalOptions& options, float bodyHeight,
                      float footerHeight) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();

    const bool isOpen = ImGui::IsPopupOpen(id);
    const ImGuiID animId = ImGui::GetID(id);
    const float appear = anim::Value(animId, 13, isOpen ? 1.0f : 0.0f,
                                     theme::Active().motion().layer);

    // The scrim fades with the panel so dismissing never snaps to bare content.
    ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, theme::WithAlpha(c.scrim, appear));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, c.surface);
    ImGui::PushStyleColor(ImGuiCol_Border, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, m.radiusMd);

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float requestedWidth = options.width > 0.0f ? options.width : std::round(500.0f * scale);
    const float width = std::min(requestedWidth, viewport->Size.x - std::round(40.0f * scale));
    const float header = HeaderHeight(options, width);
    const float padX = m.xxl;
    const float bodyBlock = bodyHeight > 0.0f ? bodyHeight + m.lg * 2.0f : m.lg;
    const float footerBlock = footerHeight > 0.0f ? footerHeight + m.lg * 2.0f : 0.0f;
    const float total = header + bodyBlock + footerBlock;

    const float rise = (1.0f - anim::EaseOutCubic(appear)) * 12.0f * scale;
    ImGui::SetNextWindowSize(ImVec2(width, total));
    ImGui::SetNextWindowPos(
        ImVec2(std::round(viewport->Pos.x + (viewport->Size.x - width) * 0.5f),
               std::round(viewport->Pos.y + (viewport->Size.y - total) * 0.5f + rise)));

    ModalFrame frame;
    frame.open = ImGui::BeginPopupModal(id, nullptr,
                                        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                                            ImGuiWindowFlags_NoTitleBar |
                                            ImGuiWindowFlags_NoScrollbar |
                                            ImGuiWindowFlags_NoSavedSettings);
    if (!frame.open) {
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(3);
        return frame;
    }

    ImGuiWindow* window = ImGui::GetCurrentWindow();
    ImDrawList* dl = window->DrawList;
    const ImRect panel(window->Pos,
                       ImVec2(window->Pos.x + window->Size.x, window->Pos.y + window->Size.y));

    draw::Rect(dl, panel, c.surface, m.radiusMd);

    // --- header -----------------------------------------------------------
    ImRect headerRect(panel.Min.x, panel.Min.y, panel.Max.x, panel.Min.y + header);
    ImRect headerContent = Inset(headerRect, padX, m.xl);

    if (options.showCloseButton) {
        const float size = theme::M().controlSm;
        const ImRect closeBox(panel.Max.x - padX - size, panel.Min.y + m.xl,
                              panel.Max.x - padX, panel.Min.y + m.xl + size);
        IconButtonOptions closeOptions;
        closeOptions.size = ButtonSize::Small;
        closeOptions.tooltip = app::Tr("Close");
        if (IconButton("##modalClose", closeBox, icons::Icon::Close, closeOptions)) {
            ImGui::CloseCurrentPopup();
        }
        headerContent.Max.x = closeBox.Min.x - m.lg;
    }

    float y = headerContent.Min.y;
    y += draw::TextWrapped(dl, type::Role::SectionTitle, ImVec2(headerContent.Min.x, y),
                          headerContent.GetWidth(), c.textPrimary, app::Tr(options.title));
    if (options.description != nullptr && *options.description != '\0') {
        y += m.sm;
        draw::TextWrapped(dl, type::Role::Secondary, ImVec2(headerContent.Min.x, y),
                          headerContent.GetWidth(), c.textSecondary, app::Tr(options.description));
    }


    // --- body and footer --------------------------------------------------
    frame.body = ImRect(panel.Min.x + padX, headerRect.Max.y + m.lg, panel.Max.x - padX,
                        headerRect.Max.y + m.lg + bodyHeight);

    if (footerHeight > 0.0f) {
        const float footerTop = panel.Max.y - footerBlock;
        draw::HDivider(dl, panel.Min.x + padX, panel.Max.x - padX, footerTop, c.borderSubtle);
        frame.footer = ImRect(panel.Min.x + padX, footerTop + m.lg, panel.Max.x - padX,
                              panel.Max.y - m.lg);
    }

    if (options.closeOnEscape && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        ImGui::CloseCurrentPopup();
    }
    return frame;
}

void EndModal(const ModalFrame& frame) {
    if (frame.open) {
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        const ImRect panel(window->Pos,
            ImVec2(window->Pos.x + window->Size.x, window->Pos.y + window->Size.y));
        draw::RectOutline(window->DrawList, panel, theme::C().border,
                          theme::M().radiusMd);
        ImGui::EndPopup();
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(3);
    }
}

}  // namespace rs::ui
