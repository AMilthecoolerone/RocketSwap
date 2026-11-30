#include "ui/pages/MiscellaneousPage.h"
#include "backend/ArenaColors.h"
#include "backend/Appearance.h"
#include "backend/LobbyBackgrounds.h"
#include "backend/NativeUnderglow.h"
#include "backend/InstantSuite.h"
#include "ui/pages/ProfilePicturePanel.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <future>
#include <filesystem>
#include <thread>
#include <vector>

#include <windows.h>

#include "app/GameFpsOverlay.h"
#include "ui/components/Dropdown.h"
#include "ui/components/Button.h"
#include "ui/components/ColorWheel.h"
#include "ui/components/SearchField.h"
#include "ui/components/PageHeader.h"
#include "ui/components/Panel.h"
#include "ui/components/Slider.h"
#include "ui/components/Tabs.h"
#include "ui/components/Toggle.h"
#include "ui/components/Toast.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui { namespace {

bool ParseArenaHex(std::string value, float color[3]) {
    if (!value.empty() && value.front() == '#') value.erase(0, 1);
    if (value.size() != 6 || !std::all_of(value.begin(), value.end(), [](unsigned char ch) { return std::isxdigit(ch) != 0; })) return false;
    for (int i = 0; i < 3; ++i) color[i] = std::stoi(value.substr(i * 2, 2), nullptr, 16) / 255.0f;
    return true;
}

std::string ArenaHexFromColor(const float color[3]) {
    char value[8];
    std::snprintf(value, sizeof(value), "#%02X%02X%02X",
        std::clamp(static_cast<int>(color[0] * 255.0f + 0.5f), 0, 255),
        std::clamp(static_cast<int>(color[1] * 255.0f + 0.5f), 0, 255),
        std::clamp(static_cast<int>(color[2] * 255.0f + 0.5f), 0, 255));
    return value;
}


} // namespace

void MiscellaneousPage::StartArenaColors(PageContext& context, bool restore) {
    if (backend::arenaColorsBusy.load()) return;
    auto* titles = context.services.titles;
    if (!titles) return;
    auto config = titles->ArenaTheme();
    float parsed[3]{};
    if (!restore && (!ParseArenaHex(arenaBlueHex_, parsed) || !ParseArenaHex(arenaOrangeHex_, parsed))) {
        PushToast(ToastTone::Error, "Arena team colors", "Enter a complete six-digit color for each team.");
        return;
    }
    config.enabled = !restore;
    config.name = "Custom";
    config.blueColor = arenaBlueHex_;
    config.orangeColor = arenaOrangeHex_;
    backend::arenaColorsBusy.store(true);
    try {
        arenaColorTask_ = std::async(std::launch::async, [hub = context.services,
            assets = std::filesystem::u8path(context.assetsDir), config, restore] {
            return backend::ApplyArenaColors(hub, assets, config, restore);
        });
    } catch (...) { backend::arenaColorsBusy.store(false); }
}

void MiscellaneousPage::Draw(const ImRect& content, PageContext& context) {
    if (menuTask_.valid() && menuTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const auto result = menuTask_.get();
        if (result.first && menuTaskMode_ != 0 && context.services.titles) {
            auto config = context.services.titles->MainMenuBackground();
            config.extra = menuTaskMode_ == 1;
            if (!config.extra && !backend::SupportedLobbyBackground(config.id)) config.enabled = false;
            if (!context.services.titles->SetMainMenuBackground(config))
                PushToast(ToastTone::Error, "Lobby arena", "The arena file changed, but settings could not be saved. Retry.");
        }
        PushToast(result.first ? ToastTone::Success : ToastTone::Error, "Lobby arena", result.second.c_str());
    }
    const theme::Metrics& m = theme::M();
    ImRect area = PageContentRect(content, m.pageWideMaxWidth);
    const float width = area.GetWidth();
    PageHeader(TakeTop(area, PageHeaderHeight(app::PageDescription(app::PageId::Miscellaneous), width)),
               "Miscellaneous", app::PageDescription(app::PageId::Miscellaneous));

    const std::vector<TabItem> tabs = {{"Arena Colors", -1}, {"Car Colors", -1}, {"Ping Spoof", -1}, {"Profile Pictures", -1}, {"Performance", -1}, {"Underglow", -1}, {"Lobby", -1}, {"Camera", -1}, {"Custom Sounds", -1}, {"Quick Chat", -1}, {"Wheel Camber", -1}, {"Instant Suite", -1}, {"Custom Cars", -1}, {"Wheel Trim", -1}, {"Headlights", -1}};
    if (selectedTab_ >= static_cast<int>(tabs.size())) selectedTab_ = 0;
    // Keep every category reachable at narrow window widths.
    for (size_t first = 0; first < tabs.size();) {
        std::vector<TabItem> row;
        size_t next = first;
        while (next < tabs.size()) {
            auto candidate = row;
            candidate.push_back(tabs[next]);
            if (!row.empty() && TabsWidth(candidate) > area.GetWidth()) break;
            row = std::move(candidate);
            ++next;
        }
        int selected = selectedTab_ >= static_cast<int>(first) && selectedTab_ < static_cast<int>(next)
            ? selectedTab_ - static_cast<int>(first) : -1;
        ImGui::PushID(static_cast<int>(first));
        if (Tabs("##miscCategories", TakeTop(area, TabsHeight()), row, selected))
            selectedTab_ = static_cast<int>(first) + selected;
        ImGui::PopID();
        first = next;
    }
    SkipTop(area, m.xl);
    area.Max.y = content.Max.y - m.pagePadY;
    if (selectedTab_ == 0) DrawArenaThemes(area, context);
    else if (selectedTab_ == 1) carColors_.DrawEmbedded(area, context);
    else if (selectedTab_ == 2) pingDiagnostics_.Draw(area, context);
    else if (selectedTab_ == 3) DrawProfilePictures(area, context);
    else if (selectedTab_ == 4) DrawPerformance(area, context);
    else if (selectedTab_ == 5) DrawUnderglow(area, context);
    else if (selectedTab_ == 6) DrawLobby(area, context);
    else if (selectedTab_ == 7) DrawExtendedCamera(area, context);
    else if (selectedTab_ == 8) customSounds_.Draw(area, context);
    else if (selectedTab_ == 9) quickChats_.Draw(area, context);
    else if (selectedTab_ == 10) DrawWheelCamber(area, context);
    else if (selectedTab_ == 11) DrawInstantSuite(area, context);
    else if (selectedTab_ == 12) customCars_.Draw(area, context);
    else if (selectedTab_ == 13) wheelTrim_.Draw(area, context);
    else if (selectedTab_ == 14) DrawAppearance(area,context);

}

