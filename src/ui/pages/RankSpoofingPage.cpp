#include "ui/pages/RankSpoofingPage.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <sstream>
#include <windows.h>

#include <nlohmann/json.hpp>

#include "ui/components/Button.h"
#include "ui/components/Dropdown.h"
#include "ui/components/PageHeader.h"
#include "ui/components/Panel.h"
#include "ui/components/SearchField.h"
#include "ui/components/Toast.h"
#include "ui/components/Tabs.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {
struct Playlist { const char* label; int id; };
constexpr std::array<Playlist, RankSpoofingPage::kPlaylistCount> kPlaylists{{
    {"1v1", 10}, {"2v2", 11}, {"3v3", 13}, {"2v2 Heatseeker", 38},
    {"3v3 Rumble", 28}, {"2v2 Hoops", 27}, {"3v3 Snow Day", 30}, {"3v3 Dropshot", 29}}};
struct Rank { const char* name; int mmr; };
constexpr std::array<Rank, 23> kRanks{{
    {"Unranked",0},{"Bronze I",180},{"Bronze II",250},{"Bronze III",320},
    {"Silver I",390},{"Silver II",460},{"Silver III",530},{"Gold I",600},
    {"Gold II",670},{"Gold III",740},{"Platinum I",820},{"Platinum II",900},
    {"Platinum III",980},{"Diamond I",1060},{"Diamond II",1140},{"Diamond III",1220},
    {"Champion I",1310},{"Champion II",1430},{"Champion III",1550},
    {"Grand Champion I",1660},{"Grand Champion II",1770},{"Grand Champion III",1880},
    {"Supersonic Legend",2000}}};

std::filesystem::path Local(const wchar_t* name) {
    wchar_t path[MAX_PATH]{}; GetEnvironmentVariableW(L"LOCALAPPDATA", path, MAX_PATH);
    return std::filesystem::path(path) / L"RocketSwapRS" / name;
}
// The rank renderer keeps every playlist here and draws all of them on each
// launch. rank-spoof.tsv only names the one playlist passed on its command line.
std::filesystem::path PlaylistState() { return Local(L"RankSpoofing/Backups/rank_spoofs.json"); }

int PlaylistIndex(int id) {
    for (size_t i = 0; i < kPlaylists.size(); ++i) if (kPlaylists[i].id == id) return static_cast<int>(i);
    return -1;
}

void WriteAtomically(const std::filesystem::path& path, const std::string& text) {
    std::filesystem::create_directories(path.parent_path());
    auto stage = path; stage += L".tmp";
    { std::ofstream out(stage, std::ios::binary | std::ios::trunc); out << text; out.flush();
      if (!out) throw std::runtime_error("Could not save rank settings"); }
    if (!MoveFileExW(stage.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code ignored; std::filesystem::remove(stage, ignored);
        throw std::runtime_error("Could not save rank settings");
    }
}

std::string RankLine(int tier, int mmr) {
    return std::string(kRanks[std::clamp(tier, 0, 22)].name) + "  \xC2\xB7  " + std::to_string(mmr) + " SR";
}
}

void RankSpoofingPage::Load() {
    if (loaded_) return; loaded_ = true;
    entries_ = {};
    int tsvActive = 0, tsvPlaylist = 11, tsvTier = 22, tsvMmr = 2000;
    {
        std::ifstream in(Local(L"rank-spoof.tsv")); std::string line;
        if (std::getline(in, line)) {
            std::istringstream parser(line); int reward = -1, wins = -1;
            if (parser >> tsvActive >> tsvPlaylist >> tsvTier >> tsvMmr) {
                parser >> reward; parser >> wins;
                reward_ = std::clamp(reward, -1, 8) + 1;
                wins_ = std::clamp(wins, -1, 10) + 1;
            } else { tsvActive = 0; }
        }
    }
    bool fromState = false;
    try {
        std::ifstream in(PlaylistState());
        if (in) {
            const auto state = nlohmann::json::parse(in);
            for (const auto& item : state.at("playlists")) {
                const int index = PlaylistIndex(item.value("playlistId", -1));
                if (index < 0) continue;
                entries_[index] = {true, std::clamp(item.value("rankTier", 22), 0, 22),
                                   std::clamp(item.value("mmr", 2000), 0, 5000)};
                fromState = true;
            }
        }
    } catch (...) {}
    // Settings saved before the playlist list existed hold one playlist only.
    if (!fromState && tsvActive == 1) {
        const int index = PlaylistIndex(tsvPlaylist);
        if (index >= 0) entries_[index] = {true, std::clamp(tsvTier, 0, 22), std::clamp(tsvMmr, 0, 5000)};
    }
    selected_ = 1;
    for (int i = 0; i < kPlaylistCount; ++i) if (entries_[i].set) { selected_ = i; break; }
    if (entries_[selected_].set) { tier_ = entries_[selected_].tier; mmr_ = entries_[selected_].mmr; }
}

