#include "ui/pages/TrackerPage.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "backend/RankProvider.h"
#include "ui/components/PageHeader.h"
#include "ui/components/Panel.h"
#include "ui/components/SegmentedControl.h"
#include "ui/components/StatusBadge.h"
#include "ui/components/Toast.h"
#include "ui/ConsoleLog.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

constexpr ImU32 kBlue = IM_COL32(53, 146, 255, 255);
constexpr ImU32 kOrange = IM_COL32(249, 115, 22, 255);
constexpr ImU32 kGoals = IM_COL32(110, 168, 254, 255);   // blue
constexpr ImU32 kAssists = IM_COL32(45, 212, 191, 255);  // teal
constexpr ImU32 kSaves = IM_COL32(167, 139, 250, 255);   // violet
constexpr ImU32 kShots = IM_COL32(255, 138, 79, 255);    // orange

std::string Int(int n) { return std::to_string(n); }

std::string ModeOf(const backend::LiveTrackerMatch& l) {
    if (!l.playlist.empty() && l.playlist != "Match") return l.playlist;
    int b = 0, o = 0;
    for (const auto& p : l.players) (p.team == 0 ? b : o)++;
    int t = std::max(b, o);
    return t >= 3 ? "3v3" : t == 2 ? "2v2" : "1v1";
}

backend::RankInfo RankFor(const backend::LiveTrackerMatch& l, const std::string& mode) {
    for (const auto& p : l.players)
        if (p.local) return backend::Ranks().Lookup(p.name, p.primaryId, mode);
    return {};
}

ImU32 RgbCol(unsigned rgb, int a = 255) {
    return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, a);
}

// A label / big value / caption stack, vertically centred in `col`.
void HeroStat(ImDrawList* dl, ImRect col, const char* label, type::Role valueRole,
              const std::string& value, ImU32 valueCol, const std::string& sub, ImU32 subCol) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float lblH = type::LineHeight(type::Role::Overline);
    const float valH = type::LineHeight(valueRole);
    const float subH = type::LineHeight(type::Role::Caption);
    const float total = lblH + m.xs + valH + m.xxs + subH;
    col.Min.y = std::round(col.GetCenter().y - total * 0.5f);
    draw::TextIn(dl, type::Role::Overline, TakeTop(col, lblH), c.textTertiary, label,
                 draw::Align::Left);
    SkipTop(col, m.xs);
    draw::TextIn(dl, valueRole, TakeTop(col, valH), valueCol, value.c_str(), draw::Align::Left,
                 false);
    SkipTop(col, m.xxs);
    draw::TextIn(dl, type::Role::Caption, TakeTop(col, subH), subCol, sub.c_str(), draw::Align::Left,
                 false);
}

void Hero(ImRect& area, const backend::SessionSummary& s, const backend::RankInfo& rank,
          const std::string& mode) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    ImRect card = TakeTop(area, std::round(140.0f * scale));
    draw::Rect(dl, card, c.surface, m.radiusMd);
    draw::RectOutline(dl, card, c.borderSubtle, m.radiusMd);
    ImRect in = Inset(card, m.x3l, m.xl);

    const int games = s.wins + s.losses;
    const int rate = games ? static_cast<int>(std::round(s.wins * 100.0 / games)) : 0;
    const float cw = in.GetWidth() / 4.0f;
    auto colAt = [&](int i) {
        const float pad = i == 0 ? 0.0f : m.xl;
        return ImRect(in.Min.x + cw * i + pad, in.Min.y, in.Min.x + cw * (i + 1), in.Max.y);
    };

    HeroStat(dl, colAt(0), "SESSION RECORD", type::Role::Display, Int(s.wins) + " - " + Int(s.losses),
             c.textPrimary, games ? (Int(games) + " matches played") : "No matches yet",
             c.textSecondary);

    HeroStat(dl, colAt(1), "WIN RATE", type::Role::Display, games ? (Int(rate) + "%") : "--",
             games ? c.success : c.textDisabled,
             games ? (Int(s.wins) + " W   -   " + Int(s.losses) + " L") : "", c.textSecondary);

    const bool haveRank = rank.loaded && rank.ranked && rank.mmr > 0;
    HeroStat(dl, colAt(2), "CURRENT RANK", type::Role::SectionTitle,
             haveRank ? rank.label : "Unranked", haveRank ? RgbCol(rank.rgb) : c.textDisabled,
             haveRank ? (Int(rank.mmr) + " MMR   -   " + mode) : "Play a ranked match to load",
             c.textSecondary);

    HeroStat(dl, colAt(3), "SESSION TIME", type::Role::Display, s.duration.empty() ? "--" : s.duration,
             c.textPrimary, s.goals ? (Int(s.goals) + " goals this session") : "this session",
             c.textSecondary);

    for (int i = 1; i < 4; ++i)
        draw::VDivider(dl, in.Min.x + cw * i, in.Min.y + m.sm, in.Max.y - m.sm, c.borderSubtle);
}

