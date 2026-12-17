#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "app/platform/D3D11Renderer.h"
#include "app/platform/TextureStore.h"
#include "backend/Services.h"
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
    void SetCatalog(backend::IWorkshopCatalog* catalog);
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
    void LaunchSlot(const backend::InstalledWorkshopSlot& slot);
    void RefreshSlotsAndPending();
    void StartDownload(const backend::WorkshopMap& map);
    // Plays a catalog map that is in a slot, or downloads it otherwise.
    void ActivateCatalogMap(int mapIndex);
    void JoinDownloadThread();
    void SetSearchActive(bool active);
    void ProcessSearchInputs();
    std::vector<int> FilteredSlotIndices() const;
    std::vector<int> FilteredCatalogIndices() const;
    platform::Texture ResolveThumbnail(const std::string& path);
    void Render();

    std::filesystem::path assetsDir_;
    std::filesystem::path cookedDir_;
    backend::WorkshopOverlaySettings settings_{};
    backend::IWorkshopCatalog* catalog_ = nullptr;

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
    bool keyboardNav_ = false;  // show the selected row only after keyboard/controller use
    bool warnedFullscreen_ = false;
    float dpiScale_ = 1.0f;
    int width_ = 880;
    int height_ = 600;
    RECT lastGameRect_{};

    enum class Tab { Play = 0, Download = 1 };
    Tab activeTab_ = Tab::Play;

    std::vector<backend::InstalledWorkshopSlot> slots_;
    std::vector<backend::PendingWorkshopInstall> pendingInstalls_;
    int selectedIndex_ = 0;
    std::string selectedCategory_;

    std::string downloadFilter_ = "All";
    std::string searchQuery_;
    std::atomic<bool> searchActive_{false};
    HHOOK searchHook_ = nullptr;
    std::mutex searchMutex_;
    std::string searchPendingOps_;
    int catalogPage_ = 0;
    int catalogSelected_ = 0;  // position in FilteredCatalogIndices()
    std::thread downloadThread_;
    std::atomic<bool> downloadBusy_{false};
    std::mutex downloadMutex_;
    std::string downloadingMapId_;
    std::string downloadingMapName_;
    std::string lastInstalledLiveMapId_;
    std::string downloadResultMessage_;
    bool downloadResultOk_ = true;
    std::atomic<bool> pendingRefreshAfterDownload_{false};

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
    bool leftWasDown_ = false;
    bool rightWasDown_ = false;
    bool enterWasDown_ = false;
    bool padUpWasDown_ = false;
    bool padDownWasDown_ = false;
    bool padLeftWasDown_ = false;
    bool padRightWasDown_ = false;
    bool padAWasDown_ = false;
    bool padBWasDown_ = false;
};

}  // namespace rs::app
