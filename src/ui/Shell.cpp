#include "ui/Shell.h"

#include <algorithm>
#include <cmath>

#include "ui/components/Toast.h"
#include "ui/components/DonationReminderModal.h"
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

constexpr float kPageTransitionSeconds = 0.18f;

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
                       std::string assetsDir) {
    context_.services = services;
    context_.state = state;
    context_.textures = textures;
    context_.assetsDir = std::move(assetsDir);
    window_ = window;
    donationReminder_.Initialize();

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
    pages_[static_cast<size_t>(PageId::CarColors)] = std::make_unique<CarColorsPage>();
    pages_[static_cast<size_t>(PageId::Miscellaneous)] = std::make_unique<MiscellaneousPage>();
    pages_[static_cast<size_t>(PageId::WorkshopMaps)] = std::make_unique<WorkshopMapsPage>();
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

    const ImRect sidebarRect = TakeLeft(layout, SidebarWidth(state));
    Sidebar(sidebarRect, context_);

    if (state.preferences.animatedBackground > 0)
        DrawAnimatedBackground(ImGui::GetWindowDrawList(), layout, ImGui::GetTime(),
                               state.preferences.animatedBackground);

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

    DrawPage(layout);

    // Game launches and other feature dialogs take priority over reminders.
    DrawDonationReminderModal(donationReminder_, !context_.services.game->Status().running &&
        !backend::arenaColorsBusy.load() && !backend::carColorsBusy.load());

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
    if (window_ == nullptr) {
        return;
    }
    const theme::Palette& c = theme::C();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    draw::Rect(dl, bounds, c.canvasDeep, 0.0f);
    draw::HDivider(dl, bounds.Min.x, bounds.Max.x, bounds.Max.y - theme::M().borderWidth,
                   c.borderSubtle);

    const char* appTitle = "RocketSwap";
    const float logoSize = std::round(15.0f * scale);
    const float titleGap = std::round(7.0f * scale);
    const ImVec2 titleSize = draw::TextSize(type::Role::Label, appTitle);
    const float titleGroupWidth = logoSize + titleGap + titleSize.x;
    const float titleX = std::round(bounds.GetCenter().x - titleGroupWidth * 0.5f);
    const ImRect logoBox(titleX, std::round(bounds.GetCenter().y - logoSize * 0.5f),
                         titleX + logoSize, std::round(bounds.GetCenter().y + logoSize * 0.5f));
    const platform::Texture logo = context_.Image("images/logo.png");
    if (logo.valid()) {
        draw::ImageCover(dl, logo.id, logo.size, logoBox, theme::M().radiusXs);
    }
    const ImRect titleBox(logoBox.Max.x + titleGap, bounds.Min.y,
                          logoBox.Max.x + titleGap + titleSize.x, bounds.Max.y);
    draw::TextIn(dl, type::Role::Label, titleBox, c.textPrimary, appTitle, draw::Align::Left);

    const float buttonWidth = std::round(46.0f * scale);
    const float height = bounds.GetHeight();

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
        (void)height;
    }
    window_->SetMaximizeButtonRect(maximizeRect);
}

void Shell::DrawPage(const ImRect& bounds) {
    app::AppState& state = *context_.state;
    const theme::Palette& c = theme::C();

    const float dt = ImGui::GetIO().DeltaTime;
    if (state.pageTransition < 1.0f) {
        state.pageTransition =
            theme::Active().motion().reduced
                ? 1.0f
                : std::min(1.0f, state.pageTransition + dt / kPageTransitionSeconds);
    }
    const float eased = anim::EaseOutQuint(state.pageTransition);
    const float direction = static_cast<int>(state.page) >= static_cast<int>(state.previousPage)
                                ? 1.0f
                                : -1.0f;
    const float slide = direction * (1.0f - eased) * 12.0f * theme::Active().scale();
    const float rise = (1.0f - eased) * 2.0f * theme::Active().scale();

    const size_t index = static_cast<size_t>(state.page);
    IPage* page = index < pages_.size() ? pages_[index].get() : nullptr;
    if (page != nullptr) {
        page->Draw(Offset(bounds, slide, rise), context_);
    }

    if (eased < 0.999f) {
        // Cross-fade from the page background. Drawn on the foreground list so
        // it covers the scroll areas, which are separate ImGui windows.
        ImGui::GetForegroundDrawList()->AddRectFilled(
            bounds.Min, bounds.Max, theme::WithAlpha(c.canvas, (1.0f - eased) * 0.48f));
    }
}

}  // namespace rs::ui
