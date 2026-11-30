#include "ui/navigation/Sidebar.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

#include <shellapi.h>
#include <windows.h>

#include "app/Localization.h"
#include "ui/components/IconButton.h"
#include "ui/components/Toast.h"
#include "ui/components/Tooltip.h"
#include "ui/core/Anim.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/Widget.h"
#include "ui/navigation/Navigation.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

#ifndef ROCKETSWAP_DISPLAY_VERSION
#define ROCKETSWAP_DISPLAY_VERSION "2.6.0"
#endif

struct RowResult {
    bool pressed = false;
    ImRect bounds;
};

RowResult NavRow(const char* id, const ImRect& bounds, const NavEntry& entry, bool selected,
                 bool collapsed, PageContext& context) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();

    const Interaction state = Interactive(id, Snap(bounds));
    RowResult result;
    result.bounds = state.bounds;
    if (!state.visible) {
        return result;
    }
    result.pressed = state.pressed;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float rounding = m.radiusSm;

    // Selected rows are painted by the shared indicator so the fill can slide;
    // rows only draw their own hover wash.
    if (!selected && state.hover > 0.01f) {
        draw::Rect(dl, state.bounds, theme::WithAlpha(c.navHover, state.hover * 0.85f), rounding);
    }
    draw::FocusRing(dl, state.bounds, rounding, state.focus);

    const float on = anim::Value(state.id, 15, selected ? 1.0f : 0.0f,
                                 theme::Active().motion().selection);
    const ImU32 textColor = theme::Mix(theme::Mix(c.textSecondary, c.textPrimary, state.hover),
                                       c.textPrimary, on);
    const char* translatedLabel = app::PageTitle(entry.page);
    const ImVec2 iconCenter = collapsed ? state.bounds.GetCenter() :
        ImVec2(state.bounds.Min.x + m.lg + m.iconMd * 0.5f, state.bounds.GetCenter().y);
    const auto artwork = entry.imagePath ? context.Image(entry.imagePath) : platform::Texture{};
    const ImU32 iconColor = theme::Mix(c.textTertiary, c.accent, on);
    if (artwork.valid()) {
        const ImVec2 half(m.iconMd * 0.5f, m.iconMd * 0.5f);
        draw::ImageContain(dl, artwork.id, artwork.size, ImRect(iconCenter - half, iconCenter + half));
    } else {
        icons::DrawCentered(dl, entry.icon, iconCenter, m.iconMd, iconColor);
    }
    if (collapsed) {
        Tooltip(state, translatedLabel, entry.shortcut);
    } else {
        ImRect label = state.bounds;
        label.Min.x = iconCenter.x + m.iconMd * 0.5f + m.md;
        label.Max.x -= m.xl;
        draw::TextIn(dl, type::Role::NavItem, label, textColor, translatedLabel, draw::Align::Left);
    }
    return result;
}

}  // namespace

float SidebarWidth(const app::AppState& state) {
    const theme::Metrics& m = theme::M();
    return state.preferences.sidebarCollapsed ? m.sidebarCollapsedWidth : m.sidebarWidth;
}

