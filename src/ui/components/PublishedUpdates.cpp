#include "ui/components/PublishedUpdates.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <future>
#include <string>
#include <vector>

#include "app/ChangelogService.h"
#include "app/Localization.h"
#include "ui/components/Button.h"
#include "ui/components/Modal.h"
#include "ui/components/Panel.h"
#include "ui/components/StatusBadge.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

struct PublishedFeed {
    std::future<app::ChangelogResult> request;
    std::vector<app::ChangelogEntry> entries;
    std::string error;
    bool loading = false;
    bool loaded = false;

    void Refresh() {
        if (loading) return;
        loading = true;
        error.clear();
        request = std::async(std::launch::async, app::FetchPublishedChangelog);
    }
    void Poll() {
        if (!loading && !loaded) Refresh();
        if (!loading || !request.valid() ||
            request.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        app::ChangelogResult result = request.get();
        loading = false;
        loaded = true;
        if (result.success) {
            entries = std::move(result.entries);
            error.clear();
        } else {
            error = std::move(result.error);
        }
    }
};

PublishedFeed& Feed() {
    static PublishedFeed feed;
    return feed;
}

float SummaryHeight(const app::ChangelogEntry& entry, float width) {
    const auto& m = theme::M();
    float height = 0.0f;
    int shown = 0;
    for (const auto& line : entry.lines) {
        if (line.note) continue;
        if (shown == 3) break;
        height += (shown > 0 ? m.sm : 0.0f) +
                  draw::TextWrappedHeight(type::Role::Body, width, line.text.c_str());
        ++shown;
    }
    return height;
}

bool UpdateCard(const ImRect& card, const app::ChangelogEntry& u, int index) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    char id[48];
    std::snprintf(id, sizeof(id), "##update%d", index);
    const Interaction s = Interactive(id, Snap(card));

    draw::Panel(dl, s.bounds, theme::Mix(c.surface, c.surfaceHover, s.hover),
                theme::Mix(c.borderSubtle, c.accentBorder, s.hover), m.radiusLg);
    draw::FocusRing(dl, s.bounds, m.radiusLg, s.focus);

    ImRect in = Inset(s.bounds, m.xl, m.lg);

    // Title + MAJOR / MINOR badge.
    BadgeOptions badge;
    badge.compact = true;
    const bool prominent = u.badge == "LATEST" || u.badge == "MAJOR";
    badge.tone = prominent ? BadgeTone::Accent : BadgeTone::Info;
    const char* kind = u.badge.c_str();
    const float bw = BadgeWidth(kind, badge);
    ImRect titleRow =
        TakeTop(in, std::max(type::LineHeight(type::Role::CardTitle), BadgeHeight(badge)));
    StatusBadgeIn(ImRect(titleRow.Max.x - bw, titleRow.Min.y, titleRow.Max.x, titleRow.Max.y), kind,
                  badge);
    draw::TextIn(dl, type::Role::CardTitle,
                 ImRect(titleRow.Min.x, titleRow.Min.y, titleRow.Max.x - bw - m.md, titleRow.Max.y),
                 c.textPrimary, u.title.c_str(), draw::Align::Left);
    SkipTop(in, m.md);

    // Bottom row: date on the left, "Read full notes ->" on the right.
    ImRect bottom = TakeBottom(in, type::LineHeight(type::Role::Body));
    draw::TextIn(dl, type::Role::Caption, bottom, c.textTertiary, u.date.c_str(), draw::Align::Left);
    const float arrow = m.iconSm;
    const ImU32 readCol = theme::Mix(c.accent, c.accentHover, s.hover);
    icons::DrawCentered(dl, icons::Icon::ArrowRight,
                        ImVec2(bottom.Max.x - arrow * 0.5f, bottom.GetCenter().y), arrow, readCol);
    const ImVec2 rts = draw::TextSize(type::Role::Label, "Read full notes");
    draw::Text(dl, type::Role::Label,
               ImVec2(bottom.Max.x - arrow - m.sm - rts.x, bottom.GetCenter().y - rts.y * 0.5f),
               readCol, "Read full notes");
    in.Max.y = bottom.Min.y - m.md;

