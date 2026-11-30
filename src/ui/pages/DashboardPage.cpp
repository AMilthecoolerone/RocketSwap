#include "ui/pages/DashboardPage.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

#include "app/Localization.h"
#include "ui/components/Button.h"
#include "ui/components/Panel.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/navigation/Navigation.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

void DrawLaunchPanel(ImRect& area, PageContext& context) {
    const auto& c = theme::C();
    const auto& m = theme::M();
    const char* summary = app::Tr("Prepare your local inventory, visual setup and overlays from one place.");

    ButtonOptions launch;
    launch.variant = ButtonVariant::Primary;
    launch.size = ButtonSize::Large;
    launch.leadingIcon = icons::Icon::Launch;
    launch.disabled = context.services.game->Status().running;
    const char* actionLabel = launch.disabled ? "Game running" : "Launch Rocket League";
    const float buttonWidth = ButtonWidth(actionLabel, launch);
    const float buttonHeight = ButtonHeight(launch.size);
    const float innerWidth = area.GetWidth() - m.xl * 2.0f;
    const bool stacked = innerWidth - buttonWidth - m.x3l < m.x6l * 5.0f;
    const float copyWidth = stacked ? innerWidth : innerWidth - buttonWidth - m.x3l;
    const float titleHeight = type::LineHeight(type::Role::Numeric);
    const float summaryHeight = draw::TextWrappedHeight(type::Role::ReadingBody, copyWidth, summary);
    const float copyHeight = titleHeight + m.sm + summaryHeight;
    const float rowHeight = stacked ? copyHeight + m.lg + buttonHeight : std::max(copyHeight, buttonHeight);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float scale = theme::Active().scale();
    const float panelHeight = std::max(std::ceil(rowHeight + m.xl * 2.0f), std::round(116.0f * scale));
    const ImRect panel = TakeTop(area, panelHeight);
    draw::Panel(dl, panel, c.surface, c.borderSubtle, m.radiusLg);

    const ImRect inner = Inset(panel, m.x3l, m.xl);
    ImRect copy = LeftCenter(inner, ImVec2(copyWidth, copyHeight));
    ImRect action = RightCenter(inner, ImVec2(buttonWidth, buttonHeight));
    if (stacked) {
        copy = Offset(copy, 0.0f, inner.Min.y - copy.Min.y);
        action = LeftCenter(inner, ImVec2(std::min(buttonWidth, innerWidth), buttonHeight));
        action = Offset(action, 0.0f, inner.Max.y - action.Max.y);
    }
    draw::TextIn(dl, type::Role::Numeric, TakeTop(copy, titleHeight), c.textPrimary, "Rocket League");
    SkipTop(copy, m.sm);
    draw::TextWrapped(dl, type::Role::ReadingBody, copy.Min, copyWidth, c.textSecondary, summary);
    if (Button("##dashLaunch", action, actionLabel, launch))
        context.state->Navigate(app::PageId::Launch);
}

struct Shortcut {
    app::PageId page;
    const char* description;
};