void MiscellaneousPage::DrawAppearance(const ImRect& content,PageContext&){
    const auto& m=theme::M();const auto& c=theme::C();const float scale=theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if(!BeginScrollArea("##appearance",content.GetSize())){EndScrollArea();return;}
    auto area=PageColumn(content.GetWidth(),760.f*scale);auto panel=TakeTop(area,390.f*scale);Surface(panel);
    auto body=Inset(panel,m.xl,m.lg);auto* dl=ImGui::GetWindowDrawList();auto settings=backend::LoadAppearance();
    bool& enabled=settings.headlightsEnabled;
    std::string& hex=settings.headlightsColor;
    auto save=[&]{std::string error;if(!backend::SaveAppearance(settings,error))PushToast(ToastTone::Error,"Appearance",error.c_str());};
    auto header=TakeTop(body,40.f*scale);
    draw::TextIn(dl,type::Role::SectionTitle,header,c.textPrimary,"Headlight color");
    if(Toggle("##appearanceEnabled",RightCenter(header,ToggleSize()),enabled))save();
    draw::TextIn(dl,type::Role::Caption,TakeTop(body,24.f*scale),c.textSecondary,
        "Local car only. Color support depends on the car body.");
    unsigned int rgb=0;std::sscanf(hex.c_str(),"%x",&rgb);
    float color[3]{((rgb>>16)&255)/255.f,((rgb>>8)&255)/255.f,(rgb&255)/255.f};
    if(ColorWheel("##appearanceColor",TakeTop(body,258.f*scale),color)){
        char value[8];std::snprintf(value,sizeof(value),"%02X%02X%02X",int(color[0]*255+.5f),int(color[1]*255+.5f),int(color[2]*255+.5f));hex=value;save();
    }
    draw::TextIn(dl,type::Role::Caption,TakeTop(body,28.f*scale),c.textSecondary,"Applies on your next launch through RocketSwap.");
    ReserveSpace(ImVec2(panel.GetWidth(),panel.GetHeight()+m.lg));EndScrollArea();
}

void MiscellaneousPage::DrawInstantSuite(const ImRect& content, PageContext&) {
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##instantSuite", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = PageColumn(content.GetWidth(), 900.f * scale);
    auto config = backend::LoadInstantSuite();
    auto save = [&] {
        std::string error;
        if (!backend::SaveInstantSuite(config, error)) PushToast(ToastTone::Error, "Instant Suite", error.c_str());
    };
    const char* enabledHelp = "Turn off to stop automatic actions while the game is running.";
    const char* queueHelp = "Find another game in your previous mode.";
    const char* actionHelp = "Freeplay always uses your last arena.";
    const char* delayHelp = "Seconds to wait after the match.";
    const char* casualHelp = "Also run after casual games.";
    const char* privateHelp = "Freeplay or main menu only; no auto-queue.";
    auto toggleHeight = [&](const char* help) {
        return ListRowHeight(help, area.GetWidth() - m.xl * 2.f - ToggleSize().x - m.lg) + m.sm * 2.f;
    };
    const float actionHeight = ListRowHeight(actionHelp, area.GetWidth() - m.xl * 2.f);
    const float delayHeight = ListRowHeight(delayHelp, area.GetWidth() - m.xl * 2.f);
    const float panelHeight = toggleHeight(enabledHelp) + toggleHeight(queueHelp) +
        toggleHeight(casualHelp) + toggleHeight(privateHelp) +
        actionHeight + DropdownHeight() + delayHeight + SliderHeight() +
        m.sm * 2.f + m.lg * 4.f + m.md * 5.f;
    const auto panel = TakeTop(area, panelHeight);
    Surface(panel);
    auto body = panel;
    auto toggleRow = [&](const char* id, const char* label, const char* help, bool& value, bool last = false) {
        const float height = ListRowHeight(help, area.GetWidth() - m.xl * 2.f - ToggleSize().x - m.lg);
        auto row = TakeTop(body, height + m.sm * 2.f);
        if (Toggle(id, ListRow(Inset(row, m.xl, m.sm), label, help, ToggleSize().x), value)) save();
        if (!last) SkipTop(body, m.md);
    };
    toggleRow("##instantEnabled", "Enable Instant Suite", enabledHelp, config.enabled);
    toggleRow("##instantQueue", "Automatically queue again", queueHelp, config.queue);
    auto actionPanel = TakeTop(body, actionHeight + DropdownHeight() + m.sm + m.lg * 2.f);
    auto actionBody = Inset(actionPanel, m.xl, m.lg);
    ListRow(TakeTop(actionBody, actionHeight), "After the match", actionHelp, 0.f);
    SkipTop(actionBody, m.sm);
    int action = config.action == "freeplay" ? 1 : config.action == "menu" ? 2 : 0;
    if (Dropdown("##instantAction", TakeTop(actionBody, DropdownHeight()), {"Stay on results", "Enter Freeplay", "Return to main menu"}, action)) {
        config.action = action == 1 ? "freeplay" : action == 2 ? "menu" : "stay"; save();
    }
    SkipTop(body, m.md);
    auto delayPanel = TakeTop(body, delayHeight + SliderHeight() + m.sm + m.lg * 2.f);
    auto delayBody = Inset(delayPanel, m.xl, m.lg);
    ListRow(TakeTop(delayBody, delayHeight), "Delay", delayHelp, 0.f);
    SkipTop(delayBody, m.sm);
    SliderOptions delay; delay.min = 0.f; delay.max = 30.f; delay.step = 1.f;
    delay.displayScale = 1.f; delay.format = "%.0f sec";
    if (Slider("##instantDelay", TakeTop(delayBody, SliderHeight()), config.delay, delay)) save();
    SkipTop(body, m.md);
    toggleRow("##instantCasual", "Include casual matches", casualHelp, config.casual);
    toggleRow("##instantPrivate", "Include private matches", privateHelp, config.privateMatches, true);
    ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea();
}