    // Numbered summary lines, clipped so nothing overlaps the bottom row.
    dl->PushClipRect(in.Min, in.Max, true);
    float y = in.Min.y;
    int shown = 0;
    for (const app::ChangelogLine& b : u.lines) {
        if (b.note) continue;
        if (y >= in.Max.y || shown >= 3) break;
        const float h = draw::TextWrappedHeight(type::Role::Body, in.GetWidth(), b.text.c_str());
        draw::TextWrapped(dl, type::Role::Body, ImVec2(in.Min.x, y), in.GetWidth(), c.textSecondary,
                          b.text.c_str());
        y += h + m.sm;
        ++shown;
    }
    dl->PopClipRect();
    return s.pressed;
}

}  // namespace

void PublishedUpdates::DrawCards(ImRect& area, std::size_t maximumEntries, bool allowRefresh) {
    auto& feed = Feed();
    feed.Poll();
    const auto& c = theme::C();
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImRect heading = TakeTop(area, ButtonHeight(ButtonSize::Small));
    if (allowRefresh) {
        ButtonOptions refresh;
        refresh.size = ButtonSize::Small;
        refresh.variant = ButtonVariant::Secondary;
        refresh.disabled = feed.loading;
        const char* label = feed.loading ? "Refreshing..." : "Refresh notes";
        ImRect action = TakeRight(heading, ButtonWidth(label, refresh));
        heading.Max.x -= m.lg;
        if (Button("##refreshPublishedUpdates", action, label, refresh)) {
            openUpdate_ = -1;
            feed.Refresh();
        }
    }
    draw::TextIn(dl, type::Role::SectionTitle, heading, c.textPrimary,
                 app::Tr("Latest updates"), draw::Align::Left);
    SkipTop(area, m.lg);

    if (feed.entries.empty()) {
        const ImRect status = TakeTop(area, std::round(96.0f * scale));
        Surface(status);
        ImRect text = Inset(status, m.xl, m.lg);
        if (!feed.loading && !feed.error.empty() && !allowRefresh) {
            ButtonOptions retry;
            retry.variant = ButtonVariant::Secondary;
            ImRect action = TakeRight(text, ButtonWidth("Retry", retry));
            action.Max.y = action.Min.y + ButtonHeight(retry.size);
            text.Max.x -= m.lg;
            if (Button("##retryPublishedUpdates", action, "Retry", retry)) feed.Refresh();
        }
        const char* message = feed.loading ? "Loading the published patch notes..." :
            feed.error.empty() ? "No published updates are available." : feed.error.c_str();
        draw::TextWrapped(dl, type::Role::Body, text.Min, text.GetWidth(), c.textSecondary, message);
        return;
    }
    if (!feed.error.empty()) {
        const std::string message = "Showing the last loaded notes. " + feed.error;
        const float height = draw::TextWrappedHeight(type::Role::Caption, area.GetWidth(), message.c_str());
        draw::TextWrapped(dl, type::Role::Caption, TakeTop(area, height).Min,
                         area.GetWidth(), c.textSecondary, message.c_str());
        SkipTop(area, m.lg);
    }
    const std::size_t count = std::min(maximumEntries, feed.entries.size());
    const int columns = count > 1 && area.GetWidth() >= 720.0f * scale ? 2 : 1;
    const float gap = m.md;
    const float cardWidth = (area.GetWidth() - gap * (columns - 1)) / columns;
    const float chromeHeight = m.lg * 2.0f + m.md * 2.0f + type::LineHeight(type::Role::Body) +
        std::max(type::LineHeight(type::Role::CardTitle), BadgeHeight(BadgeOptions{.compact = true}));
    float tallest = 0.0f;
    for (std::size_t i = 0; i < count; ++i)
        tallest = std::max(tallest, SummaryHeight(feed.entries[i], cardWidth - m.xl * 2.0f));
    const float cardHeight = std::round(std::clamp(tallest + chromeHeight, 140.0f * scale, 206.0f * scale));
    const std::size_t rows = (count + columns - 1) / columns;
    ImRect grid = TakeTop(area, cardHeight * rows + gap * (rows - 1));
    for (std::size_t i = 0; i < count; ++i) {
        const float x = grid.Min.x + (cardWidth + gap) * (i % columns);
        const float y = grid.Min.y + (cardHeight + gap) * (i / columns);
        if (UpdateCard(ImRect(x, y, x + cardWidth, y + cardHeight), feed.entries[i], static_cast<int>(i))) {
            openUpdate_ = static_cast<int>(i);
            openRequested_ = true;
        }
    }
}

