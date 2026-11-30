#include "app/platform/Win32Window.h"
#include <stdexcept>
#include <iostream>
#include <shellapi.h>

ImGuiContext* ImGui::GetCurrentContext() { return nullptr; }
LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM) { return 0; }
void Check(bool value) { if (!value) throw std::runtime_error("Tray check failed"); }
int main() {
    rs::platform::Win32Window window;
    rs::platform::WindowConfig config;
    config.className = L"RocketSwapTrayFixture";
    config.title = L"RocketSwap tray test";
    Check(window.Create(config));
    NOTIFYICONIDENTIFIER icon{sizeof(icon)}; icon.hWnd=window.handle(); icon.uID=1;
    RECT iconRect{};
    Check(SUCCEEDED(Shell_NotifyIconGetRect(&icon, &iconRect)));
    window.Minimize(); window.PumpMessages();
    Check(window.minimized());
    Check(IsWindowVisible(window.handle()));
    SendMessageW(window.handle(), WM_SYSCOMMAND, 0x1F10, 0);
    Check(!IsWindowVisible(window.handle()));
    SendMessageW(window.handle(), WM_APP + 71, 0, MAKELPARAM(NIN_SELECT, 1));
    Check(!window.minimized());
    Check(IsWindowVisible(window.handle()));
    window.onCloseRequested = [] { return false; };
    Check(SUCCEEDED(Shell_NotifyIconGetRect(&icon, &iconRect)));
    window.Close(); Check(window.PumpMessages());
    Check(IsWindow(window.handle()));
    window.onCloseRequested = [] { return true; };
    window.Close(); Check(!window.PumpMessages());
    std::cout << "PASS: minimize hides, tray select restores, safe-close veto retained, quit closes.\n";
}