void MiscellaneousPage::DrawWheelCamber(const ImRect& content, PageContext& context) {
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##wheelCamber", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = PageColumn(content.GetWidth(), 900.f * scale);
    auto config = backend::LoadNativeUnderglow();
    if (camberBodies_.empty()) camberBodies_ = backend::WheelCamberBodies(std::filesystem::u8path(context.assetsDir));
    const char* toggleHelp = "Save your angle and car selection while camber is off. Restart through RocketSwap after switching on or off.";
    auto togglePanel = TakeTop(area, ListRowHeight(toggleHelp, area.GetWidth() - m.xl * 2.f - ToggleSize().x - m.lg) + m.lg * 2.f);
    Surface(togglePanel);
    if (Toggle("##camberEnabled", ListRow(Inset(togglePanel, m.xl, m.lg), "Enable wheel camber", toggleHelp, ToggleSize().x), config.camberEnabled)) {
        std::string error;
        const bool saved = backend::SaveNativeUnderglow(config, error);
        PushToast(saved ? ToastTone::Success : ToastTone::Error, "Wheel camber",
            saved ? "Saved. Restart through RocketSwap to apply." : error.c_str());
    }
    SkipTop(area, m.lg);
    const char* scopeHelp = "Selected car prepares only the body below for faster launches. Choose a different body here and relaunch when you change cars.";
    const float scopeHeight = ListRowHeight(scopeHelp, area.GetWidth() - m.xl * 2.f);
    auto scopePanel = TakeTop(area, scopeHeight + m.sm + DropdownHeight() * 2.f + m.md + m.lg * 2.f);
    Surface(scopePanel);
    auto scopeBody = Inset(scopePanel, m.xl, m.lg);
    ListRow(TakeTop(scopeBody, scopeHeight), "Apply camber to", scopeHelp, 0.f);
    SkipTop(scopeBody, m.sm);
    int mode = config.camberAllCars ? 1 : 0;
    if (Dropdown("##camberScope", TakeTop(scopeBody, DropdownHeight()),
                 {"Selected car (fastest)", "All supported cars"}, mode)) {
        config.camberAllCars = mode == 1;
        std::string error;
        if (!backend::SaveNativeUnderglow(config, error)) PushToast(ToastTone::Error, "Wheel camber", error.c_str());
    }
    SkipTop(scopeBody, m.md);
    std::vector<std::string> carNames;
    int selectedBody = -1;
    for (size_t i = 0; i < camberBodies_.size(); ++i) {
        carNames.push_back(camberBodies_[i].first);
        if (camberBodies_[i].second == config.camberBody) selectedBody = static_cast<int>(i);
    }
    DropdownOptions carOptions;
    carOptions.searchable = true;
    carOptions.disabled = !config.camberEnabled || config.camberAllCars || carNames.empty();
    carOptions.placeholder = carNames.empty() ? "Repair RocketSwap to load car choices" : "Choose your car";
    if (Dropdown("##camberCar", TakeTop(scopeBody, DropdownHeight()), carNames, selectedBody, carOptions) &&
        selectedBody >= 0 && selectedBody < static_cast<int>(camberBodies_.size())) {
        config.camberBody = camberBodies_[selectedBody].second;
        std::string error;
        if (!backend::SaveNativeUnderglow(config, error)) PushToast(ToastTone::Error, "Wheel camber", error.c_str());
    }
    SkipTop(area, m.lg);
    const char* help = "Tilt only your car's wheels inward. Other players keep straight wheels. Restart through RocketSwap to apply.";
    const float height = ListRowHeight(help, area.GetWidth() - m.xl * 2.f);
    auto panel = TakeTop(area, height + m.sm + SliderHeight() + m.lg * 2.f);
    Surface(panel);
    auto body = Inset(panel, m.xl, m.lg);
    ListRow(TakeTop(body, height), "Wheel camber", help, 0.f);
    SkipTop(body, m.sm);
    SliderOptions tilt;
    tilt.min = 0.f; tilt.max = 45.f; tilt.step = 1.f;
    tilt.displayScale = 1.f; tilt.format = "%.0f deg";
    tilt.disabled = !config.camberEnabled;
    if (Slider("##wheelCamberDegrees", TakeTop(body, SliderHeight()), config.camberDegrees, tilt)) {
        std::string error;
        if (!backend::SaveNativeUnderglow(config, error))
            PushToast(ToastTone::Error, "Wheel camber", error.c_str());
    }
    SkipTop(area, m.lg);
    ButtonOptions reset;
    reset.disabled = config.camberDegrees == 0.f;
    if (Button("##resetWheelCamber", TakeTop(area, m.controlMd), "Reset to straight wheels", reset)) {
        config.camberDegrees = 0.f;
        std::string error;
        const bool saved = backend::SaveNativeUnderglow(config, error);
        PushToast(saved ? ToastTone::Success : ToastTone::Error, "Wheel camber",
            saved ? "Straight wheels saved. Restart through RocketSwap to apply." : error.c_str());
    }
    ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea();
}