void PublishedUpdates::DrawReader() {
    const auto& feed = Feed();
    const auto& c = theme::C();
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    if (openRequested_) {
        OpenModal("##updateReader");
        openRequested_ = false;
    }
    // --- full changelog reader ---------------------------------------------
    if (openUpdate_ >= 0 && openUpdate_ < static_cast<int>(feed.entries.size())) {
        const app::ChangelogEntry& u = feed.entries[static_cast<size_t>(openUpdate_)];
        ModalOptions options;
        options.title = u.title.c_str();
        options.description = u.date.c_str();
        options.width = std::round(660.0f * scale);

        const float bodyHeight = std::round(430.0f * scale);
        const ModalFrame frame =
            BeginModal("##updateReader", options, bodyHeight, ButtonHeight(ButtonSize::Medium));
        if (frame.open) {
            ImRect body = frame.body;
            ImGui::SetCursorScreenPos(body.Min);
            if (BeginScrollArea("##updateBody", body.GetSize())) {
                ImDrawList* mdl = ImGui::GetWindowDrawList();
                const ImVec2 origin = ImGui::GetCursorScreenPos();
                const float wrapW = body.GetWidth() - m.xl;
                float y = origin.y;

                BadgeOptions badge;
                badge.compact = true;
                badge.tone = (u.badge == "LATEST" || u.badge == "MAJOR")
                    ? BadgeTone::Accent : BadgeTone::Info;
                StatusBadge(ImVec2(origin.x, y), u.badge.c_str(), badge);
                y += BadgeHeight(badge) + m.lg;

                for (const app::ChangelogLine& b : u.lines) {
                    if (b.note) {
                        const float bar = 2.0f * scale;
                        const float w = wrapW - bar - m.md;
                        const float h = draw::TextWrappedHeight(type::Role::Caption, w, b.text.c_str());
                        draw::Rect(mdl, ImRect(origin.x, y, origin.x + bar, y + h),
                                   theme::WithAlpha(c.accent, 0.5f), bar * 0.5f);
                        draw::TextWrapped(mdl, type::Role::Caption, ImVec2(origin.x + bar + m.md, y),
                                          w, c.textTertiary, b.text.c_str());
                        y += h + m.lg;
                    } else {
                        const float h = draw::TextWrappedHeight(type::Role::Body, wrapW, b.text.c_str());
                        draw::TextWrapped(mdl, type::Role::Body, ImVec2(origin.x, y), wrapW,
                                          c.textSecondary, b.text.c_str());
                        y += h + m.lg;
                    }
                }
                ReserveSpace(ImVec2(wrapW, y - origin.y));
            }
            EndScrollArea();

            ButtonOptions close;
            close.variant = ButtonVariant::Primary;
            const float cw = std::max(ButtonWidth("Close", close), 96.0f * scale);
            if (Button("##closeUpdate",
                       ImRect(frame.footer.Max.x - cw, frame.footer.Min.y, frame.footer.Max.x,
                              frame.footer.Max.y),
                       "Close", close)) {
                CloseModal();
                openUpdate_ = -1;
            }
        }
        EndModal(frame);
    }
}

}  // namespace rs::ui
