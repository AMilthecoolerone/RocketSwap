// Borderless top-level window with custom chrome.
//
// The standard frame is removed in WM_NCCALCSIZE but WS_THICKFRAME is kept, so
// the window still snaps, resizes from its edges, shows the Windows 11 rounded
// corners and drop shadow, and offers the Snap Layouts flyout from the
// maximise button. The UI layer tells the window which pixels are draggable
// each frame; hit-testing stays in one place.
#pragma once

#include <windows.h>

#include <functional>
#include <string>

#include <imgui.h>

namespace rs::platform {

struct WindowConfig {
    std::wstring title = L"RocketSwap";
    std::wstring className = L"RocketSwapShell";
    std::wstring iconPath;  // Optional .ico override for window/taskbar/tray icons
    int width = 1440;
    int height = 900;
    int minWidth = 940;
    int minHeight = 620;
};

class Win32Window {
public:
    Win32Window() = default;
    ~Win32Window();
    Win32Window(const Win32Window&) = delete;
    Win32Window& operator=(const Win32Window&) = delete;

    bool Create(const WindowConfig& config);
    void Destroy();
    void Show(int showCommand);

    // Drains the message queue. Returns false once the window has closed.
    bool PumpMessages();

    HWND handle() const { return hwnd_; }
    ImVec2 clientSize() const;
    float dpiScale() const { return dpiScale_; }
    bool animationsEnabled() const { return animationsEnabled_; }
    bool maximized() const;
    bool minimized() const;

    void Minimize();
    void ToggleMaximize();
    void Close();
    // Updates the window, taskbar, and system tray icon live; empty path restores default.
    void SetIconPath(const std::wstring& iconPath);

    // --- chrome hand-off, refreshed by the shell every frame ---------------

    // True while the cursor sits on a strip that should drag the window.
    void SetCaptionHit(bool value) { captionHit_ = value; }
    // Client-space rectangle of the maximise button, used to offer the
    // Windows 11 Snap Layouts flyout. Pass an empty rect to disable.
    void SetMaximizeButtonRect(const RECT& rect) { maximizeButton_ = rect; }
    bool maximizeButtonHovered() const { return maximizeHovered_; }

    // --- callbacks --------------------------------------------------------

    // Invoked while the user is live-resizing so the surface keeps painting.
    std::function<void()> onPaint;
    std::function<void(int width, int height)> onResize;
    std::function<void(float scale)> onDpiChanged;
    // Return false to keep the app alive (used while Rocket League still has
    // swap-patched packages open and cleanup cannot safely finish yet).
    std::function<bool()> onCloseRequested;

private:
    static LRESULT CALLBACK WndProcThunk(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HitTest(POINT screenPoint) const;
    void ApplyFrameAttributes();
    void RefreshAnimationPreference();
    bool AddTrayIcon();
    void RemoveTrayIcon();
    void RestoreFromTray();
    int FrameThickness() const;

    HWND hwnd_ = nullptr;
    HICON customIconBig_ = nullptr;
    HICON customIconSmall_ = nullptr;
    std::wstring className_;
    WindowConfig config_;
    float dpiScale_ = 1.0f;
    bool animationsEnabled_ = true;
    bool running_ = false;
    bool trayIcon_ = false;
    bool captionHit_ = false;
    bool maximizeHovered_ = false;
    bool maximizePressed_ = false;
    RECT maximizeButton_{0, 0, 0, 0};
};

}  // namespace rs::platform
