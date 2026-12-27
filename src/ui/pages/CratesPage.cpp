#include "ui/pages/CratesPage.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string>

#include "ui/components/Button.h"
#include "ui/components/CratesModal.h"
#include "ui/components/PageHeader.h"
#include "ui/components/Panel.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
void CratesPage::Draw(const ImRect& content, PageContext& context) {
    const auto& c = theme::C();
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##cratesScroll", content.GetSize())) {
        EndScrollArea();
        return;
    }
    ImRect area = PageColumn(content.GetWidth(), 1040.0f * scale);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    PageHeader(TakeTop(area, PageHeaderHeight(nullptr, area.GetWidth())), "Crates", nullptr);
    SkipTop(area, m.xl);

    // The crates, what they are, and the two buttons.
    const float heroWidth = area.GetWidth() - m.x3l * 2.0f;
    const char* intro = "Open crates on our website, win titles and equip them in Rocket League. All other RocketSwap users "
                        "will see them! You get free keys every day, plus special event crates.";
    const char* eventNote = EventCrateNote();
    const float cratesHeight = std::round(std::clamp(heroWidth * 0.17f, 84.0f * scale, 160.0f * scale));
    const float headlineHeight = type::LineHeight(type::Role::NumericLarge);
    const float introHeight = draw::TextWrappedHeight(type::Role::ReadingBody, heroWidth, intro);
    const float eventHeight = eventNote ? m.sm + type::LineHeight(type::Role::BodyStrong) : 0.0f;
    ButtonOptions open;
    open.variant = ButtonVariant::Primary;
    open.size = ButtonSize::Large;
    open.trailingIcon = icons::Icon::ExternalLink;
    ButtonOptions titles;
    titles.size = ButtonSize::Large;
    titles.leadingIcon = icons::Icon::Titles;
    const float buttonHeight = ButtonHeight(ButtonSize::Large);
    const float openWidth = std::max(200.0f * scale, ButtonWidth("Open crates", open));
    const float titlesWidth = std::max(200.0f * scale, ButtonWidth("My crates titles", titles));
    const ImRect hero = TakeTop(area, m.x3l * 2.0f + cratesHeight + m.xl + headlineHeight + m.sm + introHeight +
                                          eventHeight + m.xl + buttonHeight);
    draw::Shadow(dl, hero, m.radiusXl, 14.0f * scale, 0.35f);
    Surface(hero, SurfaceLevel::Raised, m.radiusXl);
    draw::RectOutline(dl, hero, c.accentBorder, m.radiusXl);
    ImRect inner = Inset(hero, m.x3l);
    DrawCrateRow(TakeTop(inner, cratesHeight), context);
    SkipTop(inner, m.xl);
    ImRect headline = TakeTop(inner, headlineHeight);
    const char* first = "Win titles.";
    draw::TextIn(dl, type::Role::NumericLarge, headline, c.textPrimary, first, draw::Align::Left);
    headline.Min.x += draw::TextSize(type::Role::NumericLarge, first).x + m.md;
    draw::TextIn(dl, type::Role::NumericLarge, headline, c.accent, "Free for everyone.", draw::Align::Left);
    SkipTop(inner, m.sm);
    draw::TextWrapped(dl, type::Role::ReadingBody, TakeTop(inner, introHeight).Min, heroWidth, c.textSecondary, intro);
    if (eventNote) {
        SkipTop(inner, m.sm);
        draw::TextIn(dl, type::Role::BodyStrong, TakeTop(inner, eventHeight - m.sm), c.warning, eventNote, draw::Align::Left);
    }
    SkipTop(inner, m.xl);
    ImRect actions = TakeTop(inner, buttonHeight);
    if (Button("##openCrates", TakeLeft(actions, openWidth), "Open crates", open)) OpenCratesWebsite();
    actions.Min.x += m.md;
    if (Button("##openCratesTitles", TakeLeft(actions, titlesWidth), "My crates titles", titles)) {
        context.state->titles.activeTab = app::TitlesState::kCratesTab;
        context.state->Navigate(app::PageId::Titles);
    }

    // From a free key to a title in the game.
    struct Step { const char* title; const char* detail; };
    static constexpr Step steps[] = {
        {"Get free keys", "Sign in with Discord on rocketswap.dev/crates. You get new keys every day."},
        {"Open crates", "Every crate has its own titles. Trade up your duplicates for a rarer title."},
        {"Equip your title", "Connect the same Discord account in Titles, then pick a title under Crates titles."},
    };
    SkipTop(area, m.x3l);
    draw::TextIn(dl, type::Role::SectionTitle, TakeTop(area, type::LineHeight(type::Role::SectionTitle)),
                 c.textPrimary, "How it works", draw::Align::Left);
    SkipTop(area, m.md);
    const int columns = area.GetWidth() >= 680.0f * scale ? 3 : 1;
    const float gap = m.md;
    const float stepWidth = (area.GetWidth() - gap * static_cast<float>(columns - 1)) / static_cast<float>(columns);
    const float stepTextWidth = stepWidth - m.xl * 2.0f;
    const float numberHeight = type::LineHeight(type::Role::Numeric);
    const float stepTitleHeight = type::LineHeight(type::Role::BodyStrong);
    float detailHeight = 0.0f;
    for (const auto& step : steps)
        detailHeight = std::max(detailHeight, draw::TextWrappedHeight(type::Role::Body, stepTextWidth, step.detail));
    const float stepHeight = m.xl * 2.0f + numberHeight + m.sm + stepTitleHeight + m.xs + detailHeight;
    const int rows = (static_cast<int>(std::size(steps)) + columns - 1) / columns;
    const ImRect grid = TakeTop(area, stepHeight * static_cast<float>(rows) + gap * static_cast<float>(rows - 1));
    for (int i = 0; i < static_cast<int>(std::size(steps)); ++i) {
        const float x = grid.Min.x + static_cast<float>(i % columns) * (stepWidth + gap);
        const float y = grid.Min.y + static_cast<float>(i / columns) * (stepHeight + gap);
        const ImRect card(x, y, x + stepWidth, y + stepHeight);
        Surface(card, SurfaceLevel::Raised, m.radiusLg);
        ImRect text = Inset(card, m.xl);
        draw::TextIn(dl, type::Role::Numeric, TakeTop(text, numberHeight), c.accent,
                     std::to_string(i + 1).c_str(), draw::Align::Left);
        SkipTop(text, m.sm);
        draw::TextIn(dl, type::Role::BodyStrong, TakeTop(text, stepTitleHeight), c.textPrimary, steps[i].title, draw::Align::Left);
        SkipTop(text, m.xs);
        draw::TextWrapped(dl, type::Role::Body, text.Min, stepTextWidth, c.textSecondary, steps[i].detail);
    }

    SkipTop(area, m.lg);
    const char* note = "Keys can't be bought and have nothing to do with donations. Players who don't use RocketSwap "
                       "won't see these titles.";
    const float noteHeight = draw::TextWrappedHeight(type::Role::Caption, area.GetWidth(), note);
    draw::TextWrapped(dl, type::Role::Caption, TakeTop(area, noteHeight).Min, area.GetWidth(), c.textTertiary, note);

    SkipTop(area, PageBottomPadding());
    ReserveTo(area.Min.y);
    EndScrollArea();
}
}  // namespace rs::ui