void StatTile(ImDrawList* dl, const ImRect& box, ImU32 dot, const char* label,
              const std::string& value, const std::string& sub) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    draw::Rect(dl, box, c.surface, m.radiusSm);
    draw::RectOutline(dl, box, c.borderSubtle, m.radiusSm);
    ImRect a = Inset(box, m.xl, m.lg);

    ImRect lr = TakeTop(a, type::LineHeight(type::Role::Overline));
    dl->AddCircleFilled(ImVec2(lr.Min.x + 3.5f * scale, lr.GetCenter().y), 3.5f * scale, dot);
    draw::Text(dl, type::Role::Overline, ImVec2(lr.Min.x + 15.0f * scale, lr.Min.y), c.textTertiary,
               label);
    SkipTop(a, m.sm);
    draw::TextIn(dl, type::Role::Numeric, TakeTop(a, type::LineHeight(type::Role::Numeric)),
                 c.textPrimary, value.c_str(), draw::Align::Left, false);
    SkipTop(a, m.xxs);
    draw::TextIn(dl, type::Role::Caption, a, c.textSecondary, sub.c_str(), draw::Align::Left, false);
}

void StatTiles(ImRect& area, const backend::SessionSummary& s) {
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const int games = s.wins + s.losses;
    const float h = std::round(104.0f * scale);
    const float w = (area.GetWidth() - m.lg * 3) / 4;
    ImRect r = TakeTop(area, h);

    auto per = [&](int total) {
        char b[24];
        std::snprintf(b, sizeof(b), "%.1f / game", games ? total * 1.0 / games : 0.0);
        return std::string(b);
    };
    const int acc = s.shots ? static_cast<int>(std::round(s.goals * 100.0 / s.shots)) : 0;

    StatTile(dl, ImRect(r.Min.x, r.Min.y, r.Min.x + w, r.Max.y), kGoals, "GOALS", Int(s.goals),
             per(s.goals));
    StatTile(dl, ImRect(r.Min.x + (w + m.lg), r.Min.y, r.Min.x + w * 2 + m.lg, r.Max.y), kAssists,
             "ASSISTS", Int(s.assists), per(s.assists));
    StatTile(dl, ImRect(r.Min.x + (w + m.lg) * 2, r.Min.y, r.Min.x + w * 3 + m.lg * 2, r.Max.y),
             kSaves, "SAVES", Int(s.saves), per(s.saves));
    StatTile(dl, ImRect(r.Min.x + (w + m.lg) * 3, r.Min.y, r.Max.x, r.Max.y), kShots, "SHOTS",
             Int(s.shots), s.shots ? (Int(acc) + "% scored") : per(s.shots));
}