void RankSpoofingPage::Save() {
    // Season rewards keep their own fields; every other field follows the playlist list.
    std::ifstream previous(Local(L"rank-spoof.tsv"));
    std::string row; std::getline(previous, row); previous.close();
    std::istringstream parser(row); int active=0, playlist=11, tier=22, mmr=2000, reward=-1, wins=-1;
    if (!(parser >> active >> playlist >> tier >> mmr)) { playlist=11; tier=22; mmr=2000; }
    parser >> reward;
    parser >> wins;
    if (rewardsOnly_) { reward = reward_ - 1; wins = wins_ - 1; }

    nlohmann::json playlists = nlohmann::json::array();
    active = 0;
    for (int i = 0; i < kPlaylistCount; ++i) {
        if (!entries_[i].set) continue;
        playlists.push_back({{"playlistId", kPlaylists[i].id}, {"rankTier", entries_[i].tier},
                             {"mmr", entries_[i].mmr}, {"spoofMedals", true}, {"spoofMmr", true}});
        if (!active) { active = 1; playlist = kPlaylists[i].id; tier = entries_[i].tier; mmr = entries_[i].mmr; }
    }
    WriteAtomically(PlaylistState(), nlohmann::json{{"version", 1}, {"playlists", playlists}}.dump(2));
    std::ostringstream out;
    out << active << '\t' << playlist << '\t' << tier << '\t' << mmr << '\t' << reward << '\t' << wins;
    WriteAtomically(Local(L"rank-spoof.tsv"), out.str());
}

