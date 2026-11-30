// Application lifecycle.
//
// Owns the window, the graphics device, the ImGui context, the placeholder
// backend and the shell, and drives one frame per display refresh.
#pragma once

#include <memory>
#include <string>
#include <chrono>
#include <future>
#include <filesystem>

#include "app/AppState.h"
#include "app/DiscordPresence.h"
#include "app/UpdateService.h"
#include "app/platform/D3D11Renderer.h"
#include "app/platform/TextureStore.h"
#include "app/platform/Win32Window.h"
#include "backend/Services.h"
#include "backend/QuickChat.h"
#include "ui/Shell.h"

namespace rs::app {

class Application {
public:
    Application();
    ~Application();

    // Returns a process exit code. Any startup failure is reported to the user
    // before returning.
    int Run();

private:
    bool Initialize();
    void Shutdown();
    void RenderFrame();
    void MonitorGameEvents();
    void MonitorGameClose();
    void MonitorUpdateCheck();
    void SyncThemeWithPreferences(bool force);
    static std::string LocateAssets();

    platform::Win32Window window_;
    platform::D3D11Renderer renderer_;
    platform::TextureStore textures_;

    AppState state_;
    std::unique_ptr<backend::PlaceholderBackend> backend_;
    std::unique_ptr<backend::quickchat::Runtime> quickChats_;
    ui::Shell shell_;
    DiscordPresence discordPresence_;

    std::string assetsDir_;
    bool imguiReady_ = false;
    bool rendering_ = false;
    bool gameWasRunning_ = false;
    bool gameStateKnown_ = false;
    std::filesystem::file_time_type gameLogNotBefore_ = std::filesystem::file_time_type::min();
    bool sessionSwapsRestored_ = false;
    std::chrono::steady_clock::time_point nextGameCheck_{};
    struct GameCloseOutcome {
        bool ok = false;
        bool restorationAttempted = false;
        bool swapsRestored = false;
        std::string message;
    };
    struct GameExitCleanupOutcome {
        std::string diagnostic;
        bool swapsRestored = true;
        std::string swapsError;
        std::pair<bool, std::string> runtimeRestored{true, {}};
        bool introOk = true;
        std::string introError;
    };
    std::future<UpdateCheckResult> updateCheck_;
    std::future<GameCloseOutcome> gameCloseTask_;
    std::future<GameExitCleanupOutcome> gameExitCleanupTask_;
    unsigned int closeToast_ = 0;
    bool updateCheckHandled_ = false;

    // Cached so the theme is only rebuilt when something actually changed.
    std::string appliedAccent_;
    theme::Surface appliedSurface_ = theme::Surface::Charcoal;
    float appliedScale_ = 0.0f;
};

}  // namespace rs::app
