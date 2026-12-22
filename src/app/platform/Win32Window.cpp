#include "app/platform/Win32Window.h"

#include <dwmapi.h>
#include <windowsx.h>
#include <shellapi.h>

#include <algorithm>

#include <imgui.h>

// Provided by imgui_impl_win32.cpp.
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam,
                                                             LPARAM lParam);

namespace rs::platform {
namespace {

constexpr int kResizeBorder = 6;  // logical px; scaled by DPI at use sites
constexpr UINT kTrayMessage = WM_APP + 71;
constexpr UINT kMinimizeToTray = 0x1F10;
const UINT kTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

bool IsZoomedWindow(HWND hwnd) {
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    return GetWindowPlacement(hwnd, &placement) != 0 && placement.showCmd == SW_SHOWMAXIMIZED;
}

bool PointInRect(const RECT& rect, POINT point) {
    return point.x >= rect.left && point.x < rect.right && point.y >= rect.top &&
           point.y < rect.bottom;
}

}  // namespace

Win32Window::~Win32Window() {
    Destroy();
}

bool Win32Window::Create(const WindowConfig& config) {
    config_ = config;
    className_ = config.className;
    RefreshAnimationPreference();

    // Per-monitor v2 keeps the non-client area, cursor and DPI changes coherent
    // when the window is dragged between displays with different scaling.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = &Win32Window::WndProcThunk;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;  // D3D owns every pixel; never let GDI clear
    wc.lpszClassName = className_.c_str();
    const HICON defaultIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
    if (!config.iconPath.empty()) {
        customIconBig_ = static_cast<HICON>(LoadImageW(
            nullptr, config.iconPath.c_str(), IMAGE_ICON,
            GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_LOADFROMFILE));
        customIconSmall_ = static_cast<HICON>(LoadImageW(
            nullptr, config.iconPath.c_str(), IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_LOADFROMFILE));
    }
    wc.hIcon = customIconBig_ ? customIconBig_ : defaultIcon;
    wc.hIconSm = customIconSmall_ ? customIconSmall_ : wc.hIcon;
    if (RegisterClassExW(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    const UINT dpi = GetDpiForSystem();
    dpiScale_ = static_cast<float>(dpi) / 96.0f;

    const int width = static_cast<int>(config.width * dpiScale_);
    const int height = static_cast<int>(config.height * dpiScale_);
    const int x = (GetSystemMetrics(SM_CXSCREEN) - width) / 2;
    const int y = (GetSystemMetrics(SM_CYSCREEN) - height) / 2;

    hwnd_ = CreateWindowExW(0, className_.c_str(), config.title.c_str(),
                            WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, x, std::max(0, y), width,
                            height, nullptr, nullptr, wc.hInstance, this);
    if (hwnd_ == nullptr) {
        return false;
    }

    dpiScale_ = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;
    if (customIconBig_) SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(customIconBig_));
    if (customIconSmall_) SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(customIconSmall_));
    ApplyFrameAttributes();
    if (HMENU menu = GetSystemMenu(hwnd_, FALSE)) {
        InsertMenuW(menu, SC_CLOSE, MF_BYCOMMAND | MF_STRING, kMinimizeToTray, L"Minimize to tray");
    }
    running_ = true;
    AddTrayIcon();
    return true;
}

void Win32Window::ApplyFrameAttributes() {
    // Dark title bar affects the system menu and the DWM border colour.
    const BOOL darkMode = TRUE;
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkMode, sizeof(darkMode));

    // Windows 11 rounded corners; harmlessly ignored on Windows 10.
    const DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));

    // A one-pixel extension is enough for DWM to keep drawing the shadow after
    // WM_NCCALCSIZE has removed the frame.
    const MARGINS margins{0, 0, 1, 0};
    DwmExtendFrameIntoClientArea(hwnd_, &margins);

    const COLORREF border = DWMWA_COLOR_NONE;
    DwmSetWindowAttribute(hwnd_, DWMWA_BORDER_COLOR, &border, sizeof(border));

    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
}

void Win32Window::RefreshAnimationPreference() {
    BOOL enabled = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0))
        animationsEnabled_ = enabled != FALSE;
}

