#include "ui/Shell.h"
#include "ui/components/SearchField.h"
#include "ui/navigation/FeatureSearch.h"

#include <algorithm>
#include <cmath>

#include "ui/components/Toast.h"
#include "ui/components/DonationReminderModal.h"
#include "ui/components/HolidayEventModal.h"
#include "ui/components/NewYear.h"
#include "backend/ArenaColors.h"
#include "backend/CarColors.h"
#include "ui/components/Button.h"
#include "ui/components/Tooltip.h"
#include "ui/core/Anim.h"
#include "ui/core/AnimatedBackground.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/Widget.h"
#include "ui/navigation/Navigation.h"
#include "ui/navigation/Sidebar.h"
#include "ui/pages/DashboardPage.h"
#include "ui/pages/ConsolePage.h"
#include "ui/pages/CustomTexturesPage.h"
#include "ui/pages/DecalStudioPage.h"
#include "ui/pages/CarColorsPage.h"
#include "ui/pages/EquipItemsPage.h"
#include "ui/pages/FakeFriendsPage.h"
#include "ui/pages/ItemSwappingPage.h"
#include "ui/pages/LaunchPage.h"
#include "ui/pages/MiscellaneousPage.h"
#include "ui/pages/NameSpoofingPage.h"
#include "ui/pages/RankSpoofingPage.h"
#include "ui/pages/OverlaysPage.h"
#include "ui/pages/PresetsPage.h"
#include "ui/pages/RLBotPage.h"
#include "ui/pages/SettingsPage.h"
#include "ui/pages/TitlesPage.h"
#include "ui/pages/TrackerPage.h"
#include "ui/pages/UpdatesPage.h"
#include "ui/pages/DonationsPage.h"
#include "ui/pages/WorkshopMapsPage.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"
#include "app/UpdateService.h"

namespace rs::ui {
namespace {

// Window buttons follow the platform's proportions so muscle memory still
// works, but take our colours and stroke weight.
struct ChromeButton {
    icons::Icon icon;
    const char* id;
    const char* tooltip;
    bool danger;
};

}  // namespace

Shell::Shell() = default;
Shell::~Shell() = default;

void Shell::Shutdown() {
    for (auto& page : pages_) page.reset();
    context_.services = {};
}

void Shell::Initialize(const backend::ServiceHub& services, app::AppState* state,
                       platform::TextureStore* textures, platform::Win32Window* window,
                       std::string assetsDir, platform::D3D11Renderer* renderer) {
    context_.services = services;
    context_.state = state;
    context_.textures = textures;
    context_.renderer = renderer;
    context_.assetsDir = std::move(assetsDir);
    window_ = window;
    donationReminder_.Initialize();
    holidayEvent_.Initialize();
    christmasBrandingPrompt_.Initialize();
    lastWindowChristmasIcon_ = app::HolidayEvent::IsChristmasBrandingActive();

    using app::PageId;
    pages_[static_cast<size_t>(PageId::Dashboard)] = std::make_unique<DashboardPage>();
    pages_[static_cast<size_t>(PageId::ItemSwapping)] = std::make_unique<ItemSwappingPage>();
    pages_[static_cast<size_t>(PageId::Spawning)] = std::make_unique<EquipItemsPage>();
    pages_[static_cast<size_t>(PageId::EquipItems)] = std::make_unique<EquipItemsPage>();
    pages_[static_cast<size_t>(PageId::Titles)] = std::make_unique<TitlesPage>();
    pages_[static_cast<size_t>(PageId::RankSpoofing)] = std::make_unique<RankSpoofingPage>();
    pages_[static_cast<size_t>(PageId::SeasonRewards)] = std::make_unique<RankSpoofingPage>(true);
    pages_[static_cast<size_t>(PageId::NameSpoofing)] = std::make_unique<NameSpoofingPage>();
    pages_[static_cast<size_t>(PageId::FakeFriends)] = std::make_unique<FakeFriendsPage>();
    pages_[static_cast<size_t>(PageId::CustomTextures)] = std::make_unique<CustomTexturesPage>();
    pages_[static_cast<size_t>(PageId::DecalStudio)] = std::make_unique<DecalStudioPage>();
    pages_[static_cast<size_t>(PageId::CarColors)] = std::make_unique<CarColorsPage>();
    pages_[static_cast<size_t>(PageId::Miscellaneous)] = std::make_unique<MiscellaneousPage>();
    pages_[static_cast<size_t>(PageId::WorkshopMaps)] = std::make_unique<WorkshopMapsPage>();
    pages_[static_cast<size_t>(PageId::RLBot)] = std::make_unique<RLBotPage>();
    pages_[static_cast<size_t>(PageId::Tracker)] = std::make_unique<TrackerPage>();
    pages_[static_cast<size_t>(PageId::Overlays)] = std::make_unique<OverlaysPage>();
    pages_[static_cast<size_t>(PageId::InputOverlay)] = std::make_unique<InputOverlayPage>();
    pages_[static_cast<size_t>(PageId::Console)] = std::make_unique<ConsolePage>();
    pages_[static_cast<size_t>(PageId::Presets)] = std::make_unique<PresetsPage>();
    pages_[static_cast<size_t>(PageId::Updates)] = std::make_unique<UpdatesPage>();
    pages_[static_cast<size_t>(PageId::Donations)] = std::make_unique<DonationsPage>();
    pages_[static_cast<size_t>(PageId::Launch)] = std::make_unique<LaunchPage>();
    pages_[static_cast<size_t>(PageId::Settings)] = std::make_unique<SettingsPage>();
}

void Shell::Draw() {
    app::AppState& state = *context_.state;
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->Pos);
    ImGui::SetNextWindowSize(viewport->Size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, c.canvas);