void MiscellaneousPage::DrawUnderglow(const ImRect& content, PageContext&) {
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##nativeUnderglow", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = PageColumn(content.GetWidth(), 900.f * scale);
    auto config = backend::LoadNativeUnderglow();
    bool enabled = config.enabled;
    const char* enableHelp = "Adds the Underglow tab to Customize Car on your next launch.";
    const float innerWidth = area.GetWidth() - m.xl * 2.f;
    auto control = TakeTop(area, ListRowHeight(enableHelp, innerWidth - ToggleSize().x - m.lg) + m.lg * 2.f);
    Surface(control);
    const auto toggle = ListRow(Inset(control, m.xl, m.lg), "Enable underglow",
                                enableHelp, ToggleSize().x);
    if (Toggle("##nativeUnderglowEnabled", toggle, enabled)) {
        std::string error;
        config.enabled = enabled;
        const bool saved = backend::SaveNativeUnderglow(config, error);
        PushToast(saved ? ToastTone::Success : ToastTone::Error, "Underglow",
            saved ? "Saved. Restart through RocketSwap to apply." : error.c_str());
    }
    SkipTop(area, m.md);
    const char* brightnessHelp = "Applies in the garage and matches on your next launch. 100% is the original brightness; go up to 200% for a stronger glow.";
    const float labelHeight = ListRowHeight(brightnessHelp, innerWidth - m.xl * 2.f);
    auto brightnessPanel = TakeTop(area, labelHeight + m.sm + SliderHeight() + m.lg * 2.f);
    Surface(brightnessPanel);
    auto brightnessBody = Inset(brightnessPanel, m.xl, m.lg);
    ListRow(TakeTop(brightnessBody, labelHeight), "Brightness", brightnessHelp, 0.f, !config.enabled);
    SkipTop(brightnessBody, m.sm);
    SliderOptions brightness;
    brightness.min = 0.f; brightness.max = backend::MaxUnderglowBrightness; brightness.step = 1.f;
    brightness.displayScale = 1.f; brightness.disabled = !config.enabled;
    if (Slider("##nativeUnderglowBrightness", Inset(TakeTop(brightnessBody, SliderHeight()), m.xl, 0.f), config.brightness, brightness)) {
        std::string error;
        if (!backend::SaveNativeUnderglow(config, error))
            PushToast(ToastTone::Error, "Underglow", error.c_str());
    }
    ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea();
}

void MiscellaneousPage::DrawLobby(const ImRect& content, PageContext& context) {
    auto* svc = context.services.titles;
    if (!svc) return;
    const auto& m = theme::M(); const auto& c = theme::C();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##lobbyArena", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = PageColumn(content.GetWidth(), 900.f * scale);
    auto* dl = ImGui::GetWindowDrawList();
    auto config = svc->MainMenuBackground();
    auto heading = TakeTop(area, 56.f * scale);
    draw::TextIn(dl, type::Role::SectionTitle, TakeTop(heading, type::LineHeight(type::Role::SectionTitle)), c.textPrimary, "Your lobby, your arena");
    draw::TextIn(dl, type::Role::Secondary, heading, c.textSecondary, "Choose the background behind your car. Restart through RocketSwap to see it.");
    SkipTop(area, m.lg);
    auto current = TakeTop(area, 80.f * scale); Surface(current);
    auto row = Inset(current, m.xl, m.lg);
    ButtonOptions reset; reset.size = ButtonSize::Small;
    reset.disabled = menuTask_.valid() || (backend::ExtraLobbyReady() && context.services.game->Status().running);
    const auto action = TakeRight(row, 155.f * scale); row.Max.x -= m.lg;
    const char* label = "Game default";
    for (const auto& arena : backend::LobbyBackgrounds) if (config.enabled && config.id == arena.id) label = arena.label;
    draw::TextIn(dl, type::Role::Caption, TakeTop(row, type::LineHeight(type::Role::Caption)), c.textTertiary, "CURRENT BACKGROUND");
    draw::TextIn(dl, type::Role::BodyStrong, row, c.textPrimary, label);
    if (Button("##restoreLobby", action, "Use game default", reset)) {
        config.enabled = false; config.extra = false;
        const bool saved = svc->SetMainMenuBackground(config);
        if (saved && backend::ExtraLobbyReady()) {
            menuTaskMode_ = 2;
            menuTask_ = std::async(std::launch::async, [services = context.services, assets = std::filesystem::u8path(context.assetsDir)] {
                return backend::ApplyExtraLobby(services, assets, true);
            });
        } else PushToast(saved ? ToastTone::Success : ToastTone::Error, "Lobby", saved ? "Game default selected. Restart through RocketSwap." : "Could not save the arena setting.");
    }
    SkipTop(area, m.xl);
    draw::TextIn(dl, type::Role::BodyStrong, TakeTop(area, type::LineHeight(type::Role::BodyStrong)), c.textPrimary, "Choose an arena");
    SkipTop(area, m.md);
    const int columns = area.GetWidth() >= 540.f * scale ? 2 : 1;
    const float cell = (area.GetWidth() - m.md * (columns - 1)) / columns;
    for (int i = 0; i < static_cast<int>(backend::LobbyBackgrounds.size()); ++i) {
        const auto& arena = backend::LobbyBackgrounds[i];
        const auto box = ImRect(area.Min.x + (cell + m.md) * (i % columns), area.Min.y + (62.f * scale + m.md) * (i / columns),
            area.Min.x + (cell + m.md) * (i % columns) + cell, area.Min.y + (62.f * scale + m.md) * (i / columns) + 62.f * scale);
        ButtonOptions option; option.disabled = menuTask_.valid();
        option.variant = config.enabled && config.id == arena.id ? ButtonVariant::Primary : ButtonVariant::Secondary;
        if (Button(arena.id, box, arena.label, option)) {
            config.enabled = true; config.extra = false; config.id = arena.id;
            const bool saved = svc->SetMainMenuBackground(config);
            PushToast(saved ? ToastTone::Success : ToastTone::Error, "Lobby", saved ? "Arena selected. Restart through RocketSwap." : "Could not save the arena setting.");
        }
    }
    SkipTop(area, ((static_cast<int>(backend::LobbyBackgrounds.size()) + columns - 1) / columns) * (62.f * scale + m.md));
    ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea();
}