void Win32Window::Destroy() {
    RemoveTrayIcon();
    if (hwnd_ != nullptr) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (!className_.empty()) {
        UnregisterClassW(className_.c_str(), GetModuleHandleW(nullptr));
        className_.clear();
    }
    if (customIconBig_ != nullptr) {
        DestroyIcon(customIconBig_);
        customIconBig_ = nullptr;
    }
    if (customIconSmall_ != nullptr) {
        DestroyIcon(customIconSmall_);
        customIconSmall_ = nullptr;
    }
}

void Win32Window::Show(int showCommand) {
    ShowWindow(hwnd_, showCommand);
    UpdateWindow(hwnd_);
}

ImVec2 Win32Window::clientSize() const {
    RECT rect{};
    if (hwnd_ == nullptr || GetClientRect(hwnd_, &rect) == 0) {
        return ImVec2(0.0f, 0.0f);
    }
    return ImVec2(static_cast<float>(rect.right - rect.left),
                  static_cast<float>(rect.bottom - rect.top));
}

bool Win32Window::maximized() const {
    return hwnd_ != nullptr && IsZoomedWindow(hwnd_);
}

bool Win32Window::minimized() const {
    return hwnd_ != nullptr && IsIconic(hwnd_) != 0;
}

void Win32Window::Minimize() {
    ShowWindow(hwnd_, SW_MINIMIZE);
}

void Win32Window::SetIconPath(const std::wstring& iconPath) {
    if (config_.iconPath == iconPath && hwnd_ != nullptr) return;
    config_.iconPath = iconPath;
    HICON newBig = nullptr;
    HICON newSmall = nullptr;
    if (!iconPath.empty()) {
        newBig = static_cast<HICON>(LoadImageW(
            nullptr, iconPath.c_str(), IMAGE_ICON,
            GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_LOADFROMFILE));
        newSmall = static_cast<HICON>(LoadImageW(
            nullptr, iconPath.c_str(), IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_LOADFROMFILE));
    }
    if (customIconBig_ != nullptr) DestroyIcon(customIconBig_);
    if (customIconSmall_ != nullptr) DestroyIcon(customIconSmall_);
    customIconBig_ = newBig;
    customIconSmall_ = newSmall;

    const HICON fallback = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
    const HICON bigIcon = customIconBig_ ? customIconBig_ : fallback;
    const HICON smallIcon = customIconSmall_ ? customIconSmall_ : bigIcon;
    if (hwnd_ != nullptr) {
        SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(bigIcon));
        SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(smallIcon));
    }
    if (trayIcon_ && hwnd_ != nullptr) {
        NOTIFYICONDATAW data{};
        data.cbSize = sizeof(data);
        data.hWnd = hwnd_;
        data.uID = 1;
        data.uFlags = NIF_ICON;
        data.hIcon = smallIcon ? smallIcon : LoadIconW(nullptr, IDI_APPLICATION);
        Shell_NotifyIconW(NIM_MODIFY, &data);
    }
}

bool Win32Window::AddTrayIcon() {
    if (trayIcon_) return true;
    NOTIFYICONDATAW data{}; data.cbSize = sizeof(data); data.hWnd = hwnd_; data.uID = 1;
    data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    data.uCallbackMessage = kTrayMessage;
    data.hIcon = customIconSmall_ ? customIconSmall_
                                  : (customIconBig_ ? customIconBig_
                                                    : LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)));
    if (!data.hIcon) data.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(data.szTip, L"RocketSwap — click to open");
    if (!Shell_NotifyIconW(NIM_ADD, &data)) return false;
    trayIcon_ = true;
    data.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &data);
    return true;
}

void Win32Window::RemoveTrayIcon() {
    if (!trayIcon_) return;
    NOTIFYICONDATAW data{}; data.cbSize = sizeof(data); data.hWnd = hwnd_; data.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &data); trayIcon_ = false;
}

void Win32Window::RestoreFromTray() {
    ShowWindow(hwnd_, SW_RESTORE);
    SetForegroundWindow(hwnd_);
}

void Win32Window::ToggleMaximize() {
    ShowWindow(hwnd_, maximized() ? SW_RESTORE : SW_MAXIMIZE);
}