    ImGui::Begin("##shell", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                     ImGuiWindowFlags_NoNavFocus);

    const ImRect root(viewport->Pos,
                      ImVec2(viewport->Pos.x + viewport->Size.x, viewport->Pos.y + viewport->Size.y));

    ImRect layout = root;
    const ImRect topBar = TakeTop(layout, m.topBarHeight);
    DrawWindowChrome(topBar);
    DrawFeatureSearch(topBar);

    const ImRect sidebarRect = TakeLeft(layout, SidebarWidth(state));
    Sidebar(sidebarRect, context_);

    const int background = state.preferences.animatedBackground;
    if (background > 0)
        DrawAnimatedBackground(ImGui::GetWindowDrawList(), layout, ImGui::GetTime(),
                               background);

    // Keep window/taskbar/tray icon in sync immediately when Christmas Branding is toggled.
    const bool wantChristmasIcon = app::HolidayEvent::IsChristmasBrandingActive();
    if (window_ != nullptr && wantChristmasIcon != lastWindowChristmasIcon_) {
        lastWindowChristmasIcon_ = wantChristmasIcon;
        std::wstring iconPath;
        if (wantChristmasIcon) {
            std::error_code icoEc;
            const auto candidate = std::filesystem::u8path(context_.assetsDir) / L"images" / L"app-christmas.ico";
            if (std::filesystem::is_regular_file(candidate, icoEc)) {
                iconPath = candidate.wstring();
            }
        }
        window_->SetIconPath(iconPath);
    }

