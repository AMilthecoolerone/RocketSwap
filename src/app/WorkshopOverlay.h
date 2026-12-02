#pragma once

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "app/platform/D3D11Renderer.h"
#include "app/platform/TextureStore.h"
#include "backend/Types.h"

struct ImFont;
struct ImGuiContext;

namespace rs::app {

// Floating, hotkey-toggled in-game switcher for pre-installed Workshop maps.
// Renders into its own isolated non-activating Win32/D3D11/ImGui surface over
// Rocket League without injecting anything into RocketLeague.exe or stealing focus.
class WorkshopOverlay {
public:
    static WorkshopOverlay& Instance();

    void Initialize(const std::filesystem::path& assetsDir);
    void Shutdown();

    void ReloadSettings();
    void Tick(const std::filesystem::path& cookedDir, bool gameRunning);

    void SetOpen(bool open);
    void Toggle();
    bool IsOpen() const { return open_; }

private:
    WorkshopOverlay() = default;
    ~WorkshopOverlay() = default;
    WorkshopOverlay(const WorkshopOverlay&) = delete;
    WorkshopOverlay& operator=(const WorkshopOverlay&) = delete;

    static LRESULT CALLBACK WndProcThunk(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    bool EnsureWindow();
    bool EnsureSurface();
    void DestroySurface();
    void DestroyOverlayWindow();

    void UpdateBoundsOverGame(HWND gameWindow);
    void HandleTriggers(bool gameForeground, HWND gameWindow);
    void HandleNavigation();
    void LaunchSelected();
    std::vector<int> FilteredSlotIndices() const;
    platform::Texture ResolveThumbnail(const std::string& path);
    void Render();

    std::filesystem::path assetsDir_;
    std::filesystem::path cookedDir_;
    backend::WorkshopOverlaySettings settings_{};

    HWND hwnd_ = nullptr;
    HWND lastGameHwnd_ = nullptr;
    DWORD lastGamePid_ = 0;
    platform::D3D11Renderer renderer_;
    platform::TextureStore textures_;
    ImGuiContext* imguiCtx_ = nullptr;
    ImFont* fontRegular_ = nullptr;
    ImFont* fontSemiBold_ = nullptr;

    bool initialized_ = false;
    bool open_ = false;
    bool scrollToSelected_ = false;
    bool warnedFullscreen_ = false;
    float dpiScale_ = 1.0f;
    int width_ = 760;
    int height_ = 540;
    RECT lastGameRect_{};

    std::vector<backend::InstalledWorkshopSlot> slots_;
    int selectedIndex_ = 0;
    std::string selectedCategory_;

    backend::WorkshopLaunchTicket activeTicket_{};
    backend::WorkshopLaunchPollState pollState_ = backend::WorkshopLaunchPollState::Idle;
    std::string statusBanner_;
    std::int64_t launchedAutoCloseAtMs_ = 0;
    std::int64_t nonForegroundSinceMs_ = 0;
    std::int64_t lastSettingsPollMs_ = 0;

    bool hotkeyWasDown_ = false;
    bool chordWasDown_ = false;
    bool escWasDown_ = false;
    bool upWasDown_ = false;
    bool downWasDown_ = false;
    bool enterWasDown_ = false;
    bool padUpWasDown_ = false;
    bool padDownWasDown_ = false;
    bool padAWasDown_ = false;
    bool padBWasDown_ = false;
};

}  // namespace rs::app