void Win32Window::Close() {
    PostMessageW(hwnd_, WM_CLOSE, 0, 0);
}

bool Win32Window::PumpMessages() {
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
        if (msg.message == WM_QUIT) {
            running_ = false;
        }
    }
    return running_;
}

int Win32Window::FrameThickness() const {
    return static_cast<int>(kResizeBorder * dpiScale_ + 0.5f);
}

LRESULT Win32Window::HitTest(POINT screenPoint) const {
    RECT window{};
    GetWindowRect(hwnd_, &window);

    // Edges take priority over everything else so resizing never gets stolen
    // by a control that happens to sit near the border.
    if (!IsZoomedWindow(hwnd_)) {
        const int border = FrameThickness();
        const bool left = screenPoint.x < window.left + border;
        const bool right = screenPoint.x >= window.right - border;
        const bool top = screenPoint.y < window.top + border;
        const bool bottom = screenPoint.y >= window.bottom - border;

        if (top && left) return HTTOPLEFT;
        if (top && right) return HTTOPRIGHT;
        if (bottom && left) return HTBOTTOMLEFT;
        if (bottom && right) return HTBOTTOMRIGHT;
        if (left) return HTLEFT;
        if (right) return HTRIGHT;
        if (top) return HTTOP;
        if (bottom) return HTBOTTOM;
    }

    POINT client = screenPoint;
    ScreenToClient(hwnd_, &client);

    // Reporting HTMAXBUTTON is what makes Windows 11 offer Snap Layouts.
    if (maximizeButton_.right > maximizeButton_.left && PointInRect(maximizeButton_, client)) {
        return HTMAXBUTTON;
    }
    if (captionHit_) {
        return HTCAPTION;
    }
    return HTCLIENT;
}