void LiveStrip(ImRect& area, const backend::LiveTrackerMatch& l) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    ImRect strip = TakeTop(area, std::round(64.0f * scale));
    draw::Panel(dl, strip, c.surface, c.border, m.radiusMd);
    // Keep the fill inside the rounded silhouette. A rectangular gradient
    // painted over the panel leaked into its corners and covered its border.
    ImRect in = Inset(strip, m.x3l, m.md);

    BadgeOptions badge;
    badge.dot = true;
    badge.compact = true;
    badge.tone = BadgeTone::Success;
    StatusBadgeIn(LeftCenter(in, ImVec2(BadgeWidth("LIVE", badge), BadgeHeight(badge))), "LIVE",
                  badge);

    char score[24];
    std::snprintf(score, sizeof(score), "%d  -  %d", l.blueScore, l.orangeScore);
    draw::TextIn(dl, type::Role::SectionTitle, in, c.textPrimary, score, draw::Align::Center);

    char clock[16];
    if (l.overtime)
        std::snprintf(clock, sizeof(clock), "OT");
    else
        std::snprintf(clock, sizeof(clock), "%d:%02d", std::max(0, l.secondsRemaining) / 60,
                      std::max(0, l.secondsRemaining) % 60);
    draw::TextIn(dl, type::Role::Numeric, in, c.textPrimary, clock, draw::Align::Right);
    draw::TextIn(dl, type::Role::Caption,
                 ImRect(in.Min.x, in.Max.y - type::LineHeight(type::Role::Caption), in.Max.x,
                        in.Max.y),
                 c.textTertiary, ModeOf(l).c_str(), draw::Align::Right);
}

// A single aligned results table. Fixed columns, every cell vertically centred.
void Results(ImRect& area, const std::vector<backend::MatchRecord>& matches, size_t limit,
             const char* title) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const size_t n = std::min(matches.size(), limit);
    const float rowH = std::round(44.0f * scale);
    ImRect panel = TakeTop(area, std::round(58.0f * scale) + std::max<size_t>(n, 1) * rowH);
    draw::Rect(dl, panel, c.surface, m.radiusSm);
    draw::RectOutline(dl, panel, c.borderSubtle, m.radiusSm);
    ImRect a = Inset(panel, m.xl, m.lg);
    draw::TextIn(dl, type::Role::SectionTitle, TakeTop(a, type::LineHeight(type::Role::SectionTitle)),
                 c.textPrimary, title, draw::Align::Left);
    SkipTop(a, m.sm);

    if (!n) {
        draw::TextIn(dl, type::Role::Secondary, a, c.textTertiary,
                     "Your completed matches will appear here.", draw::Align::Center);
        return;
    }

    // Column geometry, measured once from the row width.
    const float resultW = std::round(88.0f * scale);   // dot + WIN/LOSS
    const float headW = std::round(150.0f * scale);    // playlist + score
    const float dateW = std::round(100.0f * scale);    // "12 min ago"

    for (size_t i = 0; i < n; ++i) {
        const auto& x = matches[i];
        const bool win = x.result == backend::MatchResult::Win;
        const bool drawn = x.result == backend::MatchResult::Draw;
        const ImU32 col = drawn ? c.textSecondary : win ? c.success : c.error;
        ImRect r = TakeTop(a, rowH);

        // 1) result — dot + word, centred.
        dl->AddCircleFilled(ImVec2(r.Min.x + 4.0f * scale, r.GetCenter().y), 4.0f * scale, col);
        draw::TextIn(dl, type::Role::Label,
                     ImRect(r.Min.x + 16.0f * scale, r.Min.y, r.Min.x + resultW, r.Max.y), col,
                     drawn ? "DRAW" : win ? "WIN" : "LOSS", draw::Align::Left);

        // 2) playlist + score.
        const float headX = r.Min.x + resultW;
        std::string head = x.playlist + "   " + x.score;
        draw::TextIn(dl, type::Role::BodyStrong, ImRect(headX, r.Min.y, headX + headW, r.Max.y),
                     c.textPrimary, head.c_str(), draw::Align::Left);

        // 4) date, right-aligned.
        const float dateX = r.Max.x - dateW;
        draw::TextIn(dl, type::Role::Caption, ImRect(dateX, r.Min.y, r.Max.x, r.Max.y),
                     c.textTertiary, x.when.c_str(), draw::Align::Right);

        // 3) per-match stats fill the middle.
        char perf[96];
        std::snprintf(perf, sizeof(perf), "%d G    %d A    %d Sv    %d Sh", x.goals, x.assists,
                      x.saves, x.shots);
        draw::TextIn(dl, type::Role::Caption,
                     ImRect(headX + headW + m.lg, r.Min.y, dateX - m.lg, r.Max.y), c.textSecondary,
                     perf, draw::Align::Left);

        if (i + 1 < n) draw::HDivider(dl, r.Min.x, r.Max.x, r.Max.y, c.borderSubtle);
    }
}

}  // namespace

