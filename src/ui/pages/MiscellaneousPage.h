#pragma once

#include <future>

#include "ui/pages/CarColorsPage.h"
#include "ui/pages/Page.h"
#include "ui/pages/PingDiagnosticsPage.h"
#include "ui/pages/CustomSoundsPage.h"
#include "ui/pages/QuickChatPage.h"
#include "ui/pages/CustomCarsPage.h"
#include "ui/pages/WheelTrimPage.h"
#include "backend/MatchMap.h"

namespace rs::ui {

class MiscellaneousPage : public IPage {
public:
    void Draw(const ImRect& content, PageContext& context) override;

protected:
    void DrawArenaThemes(const ImRect& content, PageContext& context);
    void StartArenaColors(PageContext& context, bool restore);
    void DrawExtendedCamera(const ImRect& content, PageContext& context);
    void DrawPerformance(const ImRect& content, PageContext& context);
    void DrawLobby(const ImRect& content, PageContext& context);
    void DrawAppearance(const ImRect& content, PageContext& context);
    void DrawResetIndicator(const ImRect& content, PageContext& context);
    void DrawDemoSmoke(const ImRect& content, PageContext& context);
    void DrawInviteById(const ImRect& content, PageContext& context);
    void DrawAutoGG(const ImRect& content, PageContext& context);
    void DrawCarTrim(const ImRect& content, PageContext& context);
    void DrawBoostColors(const ImRect& content, PageContext& context);
    void DrawInstantSuite(const ImRect& content, PageContext& context);
    void DrawAerialTrainer(const ImRect& content, PageContext& context);
    void DrawWheelCamber(const ImRect& content, PageContext& context);
    void DrawMatchMap(const ImRect& content, PageContext& context);
    void DrawMapMerge(const ImRect& content, PageContext& context);
    void DrawInputOverlay(const ImRect& content, PageContext& context);
    void DrawFakeCredits(const ImRect& content, PageContext& context);
    void DrawFakeDrops(const ImRect& content, PageContext& context);
    CarColorsPage carColors_;
    PingDiagnosticsPage pingDiagnostics_;
    CustomSoundsPage customSounds_;
    QuickChatPage quickChats_;
    CustomCarsPage customCars_;
    WheelTrimPage wheelTrim_;
    bool showUnavailableLobbyMaps_ = false;
    int selectedTab_ = 0;
    std::vector<std::pair<std::string, std::string>> camberBodies_;
    std::vector<backend::MatchMapOption> matchMaps_;
    std::string matchMapSearch_;
    std::string matchMapScannedRoot_;
    std::string lobbySearch_;
    std::string headlightHex_;
    std::string flipResetHex_;
    std::string carTrimHex_;
    std::string boostColorHex_;
    bool arenaColorsLoaded_ = false;
    std::string arenaBlueHex_;
    std::string arenaOrangeHex_;
    backend::ArenaThemeConfig arenaDisplayConfig_;
    std::future<std::pair<bool, std::string>> arenaColorTask_;
    std::string inviteInput_;
    std::string inviteNameInput_;
    std::vector<std::pair<std::string, std::string>> savedInvites_;
    bool savedInvitesLoaded_ = false;
    int overlayMode_ = 0;  // 0 Xbox, 1 PS4, 2 PS5, 3 Keyboard+Mouse
    std::string pluginSearch_;
    int pluginCategory_ = 0;  // 0 All, 1 Visuals, 2 Gameplay, 3 Utility
    std::string fakeCreditsInput_;
    std::string fakeTourCreditsInput_;
    bool fakeCreditsLoaded_ = false;
    int pendingFakeCreditsAction_ = 0;  // 1=credits toggle, 2=tour toggle, 3=credits save, 4=tour save
    int pendingFakeCreditsAmount_ = 0;
    bool dropBusy_ = false;
    std::array<int, 6> dropQuantities_{1, 1, 1, 1, 1, 1};
    std::future<std::pair<bool, std::string>> dropTask_;
};

class InputOverlayPage final : public MiscellaneousPage {
public:
    void Draw(const ImRect& content, PageContext& context) override;
    void DrawEmbedded(const ImRect& content, PageContext& context);
};

}  // namespace rs::ui
