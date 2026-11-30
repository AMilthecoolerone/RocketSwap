#include "ui/pages/DashboardPage.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <windows.h>
#include <nlohmann/json.hpp>

#include "ui/components/Button.h"
#include "app/ChangelogService.h"
#include "app/Localization.h"
#include "ui/components/Modal.h"
#include "ui/components/Panel.h"
#include "ui/components/StatusBadge.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/navigation/Navigation.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {

void DashboardPage::Draw(const ImRect& content, PageContext& context) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##dashboardScroll", content.GetSize())) {
        EndScrollArea();
        return;
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImRect area = PageColumn(content.GetWidth());

    const backend::GameStatus& game = context.services.game->Status();

    // --- welcome ------------------------------------------------------------
    {
        ImRect hero = TakeTop(area, std::round(140.0f * scale));
        Surface(hero, SurfaceLevel::Raised, m.radiusXl);
        hero = Inset(hero, m.x3l, m.x3l);

        ButtonOptions launch;
        launch.variant = ButtonVariant::Primary;
        launch.size = ButtonSize::Medium;
        launch.leadingIcon = icons::Icon::Launch;
        const char* label = game.running ? "Game running" : "Launch Rocket League";
        launch.disabled = game.running;
        const float buttonWidth = ButtonWidth(label, launch);
        const float buttonHeight = ButtonHeight(launch.size);
        if (Button("##dashLaunch",
                   ImRect(hero.Max.x - buttonWidth, hero.GetCenter().y - buttonHeight * 0.5f,
                          hero.Max.x, hero.GetCenter().y + buttonHeight * 0.5f),
                   label, launch))
            context.state->Navigate(app::PageId::Launch);

        ImRect text(hero.Min.x, hero.Min.y, hero.Max.x - buttonWidth - m.x4l, hero.Max.y);
        ImRect titleBox = TakeTop(text, type::LineHeight(type::Role::Display));
        draw::TextIn(dl, type::Role::Display, titleBox, c.textPrimary, app::Tr("Welcome back"),
                     draw::Align::Left, true);
        SkipTop(text, m.xs);
        draw::TextWrapped(dl, type::Role::Body, text.Min, text.GetWidth(), c.textSecondary,
                          "Prepare your local inventory, visual setup and overlays from one place.");

    }
    SkipTop(area, m.lg);

    SkipTop(area, m.xl);

    publishedUpdates_.DrawCards(area);
    SkipTop(area, m.x4l);

    // --- quick access -------------------------------------------------------
    SectionHeading(
        TakeTop(area, SectionHeadingHeight("Quick access", nullptr, area.GetWidth()) + m.lg),
        "Quick access", nullptr);
    {
        struct Link { app::PageId page; const char* label; };
        static const Link links[] = {
            {app::PageId::ItemSwapping, "Items"},
            {app::PageId::Titles, "Titles"},
            {app::PageId::CustomTextures, "Custom Textures"},
            {app::PageId::WorkshopMaps, "Workshop Maps"},
            {app::PageId::Tracker, "Tracker"},
            {app::PageId::Overlays, "Overlays"},
        };
        const int count = static_cast<int>(std::size(links));
        const int columns = area.GetWidth() >= 900.0f * scale ? 3 : 2;
        const float gap = m.lg;
        const float w = (area.GetWidth() - gap * (columns - 1)) / columns;
        const float h = std::round(88.0f * scale);
        const int rows = (count + columns - 1) / columns;
        ImRect grid = TakeTop(area, h * rows + gap * (rows - 1));

        for (int i = 0; i < count; ++i) {
            const int col = i % columns, row = i / columns;
            const ImRect box(grid.Min.x + (w + gap) * col, grid.Min.y + (h + gap) * row,
                             grid.Min.x + (w + gap) * col + w, grid.Min.y + (h + gap) * row + h);
            char id[48];
            std::snprintf(id, sizeof(id), "##dashLink%d", i);
            const Interaction s = Interactive(id, Snap(box));
            const ImU32 tint = theme::Mix(c.textSecondary, c.accent, 0.65f + s.hover * 0.35f);
            draw::Panel(dl, s.bounds, theme::Mix(c.surface, c.surfaceHover, s.hover),
                        theme::Mix(c.borderSubtle, c.border, s.hover), m.radiusLg);
            draw::FocusRing(dl, s.bounds, m.radiusLg, s.focus);
            if (s.pressed) context.state->Navigate(links[i].page);

            ImRect in = Inset(s.bounds, m.xl, m.xl);
            const float badge = std::round(30.0f * scale);
            const ImRect badgeBox = LeftCenter(in, ImVec2(badge, badge));
            draw::Rect(dl, badgeBox, c.surfaceRaised, m.radiusSm);
            draw::RectOutline(dl, badgeBox, c.borderSubtle, m.radiusSm);
            const auto& navigation = NavEntryFor(links[i].page);
            const auto artwork = navigation.imagePath ? context.Image(navigation.imagePath) : platform::Texture{};
            if (artwork.valid()) draw::ImageContain(dl, artwork.id, artwork.size, Inset(badgeBox, m.sm), tint);
            else icons::DrawCentered(dl, navigation.icon, badgeBox.GetCenter(), m.iconMd, tint);

            ImRect textCol = in;
            textCol.Min.x = badgeBox.Max.x + m.lg;
            textCol.Max.x -= m.iconSm + m.sm;
            draw::TextIn(dl, type::Role::BodyStrong, textCol,
                         c.textPrimary, app::Tr(links[i].label), draw::Align::Left, true);
            icons::DrawCentered(dl, icons::Icon::ArrowRight,
                                ImVec2(in.Max.x - m.iconSm * 0.5f, in.GetCenter().y),
                                m.iconSm, theme::Mix(c.textTertiary, c.accent, s.hover));
        }
    }
    SkipTop(area, m.x4l);

    SkipTop(area, PageBottomPadding());
    ReserveTo(area.Min.y);
    EndScrollArea();

    publishedUpdates_.DrawReader();

}

}  // namespace rs::ui