void TrackerPage::Draw(const ImRect& content, PageContext& context) {
    auto& state = context.state->tracker;
    const theme::Metrics& m = theme::M();
    auto& t = *context.services.tracker;

    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##trackerRework", content.GetSize())) {
        EndScrollArea();
        return;
    }
    ImRect a = PageColumn(content.GetWidth());
    const float w = a.GetWidth();
    const bool trackerEnabled = t.Enabled();
    const char* description = trackerEnabled
        ? "Live match, session performance and results."
        : "Tracker is disabled. Previous session results remain available.";
    const std::vector<PageAction> actions = {{
        "##toggleTracker", trackerEnabled ? "Disable tracker" : "Enable tracker",
        icons::Icon::Tracker,
        trackerEnabled ? ButtonVariant::Danger : ButtonVariant::Primary,
        false,
        trackerEnabled ? "Stop match collection and tracker overlays"
                       : "Resume match collection and tracker overlays"}};
    const int action = PageHeader(TakeTop(a, PageHeaderHeight(description, w)),
                                  "Tracker", description, actions);
    if (action == 0) {
        const bool enable = !trackerEnabled;
        t.SetEnabled(enable);
        LogInfo("Tracker", enable ? "Tracker enabled by the user."
                                  : "Tracker disabled by the user.");
        PushToast(enable ? ToastTone::Success : ToastTone::Info,
                  enable ? "Tracker enabled" : "Tracker disabled",
                  enable ? "Match collection and tracker overlays are running."
                         : "Match collection and tracker overlays have stopped.");
    }
    const auto& live = t.Live();

    static const std::vector<std::string> views = {"Overview", "History"};
    if (context.requestedSection >= 0) state.viewIndex = context.requestedSection;
    state.viewIndex = std::clamp(state.viewIndex, 0, 1);
    SegmentedOptions o;
    o.compact = true;
    SegmentedControl("##trackerViews", TakeTop(a, SegmentedHeight(o)), views, state.viewIndex, o);
    SkipTop(a, m.xl);

    if (state.viewIndex == 0) {
        if (live.active) {
            LiveStrip(a, live);
            SkipTop(a, m.xl);
        }
        const std::string mode = ModeOf(live);
        Hero(a, t.Session(), RankFor(live, mode), mode);
        SkipTop(a, m.xl);
        StatTiles(a, t.Session());
        SkipTop(a, m.xl);
        Results(a, t.RecentMatches(), 6, "Recent results");
    } else {
        static const std::vector<std::string> modes = {"All matches", "1v1", "2v2", "3v3"};
        state.playlistIndex = std::clamp(state.playlistIndex, 0, 3);
        SegmentedOptions filter;
        filter.compact = true;
        SegmentedControl("##historyMode", TakeTop(a, SegmentedHeight(filter)), modes,
                         state.playlistIndex, filter);
        SkipTop(a, m.xl);
        std::vector<backend::MatchRecord> history;
        const std::string wanted = state.playlistIndex ? modes[state.playlistIndex] : "";
        for (const auto& match : t.RecentMatches())
            if (wanted.empty() || match.playlist == wanted) history.push_back(match);
        Results(a, history, 50,
                state.playlistIndex ? "Filtered match history" : "Complete match history");
    }

    SkipTop(a, PageBottomPadding());
    ReserveTo(a.Min.y);
    EndScrollArea();
}

}  // namespace rs::ui