void DrawQuickAccess(ImRect& area, PageContext& context) {
    using app::PageId;
    static constexpr std::array shortcuts{
        Shortcut{PageId::ItemSwapping, "Browse the item catalogue"},
        Shortcut{PageId::EquipItems, "Equip items in your garage"},
        Shortcut{PageId::Titles, "Browse and customize titles"},
        Shortcut{PageId::CustomTextures, "Decals, balls and boost meters"},
        Shortcut{PageId::WorkshopMaps, "Browse community maps"},
        Shortcut{PageId::Miscellaneous, "Customize colors, camera and more"},
    };

    const auto& c = theme::C();
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    SectionHeading(TakeTop(area, SectionHeadingHeight("Quick access", nullptr, area.GetWidth())),
                   "Quick access", nullptr);
    SkipTop(area, m.lg);

    const GridSpec grid = ComputeGrid(area.GetWidth(), 248.0f * scale, m.lg, 1, 3);
    const float height = std::round(76.0f * scale);
    const int rows = (static_cast<int>(shortcuts.size()) + grid.columns - 1) / grid.columns;
    const ImRect tiles = TakeTop(area, rows * height + (rows - 1) * grid.gap);
    for (int i = 0; i < static_cast<int>(shortcuts.size()); ++i) {
        const Shortcut& shortcut = shortcuts[i];
        const float x = tiles.Min.x + (i % grid.columns) * (grid.cellWidth + grid.gap);
        const float y = tiles.Min.y + (i / grid.columns) * (height + grid.gap);
        const ImRect tile = Snap(ImRect(x, y, x + grid.cellWidth, y + height));

        ImGui::PushID(i);
        const Interaction hit = Interactive("##dashLink", tile);
        ImGui::PopID();
        if (!hit.visible) continue;
        if (hit.pressed) context.state->Navigate(shortcut.page);

        draw::Panel(dl, tile, theme::Mix(c.surface, c.surfaceHover, hit.hover),
                    theme::Mix(c.borderSubtle, c.accentBorder, hit.hover), m.radiusLg);
        draw::FocusRing(dl, tile, m.radiusLg, hit.focus);

        ImRect text = Inset(tile, m.lg, 0.0f);
        const float iconSize = m.x4l;
        const ImRect iconBox = LeftCenter(TakeLeft(text, iconSize), ImVec2(iconSize, iconSize));
        draw::Rect(dl, iconBox, c.accentSubtle, m.radiusSm);
        const NavEntry& entry = NavEntryFor(shortcut.page);
        const auto artwork = entry.imagePath ? context.Image(entry.imagePath) : platform::Texture{};
        if (artwork.valid())
            draw::ImageContain(dl, artwork.id, artwork.size, Inset(iconBox, m.md));
        else
            icons::DrawCentered(dl, entry.icon, iconBox.GetCenter(), m.iconMd, c.accent);

        const ImRect arrow = TakeRight(text, m.iconSm);
        icons::DrawCentered(dl, icons::Icon::ArrowRight, arrow.GetCenter(),
                            m.iconSm, theme::Mix(c.textTertiary, c.accent, hit.hover));
        text.Min.x += m.lg;
        text.Max.x -= m.md;
        const float labelHeight = type::LineHeight(type::Role::BodyStrong);
        const char* description = app::Tr(shortcut.description);
        const float descriptionHeight = std::min(std::round(type::LineHeight(type::Role::Caption)) * 2.0f,
            draw::TextWrappedHeight(type::Role::Caption, text.GetWidth(), description));
        text.Min.y = std::round(text.GetCenter().y - (labelHeight + descriptionHeight) * 0.5f);
        draw::TextIn(dl, type::Role::BodyStrong, TakeTop(text, labelHeight), c.textPrimary,
                     app::PageTitle(shortcut.page));
        const ImRect detail = TakeTop(text, descriptionHeight);
        dl->PushClipRect(detail.Min, detail.Max, true);
        draw::TextWrapped(dl, type::Role::Caption, detail.Min, detail.GetWidth(), c.textTertiary,
                          description);
        dl->PopClipRect();
    }
}

}  // namespace

void DashboardPage::Draw(const ImRect& content, PageContext& context) {
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##dashboardScroll", content.GetSize())) {
        EndScrollArea();
        return;
    }

    const auto& c = theme::C();
    const auto& m = theme::M();
    ImRect area = PageColumn(content.GetWidth());
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImRect titleRow = TakeTop(area, type::LineHeight(type::Role::PageTitle));
    draw::TextIn(dl, type::Role::PageTitle, titleRow, c.textPrimary, app::Tr("Welcome back"));
    SkipTop(area, m.xl);

    DrawLaunchPanel(area, context);
    SkipTop(area, m.x3l);
    DrawQuickAccess(area, context);
    SkipTop(area, m.x3l);
    publishedUpdates_.DrawCards(area);

    SkipTop(area, m.xl);
    draw::TextIn(dl, type::Role::Caption, TakeTop(area, type::LineHeight(type::Role::Caption)),
                 c.textTertiary, "RocketSwap — Made by nata & Storm", draw::Align::Left);

    SkipTop(area, PageBottomPadding());
    ReserveTo(area.Min.y);
    EndScrollArea();
    publishedUpdates_.DrawReader();
}

}  // namespace rs::ui