    SYSTEMTIME now{};
    GetLocalTime(&now);
    const auto newYear = NewYear::At(now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
    constexpr double showDuration = 7.6;
    if (countingDown_ && now.wMonth == 1 && now.wDay == 1 && now.wHour == 0 &&
        now.wMinute == 0 && now.wSecond < 5 && !theme::Active().motion().reduced)
        fireworksStart_ = ImGui::GetTime();
    countingDown_ = newYear.secondsLeft > 0;
    const bool playing = ImGui::GetTime() - fireworksStart_ < showDuration;
    if (newYear.year) {
        const ImRect banner = TakeTop(layout, std::round(80.f * theme::Active().scale()));
        switch (DrawNewYearBanner(banner, newYear, app::HolidayEvent::IsActive(), playing)) {
            case NewYearAction::Event: holidayEvent_.OpenManually(); break;
            case NewYearAction::Christmas: christmasBrandingPrompt_.OpenManually(); break;
            case NewYearAction::Fireworks: fireworksStart_ = playing ? -10.0 : ImGui::GetTime(); break;
            case NewYearAction::None: break;
        }
    } else if (app::HolidayEvent::IsActive() || app::HolidayEvent::IsChristmasSeason()) {
        const ImRect eventBanner = TakeTop(layout, std::round(48.0f * theme::Active().scale()));
        DrawHolidayEventBanner(eventBanner, holidayEvent_, christmasBrandingPrompt_, context_);
    }

    if (!state.availableUpdateVersion.empty()) {
        const ImRect banner = TakeTop(layout, std::round(62.0f * theme::Active().scale()));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        draw::Rect(dl, banner, c.warningSubtle);
        draw::HDivider(dl, banner.Min.x, banner.Max.x, banner.Max.y - m.borderWidth,
                       c.warningBorder);
        ImRect inner = Inset(banner, m.xl, m.md);
        ButtonOptions view; view.variant = ButtonVariant::Primary;
        const ImRect action = TakeRight(inner, std::max(ButtonWidth("View update", view),
            std::round(118.0f * theme::Active().scale())));
        inner.Max.x -= m.lg;
        const std::string message = "RocketSwap " + state.availableUpdateVersion +
            " is available. You're using " + app::UpdateService::CurrentVersion() + ".";
        draw::TextIn(dl, type::Role::BodyStrong, inner, c.textPrimary,
                     message.c_str(), draw::Align::Left);
        if (Button("##viewAvailableUpdate", action, "View update", view))
            state.Navigate(app::PageId::Updates);
    }

    if (app::ConsumeOpenRepair()) {
        state.settings.sectionIndex = 0;
        state.settings.autoStartRepair = true;
        state.Navigate(app::PageId::Settings);
    }

    DrawPage(layout);
    if (newYear.year && ImGui::GetTime() - fireworksStart_ < showDuration && !theme::Active().motion().reduced &&
        !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
        DrawFireworks(ImGui::GetForegroundDrawList(), layout, ImGui::GetTime() - fireworksStart_, true);

    // Game launches and other feature dialogs take priority over event/donation popups.
    const bool canPresentOverlayModal = !context_.services.game->Status().running &&
        !backend::arenaColorsBusy.load() && !backend::carColorsBusy.load();
    DrawHolidayEventModal(holidayEvent_, context_, canPresentOverlayModal);
    DrawChristmasBrandingModal(christmasBrandingPrompt_, context_, canPresentOverlayModal);
    DrawDonationReminderModal(donationReminder_, canPresentOverlayModal);

    if (!ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
        ApplyNavigationShortcuts(state);

    // The whole top strip drags the window, except where a control sits under
    // the cursor. Computed after the UI so hover state is already resolved.
    if (window_ != nullptr) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const bool overStrip = mouse.y >= root.Min.y && mouse.y < topBar.Max.y &&
                               mouse.x >= root.Min.x && mouse.x < root.Max.x;
        const bool overControl = ImGui::IsAnyItemHovered() || ImGui::IsAnyItemActive() ||
                                 ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId |
                                                                 ImGuiPopupFlags_AnyPopupLevel);
        window_->SetCaptionHit(overStrip && !overControl);
    }

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);

    DrawToasts();
    EndTooltipFrame();
}