LRESULT CALLBACK Win32Window::WndProcThunk(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    Win32Window* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<Win32Window*>(create->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<Win32Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self != nullptr) {
        return self->WndProc(hwnd, msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT Win32Window::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == kTaskbarCreated && trayIcon_) {
        trayIcon_ = false;
        if (!AddTrayIcon()) RestoreFromTray();
        return 0;
    }
    if (msg == kTrayMessage) {
        const UINT event = LOWORD(lParam);
        if (event == NIN_SELECT || event == NIN_KEYSELECT || event == WM_LBUTTONUP)
            RestoreFromTray();
        else if (event == WM_CONTEXTMENU || event == WM_RBUTTONUP) {
            HMENU menu = CreatePopupMenu();
            if (!menu) return 0;
            AppendMenuW(menu, MF_STRING, 1, L"Open RocketSwap");
            AppendMenuW(menu, MF_STRING, 3, L"Minimize to tray");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING, 2, L"Close RocketSwap");
            SetMenuDefaultItem(menu, 1, FALSE);
            POINT point{}; GetCursorPos(&point);
            SetForegroundWindow(hwnd);
            UINT selected = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                          point.x, point.y, 0, hwnd, nullptr);
            DestroyMenu(menu); PostMessageW(hwnd, WM_NULL, 0, 0);
            if (selected == 1 || selected == 2) RestoreFromTray();
            if (selected == 2) Close(); // Preserve existing safe game-file cleanup checks.
            if (selected == 3) { Minimize(); if (AddTrayIcon()) ShowWindow(hwnd, SW_HIDE); }
        }
        return 0;
    }
    // ImGui gets first refusal on input, except for the messages below that
    // implement the custom frame.
    switch (msg) {
        case WM_NCCALCSIZE:
        case WM_NCHITTEST:
        case WM_NCMOUSEMOVE:
        case WM_NCMOUSELEAVE:
        case WM_NCLBUTTONDOWN:
        case WM_NCLBUTTONUP:
            break;
        default:
            if (ImGui::GetCurrentContext() != nullptr &&
                ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam)) {
                return 0;
            }
            break;
    }

    switch (msg) {
        case WM_NCCALCSIZE: {
            if (wParam == FALSE) {
                return DefWindowProcW(hwnd, msg, wParam, lParam);
            }
            auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
            RECT& rect = params->rgrc[0];
            if (IsZoomedWindow(hwnd)) {
                // A maximised window is positioned to include its invisible
                // resize frame; without this inset the content would spill
                // past the monitor's work area on every edge.
                const UINT dpi = GetDpiForWindow(hwnd);
                const int frameX = GetSystemMetricsForDpi(SM_CXFRAME, dpi);
                const int frameY = GetSystemMetricsForDpi(SM_CYFRAME, dpi);
                const int padding = GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                rect.left += frameX + padding;
                rect.right -= frameX + padding;
                rect.top += frameY + padding;
                rect.bottom -= frameY + padding;
            }
            // Otherwise leave the proposed rect untouched: the client area
            // takes over the whole window and we draw the chrome ourselves.
            return 0;
        }

        case WM_NCHITTEST: {
            const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            return HitTest(point);
        }

        case WM_NCMOUSEMOVE: {
            const bool overMaximize = wParam == HTMAXBUTTON;
            if (overMaximize != maximizeHovered_) {
                maximizeHovered_ = overMaximize;
                if (onPaint) {
                    onPaint();
                }
            }
            if (overMaximize) {
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE | TME_NONCLIENT, hwnd, 0};
                TrackMouseEvent(&track);
                return 0;
            }
            break;
        }

        case WM_NCMOUSELEAVE: {
            if (maximizeHovered_) {
                maximizeHovered_ = false;
                maximizePressed_ = false;
                if (onPaint) {
                    onPaint();
                }
            }
            break;
        }

        case WM_NCLBUTTONDOWN: {
            if (wParam == HTMAXBUTTON) {
                maximizePressed_ = true;
                return 0;
            }
            break;
        }

        case WM_NCLBUTTONUP: {
            if (wParam == HTMAXBUTTON) {
                if (maximizePressed_) {
                    maximizePressed_ = false;
                    ToggleMaximize();
                }
                return 0;
            }
            break;
        }

        case WM_SETTINGCHANGE:
            RefreshAnimationPreference();
            break;

        case WM_GETMINMAXINFO: {
            auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
            info->ptMinTrackSize.x = static_cast<LONG>(config_.minWidth * dpiScale_);
            info->ptMinTrackSize.y = static_cast<LONG>(config_.minHeight * dpiScale_);
            return 0;
        }

        case WM_SIZE: {
            if (wParam != SIZE_MINIMIZED && onResize) {
                onResize(LOWORD(lParam), HIWORD(lParam));
            }
            return 0;
        }

        // Painting during the modal resize loop keeps the surface live instead
        // of showing a stretched or blank frame while dragging an edge.
        case WM_ENTERSIZEMOVE:
            SetTimer(hwnd, 1, USER_TIMER_MINIMUM, nullptr);
            return 0;

        case WM_EXITSIZEMOVE:
            KillTimer(hwnd, 1);
            return 0;

        case WM_TIMER:
            if (wParam == 1 && onPaint) {
                onPaint();
            }
            return 0;

        case WM_PAINT: {
            if (onPaint) {
                onPaint();
            }
            ValidateRect(hwnd, nullptr);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;  // D3D clears every frame; skipping this avoids flicker

        case WM_DPICHANGED: {
            dpiScale_ = static_cast<float>(HIWORD(wParam)) / 96.0f;
            const RECT* suggested = reinterpret_cast<RECT*>(lParam);
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left, suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            if (onDpiChanged) {
                onDpiChanged(dpiScale_);
            }
            return 0;
        }

        case WM_SYSCOMMAND:
            if ((wParam & 0xFFF0) == kMinimizeToTray) {
                Minimize();
                if (AddTrayIcon()) ShowWindow(hwnd, SW_HIDE);
                return 0;
            }
            // Alt on its own opens the system menu, which steals focus from a
            // shell that has no menu bar.
            if ((wParam & 0xFFF0) == SC_KEYMENU) {
                return 0;
            }
            break;

        case WM_CLOSE:
            if (onCloseRequested && !onCloseRequested()) return 0;
            running_ = false;
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            RemoveTrayIcon();
            hwnd_ = nullptr;
            running_ = false;
            PostQuitMessage(0);
            return 0;

        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

}  // namespace rs::platform