void InputOverlayPage::Draw(const ImRect& content, PageContext& context) {
    const theme::Metrics& m = theme::M();
    ImRect area = PageContentRect(content, m.pageWideMaxWidth);
    const float width = area.GetWidth();
    PageHeader(TakeTop(area, PageHeaderHeight(app::PageDescription(app::PageId::InputOverlay), width)),
               "Input Overlay", app::PageDescription(app::PageId::InputOverlay));
    SkipTop(area, m.xl);
    area.Max.y = content.Max.y - m.pagePadY;
    DrawInputOverlay(area, context);
}

void InputOverlayPage::DrawEmbedded(const ImRect& content, PageContext& context) {
    DrawInputOverlay(content, context);
}

void MiscellaneousPage::DrawExtendedCamera(const ImRect& content, PageContext& context) {
    auto* svc = context.services.titles; if (!svc) return;
    auto config = svc->ExtendedCamera();
    const auto& m = theme::M(); const auto& c = theme::C();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##extendedCamera", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = PageColumn(content.GetWidth(), 860.f * scale);
    auto* dl = ImGui::GetWindowDrawList();

    const char* help = "Restart through RocketSwap, then adjust your sliders in Rocket League Settings > Camera.";
    auto control = TakeTop(area, ListRowHeight(help, area.GetWidth() - m.xl * 4.f - ToggleSize().x - m.x3l) + m.lg * 2.f);
    Surface(control);
    bool enabled = config.enabled;
    if (Toggle("##extendedCameraEnabled",
               ListRow(Inset(control, m.xl, m.lg), "Extended camera ranges", help, ToggleSize().x), enabled)) {
        config.enabled = enabled; svc->SetExtendedCamera(config);
    }
    SkipTop(area, m.xl);
    auto rangesBox = TakeTop(area, m.xl * 2.f + type::LineHeight(type::Role::BodyStrong) + m.md + m.controlMd * 7.f);
    Surface(rangesBox);
    auto rangesBody = Inset(rangesBox, m.xl);
    draw::TextIn(dl, type::Role::BodyStrong, TakeTop(rangesBody, type::LineHeight(type::Role::BodyStrong)), c.textPrimary, "Available ranges");
    SkipTop(rangesBody, m.md);
    const std::array<std::pair<const char*, const char*>, 7> ranges{{
        {"Field of view", "60 - 624"}, {"Distance", "100 - 1000"},
        {"Height", "40 - 1000"}, {"Angle", "-180 to 360"},
        {"Stiffness", "0 - 500"}, {"Swivel speed", "0.1 - 100"},
        {"Transition speed", "0.1 - 100"}
    }};
    for (const auto& range : ranges) {
        const auto row = TakeTop(rangesBody, m.controlMd);
        KeyValue(row, range.first, range.second, std::min(220.f * scale, rangesBody.GetWidth() * .55f));
    }
    ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea();
}