void Shell::DrawWindowChrome(const ImRect& bounds) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    draw::Rect(dl, bounds, c.canvasDeep, 0.0f);
    draw::HDivider(dl, bounds.Min.x, bounds.Max.x, bounds.Max.y - m.borderWidth, c.borderSubtle);

    {
        float textX = bounds.Min.x + m.lg;
        if (app::HolidayEvent::IsChristmasBrandingActive()) {
            const platform::Texture seasonalLogo = context_.Image("images/logo-christmas.png");
            if (seasonalLogo.valid()) {
                const float iconSize = std::round(18.0f * scale);
                const float iconY = std::round((bounds.Min.y + bounds.Max.y - iconSize) * 0.5f);
                draw::ImageContain(dl, seasonalLogo.id, seasonalLogo.size,
                                   ImRect(textX, iconY, textX + iconSize, iconY + iconSize));
                textX += iconSize + m.sm;
            }
        }
        const float rocketW = type::Measure(type::Role::BodyStrong, "Rocket").x;
        draw::TextIn(dl, type::Role::BodyStrong,
                     ImRect(textX, bounds.Min.y, textX + rocketW, bounds.Max.y),
                     c.textPrimary, "Rocket", draw::Align::Left);
        draw::TextIn(dl, type::Role::BodyStrong,
                     ImRect(textX + rocketW, bounds.Min.y, bounds.Max.x, bounds.Max.y),
                     c.accent, "Swap", draw::Align::Left);
    }

    const float buttonWidth = std::round(42.0f * scale);

    if (window_ == nullptr) return;

    const bool maximized = window_->maximized();
    const ChromeButton buttons[] = {
        {icons::Icon::WindowMinimize, "##winMin", "Minimise", false},
        {maximized ? icons::Icon::WindowRestore : icons::Icon::WindowMaximize, "##winMax",
         maximized ? "Restore" : "Maximise", false},
        {icons::Icon::WindowClose, "##winClose", "Close", true},
    };

    float x = bounds.Max.x;
    RECT maximizeRect{0, 0, 0, 0};

    for (int i = 2; i >= 0; --i) {
        const ChromeButton& button = buttons[i];
        const ImRect box(std::round(x - buttonWidth), bounds.Min.y, std::round(x), bounds.Max.y);
        x -= buttonWidth;

        // The maximise button is hit-tested by the window so Windows can offer
        // its Snap Layouts flyout; its hover state comes back from there.
        const bool isMaximize = i == 1;
        Interaction state;
        if (!isMaximize) {
            state = Interactive(button.id, box);
        }

        const bool hovered = isMaximize ? window_->maximizeButtonHovered() : state.hovered;
        const float hover = anim::Value(ImGui::GetID(button.id), 18, hovered ? 1.0f : 0.0f,
                                        theme::Active().motion().hover);

        if (hover > 0.005f) {
            const ImU32 fill = button.danger ? theme::WithAlpha(c.error, hover * 0.92f)
                                             : theme::WithAlpha(c.surfaceHover, hover);
            draw::Rect(dl, box, fill, 0.0f);
        }
        const ImU32 glyph =
            button.danger && hover > 0.5f
                ? theme::Hex(0xFFFFFF)
                : theme::Mix(c.textTertiary, c.textPrimary, hover);
        icons::DrawCentered(dl, button.icon, box.GetCenter(), std::round(16.0f * scale), glyph,
                            std::max(1.1f, 1.15f * scale));
        draw::FocusRing(dl, Inset(box, m.xs), m.radiusSm, state.focus);

        if (isMaximize) {
            maximizeRect = {static_cast<LONG>(box.Min.x), static_cast<LONG>(box.Min.y),
                            static_cast<LONG>(box.Max.x), static_cast<LONG>(box.Max.y)};
        } else if (state.pressed) {
            if (i == 0) {
                window_->Minimize();
            } else {
                window_->Close();
            }
        }
        if (!isMaximize) Tooltip(state, button.tooltip);
    }
    window_->SetMaximizeButtonRect(maximizeRect);
}