bool RankSpoofingPage::Restore(PageContext& context) {
    restoreError_.clear();
    context.services.game->Refresh();
    if (context.services.game->Status().running) {
        restoreError_ = "Close Rocket League before restoring. No saved selections were changed."; return false;
    }
    const auto install = context.services.game->Status().installPath;
    if (install.empty()) { restoreError_ = "Rocket League's installation could not be found."; return false; }
    const auto cooked = std::filesystem::path(install) / L"TAGame" / L"CookedPCConsole";
    wchar_t exe[32768]{}; GetModuleFileNameW(nullptr, exe, 32768);
    const auto helper = std::filesystem::path(exe).parent_path() / L"assets/tools/rank/RocketSwap.RankSpoofBridge.exe";
    if (!std::filesystem::is_regular_file(helper)) {
        restoreError_ = "The rank restore helper is missing. Use Settings > Repair to restore it."; return false;
    }
    std::wstring command = L"\"" + helper.wstring() + L"\" restore \"" + cooked.wstring() + L"\"";
    command += restoreSeason_ ? L" season" : L" all";
    STARTUPINFOW si{sizeof(si)}; PROCESS_INFORMATION pi{};
    if (!CreateProcessW(helper.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, helper.parent_path().c_str(), &si, &pi)) {
        restoreError_ = "Windows could not start the rank restore helper. Restart RocketSwap and retry."; return false;
    }
    CloseHandle(pi.hThread);
    const DWORD wait = WaitForSingleObject(pi.hProcess, 20000);
    DWORD code = 1; if (wait == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    if (wait != WAIT_OBJECT_0) restoreError_ = "Restoration is still finishing. Wait a moment, then try again.";
    else if (code == 3) restoreError_ = "The original menu backup is missing. Verify Rocket League's files in its launcher.";
    else if (code == 4) restoreError_ = "Close Rocket League before restoring its menu files.";
    else if (code == 5) restoreError_ = "Rank preparation is stopping. Wait a moment, then restore again.";
    else if (code != 0) restoreError_ = "Could not restore the menu file. Check file permissions or verify the game in its launcher.";
    if (wait == WAIT_OBJECT_0 && code == 0) { loaded_=false; Load(); return true; }
    return false;
}

bool RankSpoofingPage::SaveRanks(const char* title, const std::string& body) {
    try { Save(); }
    catch (...) {
        PushToast(ToastTone::Error, "Rank display not saved", "Check that RocketSwap can write its settings.");
        loaded_ = false; Load(); return false;
    }
    PushToast(ToastTone::Success, title, body.c_str());
    return true;
}

void RankSpoofingPage::DrawSeasonRewards(const ImRect& content, PageContext& context) {
    const auto& c = theme::C(); const auto& m = theme::M();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##seasonRewards", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = PageColumn(content.GetWidth(), 720.0f * theme::Active().scale());
    ImRect panel = TakeTop(area, 310.0f * theme::Active().scale()); Surface(panel);
    ImRect inner = Inset(panel, m.x3l, m.xxl); auto* dl = ImGui::GetWindowDrawList();
    draw::TextIn(dl, type::Role::Label, TakeTop(inner, type::LineHeight(type::Role::Label)), c.textPrimary, "Season reward level");
    SkipTop(inner, m.lg);
    const std::vector<std::string> rewards{"Original", "Unranked", "Bronze", "Silver", "Gold", "Platinum", "Diamond", "Champion", "Grand Champion", "Supersonic Legend"};
    DropdownOptions options;
    Dropdown("##rewardLevel", TakeTop(inner, DropdownHeight()), rewards, reward_, options);
    SkipTop(inner, m.lg);
    draw::TextIn(dl, type::Role::Label, TakeTop(inner, type::LineHeight(type::Role::Label)), c.textPrimary, "Season reward wins");
    SkipTop(inner, m.md);
    std::vector<std::string> winChoices{"Original"};
    for (int i=0; i<=10; ++i) winChoices.push_back(std::to_string(i) + " / 10");
    Dropdown("##rewardWins", TakeTop(inner, DropdownHeight()), winChoices, wins_, options);
    SkipTop(inner, m.xl);
    draw::TextWrapped(dl, type::Role::Secondary, inner.Min, inner.GetWidth(), c.textSecondary,
                      "Local display only. Actual rewards and wins are unchanged. Save, then launch through RocketSwap.");
    SkipTop(area, m.xl); ButtonOptions apply; apply.variant=ButtonVariant::Primary;
    ImRect rewardActions = TakeTop(area, ButtonHeight(apply.size));
    ImRect restoreReward = TakeLeft(rewardActions, 210.0f * theme::Active().scale());
    rewardActions.Min.x += m.lg;
    ButtonOptions secondary;
    if (Button("##restoreRewardOnly", restoreReward, "Restore season rewards", secondary)) {
        restoreSeason_ = true;
        const bool ok = Restore(context); restoreSeason_ = false;
        PushToast(ok ? ToastTone::Success : ToastTone::Error, "Season rewards",
                  ok ? "Original season reward display restored." : restoreError_.c_str());
    }
    if (Button("##saveReward", rewardActions, "Save season reward", apply)) {
        try { Save(); PushToast(ToastTone::Success, "Season reward saved", "Ready for your next RocketSwap game launch."); }
        catch (...) { PushToast(ToastTone::Error, "Could not save", "Check settings file permissions."); }
    }
    ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea();
}

void RankSpoofingPage::Draw(const ImRect& bounds, PageContext& context) {
    Load();
    ImRect content = PageContentRect(bounds, theme::M().pageWideMaxWidth);
    PageHeader(TakeTop(content, PageHeaderHeight(app::PageDescription(app::PageId::RankSpoofing), content.GetWidth())),
               "Rank Spoofing", app::PageDescription(app::PageId::RankSpoofing));
    const std::vector<TabItem> tabs{{"Ranks", -1}, {"Season Rewards", -1}};
    if (context.requestedSection >= 0) tab_ = context.requestedSection;
    Tabs("##rankSubtabs", TakeTop(content, TabsHeight()), tabs, tab_);
    rewardsOnly_ = tab_ == 1;
    SkipTop(content, theme::M().xl);
    content.Max.y = bounds.Max.y - theme::M().pagePadY;
    if (rewardsOnly_) { DrawSeasonRewards(content, context); return; }

    const auto& c = theme::C(); const auto& m = theme::M(); const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##rankSpoofPlaylists", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = PageColumn(content.GetWidth(), std::round(980.0f * scale));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const auto emblem = [&](int tier, const ImRect& box, bool dimmed) {
        char image[32]; std::snprintf(image, sizeof(image), "ranks/%02d.png", std::clamp(tier, 0, 22));
        const auto texture = context.Image(image);
        if (texture.valid()) dl->AddImage(texture.id, box.Min, box.Max, ImVec2(0, 0), ImVec2(1, 1),
                                          dimmed ? IM_COL32(255, 255, 255, 70) : IM_COL32(255, 255, 255, 255));
    };

    int setCount = 0;
    for (const auto& entry : entries_) setCount += entry.set ? 1 : 0;

    // Summary bar: how many playlists are spoofed, and a way to clear them all.
    ButtonOptions secondary; secondary.leadingIcon = icons::Icon::None;
    const float barH = std::round(68.0f * scale);
    ImRect bar = TakeTop(area, barH); Surface(bar);
    ImRect barInner = Inset(bar, m.xl, m.md);
    ImRect restoreAll = RightCenter(barInner, ImVec2(std::round(150.0f * scale), ButtonHeight(secondary.size)));
    if (Button("##restoreAllRanks", restoreAll, "Restore all", secondary)) {
        const bool ok = Restore(context);
        PushToast(ok ? ToastTone::Success : ToastTone::Error, "Restore ranks",
                  ok ? "Every playlist shows your real rank again." : restoreError_.c_str());
    }
    barInner.Max.x = restoreAll.Min.x - m.xl;
    const std::string count = setCount == 0 ? "No playlists spoofed"
        : std::to_string(setCount) + " of " + std::to_string(kPlaylistCount) + " playlists spoofed";
    const float countH = type::LineHeight(type::Role::BodyStrong), noteH = type::LineHeight(type::Role::Caption);
    const float textTop = barInner.Min.y + (barInner.GetHeight() - countH - m.xs - noteH) * 0.5f;
    draw::Text(dl, type::Role::BodyStrong, ImVec2(barInner.Min.x, textTop), c.textPrimary, count.c_str());
    draw::Text(dl, type::Role::Caption, ImVec2(barInner.Min.x, textTop + countH + m.xs), c.textSecondary,
               "Every saved playlist applies together on your next RocketSwap launch.");
    SkipTop(area, m.xl);

    // Playlist list and editor sit side by side, or stack on narrow windows.
    const bool twoColumns = area.GetWidth() >= std::round(760.0f * scale);
    const float rowH = std::round(60.0f * scale), rowGap = std::round(4.0f * scale);
    const float listH = m.lg * 2 + type::LineHeight(type::Role::Overline) + m.md + kPlaylistCount * (rowH + rowGap);
    ButtonOptions primary; primary.variant = ButtonVariant::Primary; primary.leadingIcon = icons::Icon::Check;
    const float emblemSize = std::round(132.0f * scale);
    const float editorH = m.xxl * 2 + type::LineHeight(type::Role::Overline) + m.lg + emblemSize + m.md +
        type::LineHeight(type::Role::SectionTitle) + type::LineHeight(type::Role::Secondary) + m.xl +
        2 * (type::LineHeight(type::Role::Label) + m.sm + DropdownHeight() + m.lg) +
        ButtonHeight(primary.size) + m.md + ButtonHeight(secondary.size) + m.lg + type::LineHeight(type::Role::Caption) * 2;
    ImRect listBox, editorBox;
    if (twoColumns) {
        ImRect columns = TakeTop(area, std::max(listH, editorH));
        listBox = TakeLeft(columns, std::round(columns.GetWidth() * 0.52f));
        columns.Min.x += m.xl; editorBox = columns;
    } else {
        listBox = TakeTop(area, listH); SkipTop(area, m.xl); editorBox = TakeTop(area, editorH);
    }

    Surface(listBox);
    ImRect list = Inset(listBox, m.lg, m.lg);
    draw::TextIn(dl, type::Role::Overline, TakeTop(list, type::LineHeight(type::Role::Overline)), c.textTertiary, "PLAYLISTS");
    SkipTop(list, m.md);
    for (int i = 0; i < kPlaylistCount; ++i) {
        ImRect row = TakeTop(list, rowH); SkipTop(list, rowGap);
        const auto state = Interactive(("##rankPlaylist" + std::to_string(i)).c_str(), row);
        const bool selected = selected_ == i; const auto& entry = entries_[i];
        if (selected) { draw::Rect(dl, row, c.accentSubtle, m.radiusMd); draw::RectOutline(dl, row, c.accentBorder, m.radiusMd, 1.0f); }
        else if (state.hovered) draw::Rect(dl, row, c.surfaceHover, m.radiusMd);
        ImRect inner = Inset(row, m.md, std::round(6.0f * scale));
        const float art = inner.GetHeight();
        emblem(entry.set ? entry.tier : 0, TakeLeft(inner, art), !entry.set);
        inner.Min.x += m.md;
        const float labelH = type::LineHeight(type::Role::BodyStrong);
        const bool hasDetail = entry.set;
        const float top = inner.Min.y + (inner.GetHeight() - labelH - (hasDetail ? m.xs + noteH : 0.0f)) * 0.5f;
        draw::Text(dl, type::Role::BodyStrong, ImVec2(inner.Min.x, top), c.textPrimary, kPlaylists[i].label);
        if (hasDetail) {
            const std::string detail = RankLine(entry.tier, entry.mmr);
            draw::Text(dl, type::Role::Caption, ImVec2(inner.Min.x, top + labelH + m.xs), c.textSecondary,
                       draw::Truncate(type::Role::Caption, detail.c_str(), inner.GetWidth()).c_str());
        }
        if (state.pressed && !selected) {
            selected_ = i;
            if (entry.set) { tier_ = entry.tier; mmr_ = entry.mmr; }
        }
    }

    // Editor for the selected playlist.
    Surface(editorBox);
    ImRect editor = Inset(editorBox, m.xxl, m.xxl);
    const auto& current = entries_[selected_];
    const std::string heading = std::string("EDITING ") + kPlaylists[selected_].label;
    draw::TextIn(dl, type::Role::Overline, TakeTop(editor, type::LineHeight(type::Role::Overline)), c.textTertiary,
                 heading.c_str(), draw::Align::Center);
    SkipTop(editor, m.lg);
    emblem(tier_, CenterIn(TakeTop(editor, emblemSize), ImVec2(emblemSize, emblemSize)), false);
    SkipTop(editor, m.md);
    draw::TextIn(dl, type::Role::SectionTitle, TakeTop(editor, type::LineHeight(type::Role::SectionTitle)),
                 c.textPrimary, kRanks[tier_].name, draw::Align::Center);
    const std::string rating = std::to_string(mmr_) + " skill rating";
    draw::TextIn(dl, type::Role::Secondary, TakeTop(editor, type::LineHeight(type::Role::Secondary)),
                 c.textSecondary, rating.c_str(), draw::Align::Center);
    SkipTop(editor, m.xl);

    std::vector<std::string> ranks; for (const auto& value : kRanks) ranks.emplace_back(value.name);
    draw::TextIn(dl, type::Role::Label, TakeTop(editor, type::LineHeight(type::Role::Label)), c.textSecondary, "Displayed rank");
    SkipTop(editor, m.sm);
    const int oldTier = tier_;
    DropdownOptions rankOptions;
    Dropdown("##rankTier", TakeTop(editor, DropdownHeight()), ranks, tier_, rankOptions);
    if (tier_ != oldTier) mmr_ = kRanks[tier_].mmr;
    SkipTop(editor, m.lg);
    draw::TextIn(dl, type::Role::Label, TakeTop(editor, type::LineHeight(type::Role::Label)), c.textSecondary, "Skill rating");
    SkipTop(editor, m.sm);
    std::string mmrText = std::to_string(mmr_); TextFieldOptions field; field.placeholder = "0 - 5000"; field.maxLength = 4;
    if (TextField("##rankMmr", TakeTop(editor, SearchFieldHeight()), mmrText, field))
        try { mmr_ = std::clamp(std::stoi(mmrText), 0, 5000); } catch (...) {}
    SkipTop(editor, m.lg);

    const std::string saveLabel = std::string(current.set ? "Update " : "Save to ") + kPlaylists[selected_].label;
    if (Button("##saveRankPlaylist", TakeTop(editor, ButtonHeight(primary.size)), saveLabel.c_str(), primary)) {
        entries_[selected_] = {true, tier_, mmr_};
        SaveRanks("Rank display saved", std::string(kPlaylists[selected_].label) + " will show " + kRanks[tier_].name + " on your next launch.");
    }
    SkipTop(editor, m.md);
    ImRect secondaryRow = TakeTop(editor, ButtonHeight(secondary.size));
    ImRect allButton = TakeLeft(secondaryRow, (secondaryRow.GetWidth() - m.md) * 0.5f);
    secondaryRow.Min.x += m.md;
    if (Button("##rankApplyAll", allButton, "Apply to all", secondary)) {
        for (auto& entry : entries_) entry = {true, tier_, mmr_};
        SaveRanks("Rank display saved", std::string("Every playlist will show ") + kRanks[tier_].name + " on your next launch.");
    }
    ButtonOptions reset = secondary; reset.disabled = !current.set;
    if (Button("##rankResetPlaylist", secondaryRow, "Reset playlist", reset)) {
        entries_[selected_] = {};
        SaveRanks("Playlist reset", std::string(kPlaylists[selected_].label) + " will show your real rank on your next launch.");
    }
    SkipTop(editor, m.lg);
    draw::TextWrapped(dl, type::Role::Caption, editor.Min, editor.GetWidth(), c.textTertiary,
                      "Local visuals only. Your real rank and rewards are unchanged.");

    ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea();
}
}