void MiscellaneousPage::DrawArenaThemes(const ImRect& content, PageContext& context) {
    if (arenaColorTask_.valid() && arenaColorTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const auto result = arenaColorTask_.get();
        if (result.first) arenaColorsLoaded_ = false;
        PushToast(result.first ? ToastTone::Success : ToastTone::Error, "Arena colors", result.second.c_str());
    }
    auto* svc = context.services.titles; if (!svc) return;
    if (!backend::arenaColorsBusy.load()) arenaDisplayConfig_ = svc->ArenaTheme();
    auto config = arenaDisplayConfig_; const auto& m = theme::M(); const auto& c = theme::C();
    if (!arenaColorsLoaded_) { arenaBlueHex_ = config.blueColor; arenaOrangeHex_ = config.orangeColor; arenaColorsLoaded_ = true; }
    ImGui::SetCursorScreenPos(content.Min); if (!BeginScrollArea("##arenaThemes", content.GetSize())) { EndScrollArea(); return; }
    const float scale = theme::Active().scale();
    ImRect area = PageColumn(content.GetWidth(), 1200.0f * scale);
    const bool twoColumns = area.GetWidth() >= 720.0f * scale;
    const float pickerHeight = 390.0f * scale;
    const float colorsHeight = twoColumns ? pickerHeight : pickerHeight * 2.0f + m.lg;
    const float panelHeight = colorsHeight + 210.0f * scale;
    ImRect panel = TakeTop(area, panelHeight); Surface(panel);
    ImRect body = Inset(panel, m.x3l, m.xxl); ImDrawList* dl = ImGui::GetWindowDrawList();
    draw::TextIn(dl, type::Role::SectionTitle, TakeTop(body, type::LineHeight(type::Role::SectionTitle)), c.textPrimary, "Arena team theme", draw::Align::Left);
    SkipTop(body, m.xs); draw::TextIn(dl, type::Role::Secondary, TakeTop(body, type::LineHeight(type::Role::Secondary)), c.textSecondary, "Changes the local blue/orange palette used after login and inside arenas.", draw::Align::Left); SkipTop(body, m.xl);
    auto colorPicker = [&](const ImRect& bounds, const char* id, const char* label,
                           std::string& hex, bool blueTeam) {
        Surface(bounds, SurfaceLevel::Raised, m.radiusMd);
        ImRect picker = Inset(bounds, m.xl, m.lg);
        float previewRgb[3]{1.0f, 1.0f, 1.0f}; ParseArenaHex(hex, previewRgb);
        draw::TextIn(dl, type::Role::BodyStrong,
                     TakeTop(picker, type::LineHeight(type::Role::BodyStrong)), c.textPrimary,
                     label, draw::Align::Left);
        const float chip = 18.0f * scale;
        const ImRect chipBox(ImVec2(bounds.Max.x - m.xl - chip, bounds.Min.y + m.lg),
                             ImVec2(bounds.Max.x - m.xl, bounds.Min.y + m.lg + chip));
        draw::Rect(dl, chipBox, ImGui::ColorConvertFloat4ToU32(
            ImVec4(previewRgb[0], previewRgb[1], previewRgb[2], 1.0f)), chip * 0.5f);
        draw::RectOutline(dl, chipBox, c.borderStrong, chip * 0.5f);
        SkipTop(picker, m.md);
        float value[3]{previewRgb[0], previewRgb[1], previewRgb[2]};
        bool apply = false;
        // Full hue/saturation disc: there is deliberately no triangle inside.
        if (ColorWheel(id, TakeTop(picker, 250.0f * scale), value)) {
            hex = ArenaHexFromColor(value); apply = true;
        }
        SkipTop(picker, m.lg);
        TextFieldOptions hexOptions; hexOptions.placeholder = "RRGGBB"; hexOptions.maxLength = 6;
        std::string edited = hex; if (!edited.empty() && edited.front() == '#') edited.erase(0, 1);
        ImRect hexRow = TakeTop(picker, SearchFieldHeight());
        const float labelWidth = 52.0f * scale;
        draw::TextIn(dl, type::Role::BodyStrong,
                     ImRect(hexRow.Min, ImVec2(hexRow.Min.x + labelWidth, hexRow.Max.y)),
                     c.textSecondary, "HEX", draw::Align::Left);
        if (TextField((std::string(id) + "Hex").c_str(),
                      ImRect(hexRow.Min.x + labelWidth, hexRow.Min.y,
                             std::min(hexRow.Min.x + labelWidth + 180.0f * scale, hexRow.Max.x), hexRow.Max.y),
                      edited, hexOptions)) {
            float parsed[3]{};
            if (ParseArenaHex("#" + edited, parsed)) { hex = ArenaHexFromColor(parsed); apply = true; }
            else { hex = "#" + edited; }  // keep partial input visible while typing
        }
        if (apply) {
            if (blueTeam) config.blueColor = hex; else config.orangeColor = hex;
            // Edits stay local until Apply, so closing a picker does not
            // silently change the active proxy or ignore a save failure.
        }
    };
    ImRect colors = TakeTop(body, colorsHeight);
    ImRect left, right;
    if (twoColumns) {
        const float half = (colors.GetWidth() - m.lg) * 0.5f;
        left = ImRect(colors.Min, ImVec2(colors.Min.x + half, colors.Max.y));
        right = ImRect(ImVec2(left.Max.x + m.lg, colors.Min.y), colors.Max);
    } else {
        left = ImRect(colors.Min, ImVec2(colors.Max.x, colors.Min.y + pickerHeight));
        right = ImRect(ImVec2(colors.Min.x, left.Max.y + m.lg), colors.Max);
    }
    colorPicker(left, "##arenaBlueWheel", "Blue team", arenaBlueHex_, true);
    colorPicker(right, "##arenaOrangeWheel", "Orange team", arenaOrangeHex_, false);
    SkipTop(body, m.md); draw::TextIn(dl, type::Role::Secondary, TakeTop(body, type::LineHeight(type::Role::Secondary)), c.textSecondary, backend::arenaColorsBusy.load() ? "Preparing arena colors and preserving your equipped items..." : "Close Rocket League, apply your colors, then launch again.", draw::Align::Left);
    SkipTop(body, m.lg);
    ButtonOptions apply; apply.variant = ButtonVariant::Primary;
    ButtonOptions restore; restore.variant = ButtonVariant::Secondary;
    const float applyWidth = ButtonWidth("Apply colors", apply);
    const float restoreWidth = ButtonWidth("Restore stock", restore);
    ImRect buttons = TakeTop(body, ButtonHeight(apply.size));
    if (Button("##applyArenaColors", ImRect(buttons.Min.x, buttons.Min.y,
            buttons.Min.x + applyWidth, buttons.Max.y), "Apply colors", apply))
        StartArenaColors(context, false);
    if (Button("##restoreArenaColors", ImRect(buttons.Min.x + applyWidth + m.md, buttons.Min.y,
            buttons.Min.x + applyWidth + m.md + restoreWidth, buttons.Max.y),
            "Restore stock", restore)) StartArenaColors(context, true);
    ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea();
}