void Shell::DrawFeatureSearch(const ImRect& bar) {
    const auto& m = theme::M();
    const auto& c = theme::C();
    const float scale = theme::Active().scale();
    const float width = std::min(400.f * scale, bar.GetWidth() - 320.f * scale);
    if (width <= 0.f) return;
    const float x = std::round(bar.GetCenter().x - width / 2);
    const ImRect box(x, bar.Min.y + m.xs, x + width, bar.Max.y - m.xs);
    const auto hit = Interactive("##featureSearch", box);
    auto* dl = ImGui::GetWindowDrawList();
    draw::Rect(dl, box, hit.hovered ? c.surfaceHover : c.surfaceInset, m.radiusSm);
    draw::RectOutline(dl, box, hit.hovered ? c.borderStrong : c.border, m.radiusSm);
    ImRect text = Inset(box, m.md, 0.f);
    icons::DrawCentered(dl, icons::Icon::Search, TakeLeft(text, m.iconMd).GetCenter(),
                        m.iconMd, c.textSecondary);
    text.Min.x += m.sm;
    draw::TextIn(dl, type::Role::Caption, TakeRight(text, 46.f * scale),
                 c.textTertiary, "Ctrl K", draw::Align::Right);
    draw::TextIn(dl, type::Role::Body, text, c.textSecondary, "Search features");

    constexpr auto popup = "##globalSearch";
    if (hit.pressed || (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_K, false) &&
        !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))) {
        featureQuery_.clear();
        featureSelection_ = 0;
        ImGui::OpenPopup(popup);
    }
    if (!ImGui::IsPopupOpen(popup)) return;

    const float panelW = std::min(480.f * scale, bar.GetWidth() - 2 * m.md);
    const float panelH = std::min(ImGui::GetMainViewport()->Size.y - bar.GetHeight() - m.md,
                                  SearchFieldHeight() + 8 * m.navItemHeight + 3 * m.md);
    ImGui::SetNextWindowPos(ImVec2(bar.GetCenter().x - panelW / 2, bar.Max.y));
    ImGui::SetNextWindowSize(ImVec2(panelW, panelH));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, c.surfaceRaised);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, m.radiusSm);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(m.md, m.md));
    if (ImGui::BeginPopup(popup, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar)) {
        const auto origin = ImGui::GetCursorScreenPos();
        ImRect area(origin.x, origin.y, origin.x + panelW - 2 * m.md, origin.y + panelH - 2 * m.md);
        const bool opening = ImGui::IsWindowAppearing();
        if (opening) ImGui::SetKeyboardFocusHere();
        SearchFieldOptions options;
        options.placeholder = "Search features";
        const bool edited = SearchField("##query", TakeTop(area, SearchFieldHeight()), featureQuery_, options);
        const auto results = FindFeatures(featureQuery_);
        const int count = static_cast<int>(results.size());
        const int move = int(ImGui::IsKeyPressed(ImGuiKey_DownArrow)) -
                         int(ImGui::IsKeyPressed(ImGuiKey_UpArrow));
        if (edited) featureSelection_ = 0;
        featureSelection_ = std::clamp(featureSelection_ + move, 0, std::max(0, count - 1));
        int chosen = !opening && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                                  ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) ? featureSelection_ : -1;

        SkipTop(area, m.md);
        ImGui::SetCursorScreenPos(area.Min);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        if (ImGui::BeginChild("##matches", area.GetSize())) {
            auto* list = ImGui::GetWindowDrawList();
            if (!count) draw::TextIn(list, type::Role::Body, area, c.textSecondary,
                                     "No matching features", draw::Align::Center);
            for (int i = 0; i < count; ++i) {
                const auto& item = results[i];
                const auto pos = ImGui::GetCursorScreenPos();
                ImRect row(pos.x, pos.y, pos.x + ImGui::GetContentRegionAvail().x, pos.y + m.navItemHeight);
                ImGui::PushID(i);
                const auto action = Interactive("##result", row);
                ImGui::PopID();
                if (action.pressed) chosen = i;
                if ((opening || edited || move) && i == featureSelection_)
                    ImGui::SetScrollFromPosY(row.GetCenter().y - ImGui::GetWindowPos().y);
                if (action.visible) {
                    const bool selected = i == featureSelection_;
                    if (selected || action.hovered)
                        draw::Rect(list, row, selected ? c.navSelected : c.navHover, m.radiusSm);
                    ImRect inner = Inset(row, m.md, 0.f);
                    icons::DrawCentered(list, NavEntryFor(item.page).icon, TakeLeft(inner, m.iconMd).GetCenter(),
                                        m.iconMd, selected ? c.accent : c.textSecondary);
                    inner.Min.x += m.md;
                    if (item.section >= 0 || std::string_view(item.label) != app::PageTitle(item.page))
                        draw::TextIn(list, type::Role::Caption, TakeRight(inner, 123.f * scale),
                                     c.textSecondary, app::PageTitle(item.page), draw::Align::Right);
                    draw::TextIn(list, type::Role::Body, inner, c.textPrimary, item.label);
                }
                ImGui::ItemSize(row);
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ImGui::CloseCurrentPopup();
        } else if (chosen >= 0 && chosen < count) {
            context_.state->Navigate(results[chosen].page);
            context_.requestedSection = results[chosen].section;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}

void Shell::DrawPage(const ImRect& bounds) {
    app::AppState& state = *context_.state;

    const size_t index = static_cast<size_t>(state.page);
    IPage* page = index < pages_.size() ? pages_[index].get() : nullptr;
    if (page != nullptr) {
        page->Draw(bounds, context_);
        context_.requestedSection = -1;
    }
}

}  // namespace rs::ui
