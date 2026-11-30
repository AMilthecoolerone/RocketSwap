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

bool DividerBefore(app::PageId page) {
    using app::PageId;
    switch (page) {
        case PageId::ItemSwapping:
        case PageId::WorkshopMaps:
        case PageId::Miscellaneous:
        case PageId::Launch:
            return true;
        default:
            return false;
    }
}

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
    const float rounding = m.radiusMd;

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
    const ImVec2 iconCenter=collapsed ? state.bounds.GetCenter() : ImVec2(state.bounds.Min.x+m.lg+m.iconLg*.5f,state.bounds.GetCenter().y);
    const auto artwork=entry.imagePath ? context.Image(entry.imagePath) : platform::Texture{};
    const auto iconColor=selected ? c.accent : c.textSecondary;
    if(artwork.valid()) {
        const ImRect iconBox(iconCenter.x-m.iconLg*.5f,iconCenter.y-m.iconLg*.5f,iconCenter.x+m.iconLg*.5f,iconCenter.y+m.iconLg*.5f);
        draw::ImageContain(dl,artwork.id,artwork.size,iconBox,iconColor);
    } else icons::DrawCentered(dl,entry.icon,iconCenter,m.iconLg,iconColor);
    if (collapsed) {
        Tooltip(state, translatedLabel, entry.shortcut);
    } else {
        ImRect label = state.bounds;
        label.Min.x += m.lg+m.iconLg+m.lg;
        label.Max.x -= m.md;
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
    const bool compactNavigation = bounds.GetHeight() < 680.0f * scale;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    draw::Rect(dl, bounds, c.canvasDeep, 0.0f);
    draw::VDivider(dl, bounds.Max.x - m.borderWidth, bounds.Min.y, bounds.Max.y, c.borderSubtle);

    ImRect area = Inset(bounds, collapsed ? m.md : m.md, 0.0f, m.md, 0.0f);

    // --- brand ------------------------------------------------------------
    const float brandHeight = bounds.GetHeight() < 730.0f * scale ? 64.0f : 72.0f;
    const ImRect brand = TakeTop(area, std::round(brandHeight * scale));
    {
        const float mark = std::round(30.0f * scale);
        const float markWidth = mark;
        const ImRect markBox = collapsed
                                   ? CenterIn(brand, ImVec2(markWidth, mark))
                                   : LeftCenter(brand, ImVec2(markWidth, mark), m.lg);
        const platform::Texture logo = context.Image("images/logo.png");
        if (logo.valid()) {
            draw::ImageCover(dl, logo.id, logo.size, markBox, m.radiusSm);
        } else {
            draw::Rect(dl, markBox, c.accent, m.radiusSm);
            draw::TextIn(dl, type::Role::BodyStrong, markBox, c.textPrimary, "R", draw::Align::Center);
        }

        if (!collapsed) {
            ImRect nameBox = brand;
            nameBox.Min.x = markBox.Max.x + m.md;
            nameBox.Max.x -= m.md;
            const float nameH = type::LineHeight(type::Role::BodyStrong);
            const float ty = std::round(nameBox.GetCenter().y - nameH * 0.5f);
            draw::TextIn(dl, type::Role::BodyStrong,
                         ImRect(nameBox.Min.x, ty, nameBox.Max.x, ty + nameH), c.textPrimary,
                         "rocketswap.dev", draw::Align::Left);
            draw::HDivider(dl, brand.Min.x + m.sm, brand.Max.x - m.sm,
                           brand.Max.y - m.borderWidth, c.borderSubtle);
        }
    }

    // Reserve the version label above the game status row.
    const float versionHeight = collapsed ? 0.0f : m.controlSm;
    const float footerHeight = std::round(versionHeight + m.sm + m.controlSm + m.xl);
    ImRect footer = TakeBottom(area, footerHeight);
    SkipTop(area, m.sm);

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

    const float dividerSpace = std::round(9.0f * scale);
    const float systemDividerSpace = std::round(17.0f * scale);
    float fixedSpace = 0.0f;
    const char* measuredGroup = nullptr;
    for (size_t i = 0; i < entries.size(); ++i) {
        if (i > 0 && DividerBefore(entries[i].page))
            fixedSpace += entries[i].page == app::PageId::Launch
                ? systemDividerSpace : dividerSpace;
        if (entries[i].group != nullptr && entries[i].group != measuredGroup) {
            measuredGroup = entries[i].group;
            if (collapsed || compactNavigation) {
                if (i > 0) fixedSpace += m.md;
            } else {
                if (i > 0) fixedSpace += m.sm;
                fixedSpace += type::LineHeight(type::Role::Overline) + m.xxs;
            }
        }
    }
    const float gaps = m.xxs * static_cast<float>(entries.size());
    const float rowHeight = std::min(m.navItemHeight,
        std::max(std::round(22.0f * scale),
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
    const char* lastGroup = nullptr;
    for (size_t i = 0; i < entries.size(); ++i) {
        const NavEntry& entry = entries[i];
        if (i > 0 && DividerBefore(entry.page)) {
            const float space = entry.page == app::PageId::Launch
                ? systemDividerSpace : dividerSpace;
            const float y = cursor.Min.y + space * 0.5f;
            if (!collapsed)
                draw::HDivider(dl, cursor.Min.x + m.lg, cursor.Max.x - m.lg, y,
                               theme::WithAlpha(c.borderSubtle, 0.72f));
            SkipTop(cursor, space);
        }
        if (entry.group != nullptr && entry.group != lastGroup) {
            lastGroup = entry.group;
            if (collapsed || compactNavigation) {
                if (i > 0) SkipTop(cursor, m.md);
            } else {
                if (i > 0) SkipTop(cursor, m.sm);
                const ImRect header = TakeTop(cursor, type::LineHeight(type::Role::Overline));
                draw::TextIn(dl, type::Role::Overline,
                             ImRect(header.Min.x + m.lg, header.Min.y, header.Max.x - m.md, header.Max.y),
                             c.textTertiary, entry.group, draw::Align::Left);
                SkipTop(cursor, m.xxs);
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

    // --- footer: version, status and collapse ---------------------
    {
        draw::HDivider(dl, footer.Min.x + m.lg, footer.Max.x - m.lg,
                       footer.Min.y, c.borderSubtle);
        SkipTop(footer, m.sm);
        if (!collapsed) {
            const ImRect versionBox = TakeTop(footer, versionHeight);
            const std::string version = std::string("v") + ROCKETSWAP_DISPLAY_VERSION;
            draw::TextIn(dl, type::Role::Caption, versionBox, c.textDisabled,
                         version.c_str(), draw::Align::Center);
        }
        SkipTop(footer, m.sm);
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
            const backend::GameStatus& status = context.services.game->Status();
            ImRect label = collapseRow;
            label.Min.x += m.lg;
            label.Max.x = button.Min.x - m.md;
            const float dot = std::round(6.0f * scale);
            const ImU32 tint = status.running ? c.success : status.installed ? c.warning : c.textDisabled;
            dl->AddCircleFilled(ImVec2(label.Min.x + dot * 0.5f, label.GetCenter().y), dot * 0.5f,
                                tint, 12);
            label.Min.x += dot + m.sm;
            draw::TextIn(dl, type::Role::Caption, label, c.textTertiary,
                         status.running ? "Game running"
                                        : status.installed ? "Game idle" : "Game not detected",
                         draw::Align::Left);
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
        const ImRect pill(selectedRow.Min.x, std::round(y), selectedRow.Max.x,
                          std::round(y + h));

        draw::Rect(dl, pill, c.navSelected, m.radiusSm);
        draw::RectOutline(dl, pill, theme::Mix(c.borderSubtle, c.accentBorder, 0.22f), m.radiusSm);
        const float rail = std::max(2.0f, std::round(2.0f * scale));
        dl->AddRectFilled(ImVec2(pill.Min.x + m.xs, pill.Min.y + pill.GetHeight() * 0.28f),
                          ImVec2(pill.Min.x + m.xs + rail, pill.Max.y - pill.GetHeight() * 0.28f), c.accent,
                          rail * 0.5f);
    }
    layers.Merge(dl);
}

}  // namespace rs::ui