void MiscellaneousPage::DrawInputOverlay(const ImRect& content, PageContext& context) {
    auto* svc = context.services.inputOverlay;
    const auto& m = theme::M(); const auto& c = theme::C();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##inputOverlay", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = PageColumn(content.GetWidth(), std::round(900.0f * scale));
    ImRect panel = TakeTop(area, std::round(590.0f * scale)); Surface(panel);
    ImRect body = Inset(panel, m.x3l, m.xxl); ImDrawList* dl = ImGui::GetWindowDrawList();
    draw::TextIn(dl, type::Role::SectionTitle,
                 TakeTop(body, type::LineHeight(type::Role::SectionTitle)), c.textPrimary,
                 "Overlay designer", draw::Align::Left);
    SkipTop(body, m.xs);
    draw::TextIn(dl, type::Role::Secondary,
                 TakeTop(body, type::LineHeight(type::Role::Secondary)), c.textSecondary,
                 "Choose the input style, appearance and position used over Rocket League.",
                 draw::Align::Left);
    SkipTop(body, m.xl);

    backend::InputOverlayConfig config = svc ? svc->Config(overlayMode_) : backend::InputOverlayConfig{};

    ImRect modeRow = TakeTop(body, std::round(56.0f * scale));
    draw::TextIn(dl, type::Role::BodyStrong, modeRow, c.textPrimary, "Input style", draw::Align::Left);
    static const std::vector<std::string> modes = {
        "Xbox controller", "PlayStation 4", "PlayStation 5", "Keyboard + Mouse"};
    const float dropdownWidth = std::round(240.0f * scale);
    ImRect dropdown(modeRow.Max.x - dropdownWidth, modeRow.GetCenter().y - DropdownHeight() * 0.5f,
                    modeRow.Max.x, modeRow.GetCenter().y + DropdownHeight() * 0.5f);
    // Live-switch the running overlay when the type changes.
    if (Dropdown("##overlayMode", dropdown, modes, overlayMode_) && svc && svc->IsRunning()) svc->Start(overlayMode_);
    SkipTop(body, m.md);

    static const std::vector<std::string> xboxColors = {"Black", "White", "White + red"};
    static const std::vector<std::string> ps4Colors = {"Black", "White", "White + red", "Red", "Blue"};
    static const std::vector<std::string> ps5Colors = {"White", "White + red", "Black"};
    static const std::vector<std::string> kbmColors = {"White", "Teal", "Red", "Green", "Purple"};
    const std::vector<std::string>& colors = overlayMode_ == 1 ? ps4Colors : overlayMode_ == 2 ? ps5Colors : overlayMode_ == 3 ? kbmColors : xboxColors;
    auto displayColor = [](const std::string& value) {
        if (value == "whitered") return std::string("White + red");
        std::string label = value; if (!label.empty()) label[0] = static_cast<char>(std::toupper(label[0])); return label;
    };
    int colorIndex = 0; const std::string currentColor = displayColor(config.color);
    for (size_t i = 0; i < colors.size(); ++i) if (colors[i] == currentColor) colorIndex = static_cast<int>(i);
    ImRect row = TakeTop(body, std::round(52.0f * scale));
    ImRect colorDrop(row.Max.x - dropdownWidth, row.GetCenter().y - DropdownHeight() * 0.5f,
                     row.Max.x, row.GetCenter().y + DropdownHeight() * 0.5f);
    draw::TextIn(dl, type::Role::BodyStrong, row, c.textPrimary,
                 overlayMode_ == 3 ? "Pressed-key color" : "Controller color", draw::Align::Left);
    if (Dropdown("##inputColor", colorDrop, colors, colorIndex) && svc) {
        std::string value = colors[static_cast<size_t>(colorIndex)];
        std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        value.erase(std::remove(value.begin(), value.end(), ' '), value.end()); value.erase(std::remove(value.begin(), value.end(), '+'), value.end());
        config.color = value; svc->SetConfig(overlayMode_, config);
    }
    SkipTop(body, m.md);

    SliderOptions opacity; opacity.min = 0.3f; opacity.max = 1.0f; opacity.step = 0.05f;
    opacity.format = "%.0f%%"; opacity.displayScale = 100.0f;
    row = TakeTop(body, std::round(52.0f * scale));
    if (Slider("##inputOpacity", ListRow(row, "Opacity", "Transparency of the complete overlay.",
               std::round(260.0f * scale)), config.opacity, opacity) && svc) svc->SetConfig(overlayMode_, config);
    SkipTop(body, m.md);
    SliderOptions size; size.min = 0.5f; size.max = 2.0f; size.step = 0.05f;
    size.format = "%.0f%%"; size.displayScale = 100.0f;
    row = TakeTop(body, std::round(52.0f * scale));
    if (Slider("##inputSize", ListRow(row, "Overlay size", "Scale the controller or keyboard display.",
               std::round(260.0f * scale)), config.scale, size) && svc) svc->SetConfig(overlayMode_, config);
    SkipTop(body, m.md);

    static const std::vector<std::string> positions = {"Top left", "Top center", "Top right", "Center left", "Center", "Center right", "Bottom left", "Bottom center", "Bottom right"};
    const float xs[] = {0, .5f, 1, 0, .5f, 1, 0, .5f, 1}; const float ys[] = {0, 0, 0, .5f, .5f, .5f, 1, 1, 1};
    int positionIndex = 0; float best = 99.0f;
    for (int i = 0; i < 9; ++i) { const float d = std::abs(config.posX-xs[i])+std::abs(config.posY-ys[i]); if(d<best){best=d;positionIndex=i;} }
    row = TakeTop(body, std::round(52.0f * scale));
    ImRect positionDrop(row.Max.x - dropdownWidth, row.GetCenter().y - DropdownHeight() * .5f,
                        row.Max.x, row.GetCenter().y + DropdownHeight() * .5f);
    draw::TextIn(dl, type::Role::BodyStrong, row, c.textPrimary, "Screen position", draw::Align::Left);
    if (Dropdown("##inputPosition", positionDrop, positions, positionIndex) && svc) {
        config.posX = xs[positionIndex]; config.posY = ys[positionIndex]; svc->SetConfig(overlayMode_, config);
    }
    SkipTop(body, m.md);

    row = TakeTop(body, std::round(52.0f * scale));
    if (Toggle("##inputOnlyOverGame", ListRow(row, "Only over Rocket League",
               "Hide the input display whenever the game is not the active window.",
               ToggleSize().x), config.onlyOverGame) && svc)
        svc->SetConfig(overlayMode_, config);
    SkipTop(body, m.md);

    bool running = svc && svc->IsRunning();
    row = TakeTop(body, std::round(52.0f * scale));
    if (Toggle("##overlayShow", ListRow(row, "Show overlay",
               "Appears only while Rocket League is running. Press Esc on the overlay to close it.",
               ToggleSize().x), running) && svc) {
        if (running) svc->Start(overlayMode_); else svc->Stop();
    }
    ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea();
}

