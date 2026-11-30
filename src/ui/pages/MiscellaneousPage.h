#pragma once

#include <future>

#include "ui/pages/CarColorsPage.h"
#include "ui/pages/Page.h"
#include "ui/pages/PingDiagnosticsPage.h"
#include "ui/pages/CustomSoundsPage.h"
#include "ui/pages/QuickChatPage.h"
#include "ui/pages/CustomCarsPage.h"
#include "ui/pages/WheelTrimPage.h"
#include "backend/MenuCustomization.h"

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
    void DrawInstantSuite(const ImRect& content, PageContext& context);
    void DrawWheelCamber(const ImRect& content, PageContext& context);
    void DrawUnderglow(const ImRect& content, PageContext& context);
    void DrawInputOverlay(const ImRect& content, PageContext& context);
    CarColorsPage carColors_;
    PingDiagnosticsPage pingDiagnostics_;
    CustomSoundsPage customSounds_;
    QuickChatPage quickChats_;
    CustomCarsPage customCars_;
    WheelTrimPage wheelTrim_;
    std::future<std::pair<bool, std::string>> menuTask_;
    int menuTaskMode_ = 0;
    int selectedTab_ = 0;
    std::vector<std::pair<std::string, std::string>> camberBodies_;
    bool arenaColorsLoaded_ = false;
    std::string arenaBlueHex_;
    std::string arenaOrangeHex_;
    backend::ArenaThemeConfig arenaDisplayConfig_;
    std::future<std::pair<bool, std::string>> arenaColorTask_;
    int overlayMode_ = 0;  // 0 Xbox, 1 PS4, 2 PS5, 3 Keyboard+Mouse
};

class InputOverlayPage final : public MiscellaneousPage {
public:
    void Draw(const ImRect& content, PageContext& context) override;
    void DrawEmbedded(const ImRect& content, PageContext& context);
};

}  // namespace rs::ui