void Sidebar(const ImRect& bounds, PageContext& context) {
    app::AppState& state = *context.state;
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    const bool collapsed = state.preferences.sidebarCollapsed;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    draw::Rect(dl, bounds, c.canvasDeep, 0.0f);
    draw::VDivider(dl, bounds.Max.x - m.borderWidth, bounds.Min.y, bounds.Max.y, c.borderSubtle);

    ImRect area = Inset(bounds, m.md, m.md, m.md, m.md);
    const float creditsHeight = collapsed ? 0.0f : (type::LineHeight(type::Role::Caption) + m.xs);
    const float footerHeight = m.controlSm + creditsHeight + m.lg;
    ImRect footer = TakeBottom(area, footerHeight);

    // --- primary navigation ------------------------------------------------
    // Compress rows first, then scroll only when the minimum window size
    // cannot fit every destination at a legible height.
    // Rows are drawn into a foreground channel so the sliding selection pill
    // can be painted behind them without a second layout pass.
    ImDrawListSplitter layers;
    layers.Split(dl, 2);
    layers.SetCurrentChannel(dl, 1);

    const std::vector<NavEntry>& entries = NavEntries();
    ImRect selectedRow;
    bool haveSelectedRow = false;

    const float groupHeight = collapsed ? m.lg : m.lg + type::LineHeight(type::Role::Caption) + m.xxs;
    float fixedSpace = 0.0f;
    for (const NavEntry& entry : entries)
        if (entry.group != nullptr) fixedSpace += groupHeight;
    const float gaps = m.xxs * static_cast<float>(entries.size());
    const float rowHeight = std::min(m.navItemHeight,
        std::max(std::round(27.0f * scale),
                 std::floor((area.GetHeight() - fixedSpace - gaps) /
                            static_cast<float>(entries.size()))));

    const float navigationHeight = fixedSpace + gaps + rowHeight * static_cast<float>(entries.size());
    const float scrollLimit = std::max(0.0f, navigationHeight - area.GetHeight());
    static float navigationScroll = 0.0f;
    static app::PageId previousPage = app::PageId::Dashboard;
    static float previousNavigationHeight = 0.0f;
    static float previousNavigationScale = 0.0f;
    const bool revealSelection = state.page != previousPage ||
        std::fabs(area.GetHeight() - previousNavigationHeight) > 0.5f ||
        std::fabs(scale - previousNavigationScale) > 0.01f;
    const ImRect navigationArea = area;
    navigationScroll = std::clamp(navigationScroll, 0.0f, scrollLimit);
    if (scrollLimit > 0.0f) {
        if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(area.Min, area.Max))
            navigationScroll = std::clamp(navigationScroll - ImGui::GetIO().MouseWheel *
                                         m.navItemHeight * 1.5f, 0.0f, scrollLimit);
        area.Max.x -= m.sm;
    }

    ImGui::PushClipRect(area.Min, area.Max, true);
    ImRect cursor = area;
    cursor.Min.y -= navigationScroll;
    cursor.Max.y = cursor.Min.y + navigationHeight;
    for (size_t i = 0; i < entries.size(); ++i) {
        const NavEntry& entry = entries[i];
        if (entry.group != nullptr) {
            ImRect heading = TakeTop(cursor, groupHeight);
            if (collapsed) {
                draw::HDivider(dl, heading.Min.x + m.md, heading.Max.x - m.md,
                               heading.GetCenter().y, c.borderSubtle);
            } else {
                heading.Min.y += m.lg;
                heading.Min.x += m.lg;
                draw::TextIn(dl, type::Role::Caption, heading, c.textTertiary,
                             app::Tr(entry.group), draw::Align::Left);
            }
        }

        const ImRect row = TakeTop(cursor, rowHeight);
        SkipTop(cursor, m.xxs);

        char id[48];
        std::snprintf(id, sizeof(id), "##nav%zu", i);
        const bool selected = state.page == entry.page;
        if (selected && revealSelection && scrollLimit > 0.0f) {
            if (row.Min.y < area.Min.y)
                navigationScroll = std::clamp(navigationScroll + row.Min.y - area.Min.y, 0.0f, scrollLimit);
            else if (row.Max.y > area.Max.y)
                navigationScroll = std::clamp(navigationScroll + row.Max.y - area.Max.y, 0.0f, scrollLimit);
        }
        const RowResult result = NavRow(id, row, entry, selected, collapsed, context);
        if (selected && result.bounds.Overlaps(area)) {
            selectedRow = result.bounds;
            haveSelectedRow = true;
        }
        if (result.pressed) {
            state.Navigate(entry.page);
        }
    }
    ImGui::PopClipRect();
    previousPage = state.page;
    previousNavigationHeight = navigationArea.GetHeight();
    previousNavigationScale = scale;
    if (scrollLimit > 0.0f) {
        ImS64 offset = static_cast<ImS64>(std::lround(navigationScroll));
        const ImRect track(navigationArea.Max.x - m.xs, navigationArea.Min.y,
                           navigationArea.Max.x, navigationArea.Max.y);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, IM_COL32(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, c.scrollbar);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, c.scrollbarHover);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, c.scrollbarHover);
        ImGui::ScrollbarEx(track, ImGui::GetID("##sidebarScroll"), ImGuiAxis_Y, &offset,
                           static_cast<ImS64>(navigationArea.GetHeight()),
                           static_cast<ImS64>(navigationHeight), ImDrawFlags_RoundCornersAll);
        ImGui::PopStyleColor(4);
        navigationScroll = std::clamp(static_cast<float>(offset), 0.0f, scrollLimit);
    }

    // Sidebar controls stay visible while the links scroll.
    {
        draw::HDivider(dl, footer.Min.x + m.lg, footer.Max.x - m.lg,
                       footer.Min.y, c.borderSubtle);
        SkipTop(footer, m.lg);
        const ImRect collapseRow = TakeTop(footer, m.controlSm);
        IconButtonOptions options;
        options.size = ButtonSize::Small;
        options.tooltip = collapsed ? "Expand sidebar" : "Collapse sidebar";
        const ImRect button =
            collapsed ? CenterIn(collapseRow, ImVec2(m.controlSm, m.controlSm))
                      : ImRect(collapseRow.Max.x - m.controlSm, collapseRow.Min.y,
                               collapseRow.Max.x, collapseRow.Max.y);
        if (IconButton("##collapse", button,
                       collapsed ? icons::Icon::ChevronRight : icons::Icon::ChevronLeft,
                       options)) {
            state.preferences.sidebarCollapsed = !state.preferences.sidebarCollapsed;
        }
        if (!collapsed) {
            ImRect label = collapseRow;
            label.Min.x += m.lg;
            label.Max.x = button.Min.x - m.md;
            draw::TextIn(dl, type::Role::Caption, label, c.textTertiary,
                         "v" ROCKETSWAP_DISPLAY_VERSION, draw::Align::Left);
            SkipTop(footer, m.xs);
            ImRect creditsRow = TakeTop(footer, type::LineHeight(type::Role::Caption));
            creditsRow.Min.x += m.lg;
            draw::TextIn(dl, type::Role::Caption, creditsRow, c.textTertiary,
                         "Made by nata & Storm", draw::Align::Left);
        }
    }

    // --- selection indicator, painted behind the rows ----------------------
    layers.SetCurrentChannel(dl, 0);
    if (haveSelectedRow) {
        const ImGuiID id = ImGui::GetID("##navIndicator");
        // Scrolled rows must not leave the indicator behind their labels.
        const float motion = scrollLimit > 0.0f ? 1000000.0f : theme::Active().motion().selection;
        const float y = anim::Value(id, 16, selectedRow.Min.y, motion);
        const float h = anim::Value(id, 17, selectedRow.GetHeight(), motion);
        const ImRect plate(selectedRow.Min.x, std::round(y), selectedRow.Max.x, std::round(y + h));
        dl->PushClipRect(navigationArea.Min, navigationArea.Max, true);
        draw::Rect(dl, plate, c.navSelected, m.radiusSm);
        const ImRect marker(plate.Min.x, plate.Min.y + m.sm,
                            plate.Min.x + m.focusRingWidth, plate.Max.y - m.sm);
        draw::Rect(dl, marker, c.navIndicator, m.radiusXs);
        dl->PopClipRect();
    }
    layers.Merge(dl);
}

}  // namespace rs::ui
