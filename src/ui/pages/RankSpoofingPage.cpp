#include "ui/pages/RankSpoofingPage.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <sstream>
#include <windows.h>

#include "ui/components/Button.h"
#include "ui/components/Dropdown.h"
#include "ui/components/PageHeader.h"
#include "ui/components/Panel.h"
#include "ui/components/SearchField.h"
#include "ui/components/Toast.h"
#include "ui/components/Toggle.h"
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
constexpr std::array<Playlist, 8> kPlaylists{{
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
}

void RankSpoofingPage::Load() {
    if (loaded_) return; loaded_ = true;
    std::ifstream in(Local(L"rank-spoof.tsv")); std::string line;
    if (!std::getline(in, line)) return;
    std::vector<std::string> fields; size_t start = 0;
    while (true) { const size_t tab = line.find('\t', start); fields.push_back(line.substr(start, tab == std::string::npos ? tab : tab - start)); if (tab == std::string::npos) break; start = tab + 1; }
    if (fields.size() < 4) return;
    try {
        enabled_ = fields[0] == "1"; const int playlistId = std::stoi(fields[1]);
        for (size_t i = 0; i < kPlaylists.size(); ++i) if (kPlaylists[i].id == playlistId) playlist_ = static_cast<int>(i);
        tier_ = std::clamp(std::stoi(fields[2]), 0, 22); mmr_ = std::clamp(std::stoi(fields[3]), 0, 5000);
        if (fields.size() >= 5) reward_ = std::clamp(std::stoi(fields[4]), -1, 8) + 1;
        wins_ = fields.size() >= 6 ? std::clamp(std::stoi(fields[5]), -1, 10) + 1 : 0;
    } catch (...) {}
}

void RankSpoofingPage::Save() {
    // Each tab owns its fields; preserve changes saved by the other tab.
    std::ifstream previous(Local(L"rank-spoof.tsv"));
    std::string row; std::getline(previous, row); previous.close();
    std::istringstream parser(row); int active=0, playlist=11, tier=22, mmr=2000, reward=-1, wins=-1;
    if (!(parser >> active >> playlist >> tier >> mmr)) { active=0; playlist=11; tier=22; mmr=2000; }
    parser >> reward;
    parser >> wins;
    if (rewardsOnly_) { reward = reward_ - 1; wins = wins_ - 1; }
    else { active=enabled_ ? 1 : 0; playlist=kPlaylists[playlist_].id; tier=tier_; mmr=mmr_; }
    std::filesystem::create_directories(Local(L"rank-spoof.tsv").parent_path());
    std::ofstream out(Local(L"rank-spoof.tsv"), std::ios::trunc);
    out << active << '\t' << playlist << '\t' << tier << '\t' << mmr << '\t' << reward << '\t' << wins;
    out.flush();
    if (!out) throw std::runtime_error("Could not save rank settings");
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
    command += restoreChoice_ == 0 ? L" all" : restoreChoice_ == 9 ? L" season" : L" " + std::to_wstring(kPlaylists[restoreChoice_-1].id);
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

#if 0
void RankSpoofingPage::Draw(const ImRect& content, PageContext& context) {
    Load(); const auto& c = theme::C(); const auto& m = theme::M(); const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min); if (!BeginScrollArea("##rankSpoof", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = PageColumn(content.GetWidth(), theme::M().pageWideMaxWidth); const float width = area.GetWidth();
    std::vector<PageAction> actions{{"restoreRanks", "Restore", icons::Icon::None, ButtonVariant::Secondary, false, "Restore original rank visuals"}};
    if (PageHeader(TakeTop(area, PageHeaderHeight(app::PageDescription(app::PageId::RankSpoofing), width)),
                   "Rank Spoofing", "Choose a playlist and the local rank shown in your menu.", actions) == 0) {
        const bool ok = Restore(context); PushToast(ok ? ToastTone::Success : ToastTone::Error, "Restore ranks", ok ? "Original rank display restored." : "Close Rocket League before restoring.");
    }

    // Compact setup row.
    ImRect setup = TakeTop(area, std::round(76.0f * scale)); Surface(setup); ImRect controls = Inset(setup, m.xl, m.md);
    std::vector<std::string> playlists; for (const auto& p : kPlaylists) playlists.emplace_back(p.label);
    ImRect playlistBox = TakeLeft(controls, std::round(260.0f * scale));
    DropdownOptions dropdown; dropdown.leadingIcon = icons::Icon::Gamepad;
    Dropdown("##rankPlaylist", playlistBox, playlists, playlist_, dropdown);
    controls.Min.x += m.xl;
    Toggle("##rankEnabled", ListRow(controls, "Enable rank display", "Applied on the next RocketSwap launch.", ToggleSize().x), enabled_);
    SkipTop(area, m.xl);

    SectionHeading(TakeTop(area, SectionHeadingHeight("Choose rank", "One click selects the emblem and its suggested skill rating.", width) + m.lg),
                   "Choose rank", "One click selects the emblem and its suggested skill rating.");
    const GridSpec grid = ComputeGrid(width, std::round(176.0f * scale), m.md, 3, 6);
    const float cardH = std::round(82.0f * scale); const int rows = (static_cast<int>(kRanks.size()) + grid.columns - 1) / grid.columns;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (size_t i = 0; i < kRanks.size(); ++i) {
        const int col = static_cast<int>(i) % grid.columns, row = static_cast<int>(i) / grid.columns;
        ImRect box(area.Min.x + col * (grid.cellWidth + grid.gap), area.Min.y + row * (cardH + grid.gap),
                   area.Min.x + col * (grid.cellWidth + grid.gap) + grid.cellWidth, area.Min.y + row * (cardH + grid.gap) + cardH);
        const Interaction state = Interactive(("##rank" + std::to_string(i)).c_str(), box); const bool selected = tier_ == static_cast<int>(i);
        draw::Rect(dl, box, selected ? c.accentSubtle : state.hover > 0.01f ? c.surfaceHover : c.surface, m.radiusMd);
        draw::RectOutline(dl, box, selected ? c.accent : c.borderSubtle, m.radiusMd, selected ? 1.5f : 1.0f);
        char image[32]; std::snprintf(image, sizeof(image), "ranks/%02zu.png", i); const auto texture = context.Image(image);
        ImRect art(box.Min.x + m.md, box.Min.y + m.sm, box.Min.x + m.md + std::round(58.0f * scale), box.Max.y - m.sm);
        if (texture.valid()) dl->AddImage(texture.id, art.Min, art.Max);
        draw::Text(dl, type::Role::BodyStrong, ImVec2(art.Max.x + m.md, box.Min.y + m.lg), c.textPrimary, kRanks[i].name);
        const std::string rating = std::to_string(kRanks[i].mmr) + " SR";
        draw::Text(dl, type::Role::Caption, ImVec2(art.Max.x + m.md, box.Min.y + m.lg + type::LineHeight(type::Role::BodyStrong) + m.xs), c.textSecondary, rating.c_str());
        if (state.pressed) { tier_ = static_cast<int>(i); mmr_ = kRanks[i].mmr; }
    }
    SkipTop(area, rows * (cardH + grid.gap) + m.xl);

    ImRect summary = TakeTop(area, std::round(88.0f * scale)); Surface(summary); ImRect row = Inset(summary, m.xl, m.md);
    char image[32]; std::snprintf(image, sizeof(image), "ranks/%02d.png", tier_); const auto texture = context.Image(image);
    ImRect art = TakeLeft(row, std::round(56.0f * scale)); if (texture.valid()) dl->AddImage(texture.id, art.Min, art.Max); row.Min.x += m.lg;
    ImRect apply = TakeRight(row, std::round(128.0f * scale)); row.Max.x -= m.xl;
    ImRect mmrBox = TakeRight(row, std::round(150.0f * scale)); row.Max.x -= m.xl;
    draw::Text(dl, type::Role::BodyStrong, ImVec2(row.Min.x, row.Min.y + m.sm), c.textPrimary, kRanks[tier_].name);
    draw::Text(dl, type::Role::Caption, ImVec2(row.Min.x, row.Min.y + m.sm + type::LineHeight(type::Role::BodyStrong) + m.xs), c.textSecondary, kPlaylists[playlist_].label);
    std::string mmrText = std::to_string(mmr_); TextFieldOptions field; field.placeholder = "Skill rating"; field.maxLength = 4;
    if (TextField("##rankMmr", CenterIn(mmrBox, ImVec2(mmrBox.GetWidth(), SearchFieldHeight())), mmrText, field)) try { mmr_ = std::clamp(std::stoi(mmrText), 0, 5000); } catch (...) {}
    ButtonOptions primary; primary.variant = ButtonVariant::Primary; primary.leadingIcon = icons::Icon::Check;
    if (Button("##applyRank", CenterIn(apply, ImVec2(apply.GetWidth(), ButtonHeight(primary.size))), successUntil_ > ImGui::GetTime() ? "Applied" : "Apply", primary)) {
        Save(); successUntil_ = ImGui::GetTime() + 1.4; PushToast(ToastTone::Success, "Rank display saved", "Ready for the next RocketSwap launch.");
    }
    ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea();
}
#endif

void RankSpoofingPage::Draw(const ImRect& bounds, PageContext& context) {
    Load();
    ImRect content = PageContentRect(bounds, theme::M().pageWideMaxWidth);
    PageHeader(TakeTop(content, PageHeaderHeight(app::PageDescription(app::PageId::RankSpoofing), content.GetWidth())),
               "Rank Spoofing", app::PageDescription(app::PageId::RankSpoofing));
    const std::vector<TabItem> tabs{{"Ranks", -1}, {"Season Rewards", -1}};
    Tabs("##rankSubtabs", TakeTop(content, TabsHeight()), tabs, tab_);
    rewardsOnly_ = tab_ == 1;
    SkipTop(content, theme::M().xl);
    content.Max.y = bounds.Max.y - theme::M().pagePadY;
    if (rewardsOnly_) {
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
            const int previousChoice = restoreChoice_; restoreChoice_=9;
            const bool ok = Restore(context); restoreChoice_=previousChoice;
            PushToast(ok ? ToastTone::Success : ToastTone::Error, "Season rewards",
                      ok ? "Original season reward display restored." : restoreError_.c_str());
        }
        if (Button("##saveReward", rewardActions, "Save season reward", apply)) {
            try { Save(); PushToast(ToastTone::Success, "Season reward saved", "Ready for your next RocketSwap game launch."); }
            catch (...) { PushToast(ToastTone::Error, "Could not save", "Check settings file permissions."); }
        }
        ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea(); return;
    }
    const auto& c = theme::C(); const auto& m = theme::M(); const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##rankSpoofClean", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = PageColumn(content.GetWidth(), std::round(920.0f * scale));
    ImRect restorePanel = TakeTop(area, DropdownHeight() + m.xl * 2); Surface(restorePanel);
    ImRect restoreRow = Inset(restorePanel, m.xl, m.xl);
    ButtonOptions restoreButton;
    ImRect restoreAction = TakeRight(restoreRow, 170.0f * scale);
    restoreRow.Max.x -= m.lg;
    ImRect select = TakeRight(restoreRow, 220.0f * scale);
    restoreRow.Max.x -= m.lg;
    draw::TextIn(ImGui::GetWindowDrawList(), type::Role::Label, restoreRow, c.textPrimary, "Restore rank display");
    std::vector<std::string> restoreOptions{"All ranks"};
    for (const auto& p : kPlaylists) restoreOptions.emplace_back(p.label);
    DropdownOptions restoreDropdown;
    Dropdown("##restoreChoice", select, restoreOptions, restoreChoice_, restoreDropdown);
    if (Button("##restoreSelection", restoreAction, "Restore original", restoreButton)) {
        const bool ok = Restore(context);
        PushToast(ok ? ToastTone::Success : ToastTone::Error, "Restore ranks",
                  ok ? "Selection cleared. Other saved ranks remain for your next launch." : restoreError_.c_str());
    }
    SkipTop(area, m.xl);

    std::vector<std::string> playlists, ranks;
    for (const auto& value : kPlaylists) playlists.emplace_back(value.label);
    for (const auto& value : kRanks) ranks.emplace_back(value.name);

    const float panelH = std::round(430.0f * scale);
    ImRect panel = TakeTop(area, panelH); Surface(panel);
    ImRect inner = Inset(panel, m.x3l, m.xxl);
    ImRect preview = TakeLeft(inner, std::round(300.0f * scale));
    inner.Min.x += m.x3l;
    ImDrawList* dl = ImGui::GetWindowDrawList();

    draw::TextIn(dl, type::Role::Overline, TakeTop(preview, type::LineHeight(type::Role::Overline)),
                 c.textTertiary, "LOCAL PREVIEW", draw::Align::Center);
    SkipTop(preview, m.lg);
    const float emblem = std::round(190.0f * scale);
    ImRect emblemBox = TakeTop(preview, emblem);
    char image[32]; std::snprintf(image, sizeof(image), "ranks/%02d.png", tier_);
    const auto texture = context.Image(image);
    if (texture.valid()) {
        ImRect art = CenterIn(emblemBox, ImVec2(emblem, emblem)); dl->AddImage(texture.id, art.Min, art.Max);
    }
    SkipTop(preview, m.lg);
    draw::TextIn(dl, type::Role::SectionTitle, TakeTop(preview, type::LineHeight(type::Role::SectionTitle)),
                 c.textPrimary, kRanks[tier_].name, draw::Align::Center);
    const std::string rating = std::to_string(mmr_) + " skill rating";
    draw::TextIn(dl, type::Role::Secondary, TakeTop(preview, type::LineHeight(type::Role::Secondary)),
                 c.textSecondary, rating.c_str(), draw::Align::Center);

    draw::TextIn(dl, type::Role::SectionTitle, TakeTop(inner, type::LineHeight(type::Role::SectionTitle)),
                 c.textPrimary, "Rank display", draw::Align::Left);
    SkipTop(inner, m.xl);
    draw::TextIn(dl, type::Role::Label, TakeTop(inner, type::LineHeight(type::Role::Label)),
                 c.textSecondary, "Playlist", draw::Align::Left); SkipTop(inner, m.sm);
    DropdownOptions playlistOptions;
    Dropdown("##cleanPlaylist", TakeTop(inner, DropdownHeight()), playlists, playlist_, playlistOptions);
    SkipTop(inner, m.lg);
    draw::TextIn(dl, type::Role::Label, TakeTop(inner, type::LineHeight(type::Role::Label)),
                 c.textSecondary, "Displayed rank", draw::Align::Left); SkipTop(inner, m.sm);
    const int oldTier = tier_;
    DropdownOptions rankOptions;
    Dropdown("##cleanRank", TakeTop(inner, DropdownHeight()), ranks, tier_, rankOptions);
    if (tier_ != oldTier) mmr_ = kRanks[tier_].mmr;
    SkipTop(inner, m.lg);
    draw::TextIn(dl, type::Role::Label, TakeTop(inner, type::LineHeight(type::Role::Label)),
                 c.textSecondary, "Skill rating", draw::Align::Left); SkipTop(inner, m.sm);
    std::string mmrText = std::to_string(mmr_); TextFieldOptions field; field.placeholder = "0 - 5000"; field.maxLength = 4;
    if (TextField("##cleanMmr", TakeTop(inner, SearchFieldHeight()), mmrText, field))
        try { mmr_ = std::clamp(std::stoi(mmrText), 0, 5000); } catch (...) {}
    SkipTop(area, m.xl);
    ImRect footer = TakeTop(area, std::round(72.0f * scale)); Surface(footer); footer = Inset(footer, m.xl, m.md);
    ButtonOptions apply; apply.variant = ButtonVariant::Primary; apply.leadingIcon = icons::Icon::Check;
    const float applyW = std::round(150.0f * scale);
    ImRect note = footer; note.Max.x -= applyW + m.xl;
    draw::TextIn(dl, type::Role::Secondary, note, c.textSecondary,
                 "Local visuals only. No rank or reward unlocks.", draw::Align::Left);
    if (Button("##applyCleanRank", RightCenter(footer, ImVec2(applyW, ButtonHeight(apply.size))),
               successUntil_ > ImGui::GetTime() ? "Applied & saved" : "Apply & save", apply)) {
        enabled_ = true;
        try { Save(); } catch (...) {
            PushToast(ToastTone::Error, "Rank display not saved", "Check that RocketSwap can write its settings.");
            ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea(); return;
        }
        successUntil_ = ImGui::GetTime() + 1.4;
        PushToast(ToastTone::Success, "Rank display saved", "Ready for the next RocketSwap launch.");
    }
    ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea();
}
}