void MiscellaneousPage::DrawPerformance(const ImRect& content, PageContext&) {
    auto& overlay = app::GameFpsOverlay::Instance();
    const auto& m = theme::M(); const auto& c = theme::C();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##performanceCounter", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = PageColumn(content.GetWidth(), std::round(720.0f * scale));
    ImRect panel = TakeTop(area, std::round(432.0f * scale)); Surface(panel);
    ImRect body = Inset(panel, m.x3l, m.xxl); ImDrawList* dl = ImGui::GetWindowDrawList();
    draw::TextIn(dl, type::Role::SectionTitle,
                 TakeTop(body, type::LineHeight(type::Role::SectionTitle)), c.textPrimary,
                 "Performance counter", draw::Align::Left);
    SkipTop(body, m.xs);
    draw::TextIn(dl, type::Role::Secondary,
                 TakeTop(body, type::LineHeight(type::Role::Secondary)), c.textSecondary,
                 "A lightweight FPS and frame-time readout for Rocket League only.",
                 draw::Align::Left);
    SkipTop(body, m.xl);

    bool enabled = overlay.enabled();
    ImRect row = TakeTop(body, std::round(52.0f * scale));
    if (Toggle("##fpsCounterEnabled", ListRow(row, "Show in game",
               "Automatically hides when RocketLeague.exe closes.", ToggleSize().x), enabled))
        overlay.SetEnabled(enabled);
    SkipTop(body, m.md);

    bool fps = overlay.showFps();
    row = TakeTop(body, std::round(48.0f * scale));
    if (Toggle("##showFps", ListRow(row, "Frames per second", nullptr, ToggleSize().x), fps))
        overlay.SetShowFps(fps);
    bool frameTime = overlay.showFrameTime();
    row = TakeTop(body, std::round(48.0f * scale));
    if (Toggle("##showFrameTime", ListRow(row, "Frame time (ms)", nullptr, ToggleSize().x), frameTime))
        overlay.SetShowFrameTime(frameTime);
    float counterSize = overlay.size();
    SliderOptions sizeOptions;
    sizeOptions.min = 0.5f; sizeOptions.max = 3.0f; sizeOptions.step = 0.05f;
    sizeOptions.format = "%.0f%%"; sizeOptions.displayScale = 100.0f;
    row = TakeTop(body, std::round(52.0f * scale));
    if (Slider("##fpsCounterSize", ListRow(row, "Counter size",
               "Resize the in-game FPS and frame-time readout.", std::round(240.0f * scale)),
               counterSize, sizeOptions))
        overlay.SetSize(counterSize);
    SkipTop(body, m.md);
    ImRect position = TakeTop(body, std::round(56.0f * scale));
    draw::TextIn(dl, type::Role::BodyStrong, position, c.textPrimary, "Screen position", draw::Align::Left);
    static const std::vector<std::string> corners = {"Top left", "Top right", "Bottom left", "Bottom right"};
    int corner = overlay.corner();
    const float dropdownWidth = std::round(220.0f * scale);
    ImRect dropdown(position.Max.x - dropdownWidth, position.GetCenter().y - DropdownHeight() * 0.5f,
                    position.Max.x, position.GetCenter().y + DropdownHeight() * 0.5f);
    if (Dropdown("##fpsCorner", dropdown, corners, corner)) overlay.SetCorner(corner);
    ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea();
}

}  // namespace rs::ui
