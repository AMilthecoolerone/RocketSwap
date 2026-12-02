#include "app/WorkshopOverlay.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <xinput.h>

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cwchar>

#include "backend/ControllerInput.h"
#include "backend/WorkshopNative.h"
#include "backend/WorkshopSlots.h"
#include "ui/ConsoleLog.h"
#include "ui/theme/Theme.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam,
                                                             LPARAM lParam);

namespace rs::app {
namespace {

constexpr wchar_t kOverlayClassName[] = L"RocketSwapWorkshopMenuOverlay";

std::int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::string LowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool ContainsAsciiInsensitive(const std::string& haystack, const std::string& needleLower) {
    if (needleLower.empty()) return true;
    return LowerAscii(haystack).find(needleLower) != std::string::npos;
}

void PopLastUtf8Codepoint(std::string& s) {
    while (!s.empty()) {
        const unsigned char b = static_cast<unsigned char>(s.back());
        s.pop_back();
        if ((b & 0xC0u) != 0x80u) break;
    }
}

struct WorkshopSearchHookState {
    WorkshopOverlay* owner = nullptr;
    int toggleVk = VK_F9;
    std::mutex* mutex = nullptr;
    std::string* pendingOps = nullptr;
    std::atomic<bool>* active = nullptr;
};
WorkshopSearchHookState gSearchHookState{};

LRESULT CALLBACK WorkshopSearchKeyProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION && gSearchHookState.active && gSearchHookState.active->load() &&
        (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN)) {
        const auto* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
        if (kb && !(kb->flags & LLKHF_INJECTED)) {
            const DWORD vk = kb->vkCode;
            if (vk == static_cast<DWORD>(gSearchHookState.toggleVk)) {
                return CallNextHookEx(nullptr, code, wParam, lParam);
            }
            if (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT ||
                vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
                vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU ||
                vk == VK_LWIN || vk == VK_RWIN || vk == VK_CAPITAL) {
                return CallNextHookEx(nullptr, code, wParam, lParam);
            }
            const bool ctrlDown = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
            const bool altGrDown = (GetAsyncKeyState(VK_RMENU) & 0x8000) != 0;
            if (vk == VK_ESCAPE) {
                if (gSearchHookState.mutex && gSearchHookState.pendingOps) {
                    std::scoped_lock lock(*gSearchHookState.mutex);
                    gSearchHookState.pendingOps->push_back('\x1B');
                }
                return 1;
            }
            if (vk == VK_RETURN) {
                if (gSearchHookState.mutex && gSearchHookState.pendingOps) {
                    std::scoped_lock lock(*gSearchHookState.mutex);
                    gSearchHookState.pendingOps->push_back('\n');
                }
                return 1;
            }
            if (vk == VK_BACK) {
                if (gSearchHookState.mutex && gSearchHookState.pendingOps) {
                    std::scoped_lock lock(*gSearchHookState.mutex);
                    gSearchHookState.pendingOps->push_back(ctrlDown ? '\x7F' : '\b');
                }
                return 1;
            }
            if (vk == VK_DELETE) {
                if (gSearchHookState.mutex && gSearchHookState.pendingOps) {
                    std::scoped_lock lock(*gSearchHookState.mutex);
                    gSearchHookState.pendingOps->push_back('\x7F');
                }
                return 1;
            }
            if (ctrlDown && !altGrDown) {
                return CallNextHookEx(nullptr, code, wParam, lParam);
            }
            BYTE keyState[256]{};
            if (GetAsyncKeyState(VK_SHIFT) & 0x8000) keyState[VK_SHIFT] = 0x80;
            if (GetKeyState(VK_CAPITAL) & 1) keyState[VK_CAPITAL] = 0x01;
            if (altGrDown) {
                keyState[VK_CONTROL] = 0x80;
                keyState[VK_MENU] = 0x80;
            }
            wchar_t wbuf[8]{};
            const HKL layout = GetKeyboardLayout(0);
            const int written = ToUnicodeEx(vk, kb->scanCode, keyState, wbuf, 8, 0, layout);
            if (written > 0) {
                char utf8[32]{};
                const int utf8Len =
                    WideCharToMultiByte(CP_UTF8, 0, wbuf, written, utf8, sizeof(utf8), nullptr, nullptr);
                if (utf8Len > 0 && gSearchHookState.mutex && gSearchHookState.pendingOps) {
                    std::scoped_lock lock(*gSearchHookState.mutex);
                    for (int i = 0; i < utf8Len; ++i) {
                        if (static_cast<unsigned char>(utf8[i]) >= 0x20u) {
                            gSearchHookState.pendingOps->push_back(utf8[i]);
                        }
                    }
                }
            }
            return 1;
        }
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}

class OverlayContextGuard {
public:
    explicit OverlayContextGuard(ImGuiContext* target)
        : previous_(ImGui::GetCurrentContext()), active_(target != nullptr) {
        if (active_) ImGui::SetCurrentContext(target);
    }
    ~OverlayContextGuard() {
        if (active_) ImGui::SetCurrentContext(previous_);
    }
    OverlayContextGuard(const OverlayContextGuard&) = delete;
    OverlayContextGuard& operator=(const OverlayContextGuard&) = delete;

private:
    ImGuiContext* previous_ = nullptr;
    bool active_ = false;
};

struct WindowSearchState {
    DWORD pid = 0;
    HWND hwnd = nullptr;
};

BOOL CALLBACK FindGameWindowProc(HWND hwnd, LPARAM lParam) {
    auto* state = reinterpret_cast<WindowSearchState*>(lParam);
    DWORD windowPid = 0;
    GetWindowThreadProcessId(hwnd, &windowPid);
    if (windowPid != state->pid) return TRUE;
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd) || GetWindow(hwnd, GW_OWNER) != nullptr) {
        return TRUE;
    }
    RECT rect{};
    if (!GetClientRect(hwnd, &rect) || rect.right <= 200 || rect.bottom <= 200) {
        return TRUE;
    }
    state->hwnd = hwnd;
    return FALSE;
}

bool FindRocketLeagueWindow(DWORD& pidOut, HWND& hwndOut) {
    pidOut = 0;
    hwndOut = nullptr;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W entry{sizeof(entry)};
    for (BOOL ok = Process32FirstW(snapshot, &entry); ok; ok = Process32NextW(snapshot, &entry)) {
        if (_wcsicmp(entry.szExeFile, L"RocketLeague.exe") == 0) {
            pidOut = entry.th32ProcessID;
            break;
        }
    }
    CloseHandle(snapshot);
    if (pidOut == 0) return false;
    WindowSearchState state{pidOut, nullptr};
    EnumWindows(FindGameWindowProc, reinterpret_cast<LPARAM>(&state));
    hwndOut = state.hwnd;
    return hwndOut != nullptr;
}

bool HasControllerButton(const std::vector<int>& buttons, int code) {
    return std::find(buttons.begin(), buttons.end(), code) != buttons.end();
}

}  // namespace

WorkshopOverlay& WorkshopOverlay::Instance() {
    static WorkshopOverlay instance;
    return instance;
}

void WorkshopOverlay::Initialize(const std::filesystem::path& assetsDir) {
    assetsDir_ = assetsDir;
    settings_ = backend::workshop::LoadWorkshopOverlaySettings();
    initialized_ = true;
}

void WorkshopOverlay::Shutdown() {
    SetOpen(false);
    SetSearchActive(false);
    JoinDownloadThread();
    DestroySurface();
    DestroyOverlayWindow();
    initialized_ = false;
}

void WorkshopOverlay::ReloadSettings() {
    settings_ = backend::workshop::LoadWorkshopOverlaySettings();
    if (!settings_.enabled && open_) {
        SetOpen(false);
    }
}

void WorkshopOverlay::SetCatalog(backend::IWorkshopCatalog* catalog) {
    if (catalog == nullptr) {
        JoinDownloadThread();
    }
    catalog_ = catalog;
}

void WorkshopOverlay::JoinDownloadThread() {
    if (downloadThread_.joinable()) {
        downloadThread_.join();
    }
}

void WorkshopOverlay::RefreshSlotsAndPending() {
    slots_ = backend::workshop::LoadInstalledSlots(cookedDir_);
    pendingInstalls_ = backend::workshop::LoadPendingInstalls(cookedDir_);
    if (catalog_ && !cookedDir_.empty()) {
        catalog_->SyncInstalled(backend::workshop::PathToUtf8(cookedDir_));
    }
}

void WorkshopOverlay::SetSearchActive(bool active) {
    if (active) {
        gSearchHookState.owner = this;
        gSearchHookState.toggleVk = settings_.toggleVk > 0 ? settings_.toggleVk : VK_F9;
        gSearchHookState.mutex = &searchMutex_;
        gSearchHookState.pendingOps = &searchPendingOps_;
        gSearchHookState.active = &searchActive_;
        if (!searchHook_) {
            searchHook_ = SetWindowsHookExW(WH_KEYBOARD_LL, WorkshopSearchKeyProc,
                                            GetModuleHandleW(nullptr), 0);
        }
        searchActive_.store(true);
    } else {
        searchActive_.store(false);
        if (searchHook_) {
            UnhookWindowsHookEx(searchHook_);
            searchHook_ = nullptr;
        }
        if (gSearchHookState.owner == this) {
            gSearchHookState.owner = nullptr;
        }
        std::scoped_lock lock(searchMutex_);
        searchPendingOps_.clear();
    }
}

void WorkshopOverlay::ProcessSearchInputs() {
    std::string ops;
    {
        std::scoped_lock lock(searchMutex_);
        ops.swap(searchPendingOps_);
    }
    if (ops.empty()) return;

    bool queryChanged = false;
    for (char ch : ops) {
        if (ch == '\x1B') {
            if (!searchQuery_.empty()) {
                searchQuery_.clear();
                queryChanged = true;
            }
            SetSearchActive(false);
            escWasDown_ = true;
            break;
        }
        if (ch == '\n') {
            SetSearchActive(false);
            enterWasDown_ = true;
            break;
        }
        if (ch == '\b') {
            if (!searchQuery_.empty()) {
                PopLastUtf8Codepoint(searchQuery_);
                queryChanged = true;
            }
            continue;
        }
        if (ch == '\x7F') {
            if (!searchQuery_.empty()) {
                searchQuery_.clear();
                queryChanged = true;
            }
            continue;
        }
        searchQuery_.push_back(ch);
        queryChanged = true;
    }
    if (queryChanged) {
        catalogPage_ = 0;
        scrollToSelected_ = true;
    }
}

void WorkshopOverlay::SetOpen(bool open) {
    if (open == open_) return;
    if (!open) {
        open_ = false;
        SetSearchActive(false);
        nonForegroundSinceMs_ = 0;
        if (hwnd_) ShowWindow(hwnd_, SW_HIDE);
        return;
    }
    if (!initialized_ || !settings_.enabled) return;

    QUERY_USER_NOTIFICATION_STATE qns = QUNS_ACCEPTS_NOTIFICATIONS;
    if (!warnedFullscreen_ && SUCCEEDED(SHQueryUserNotificationState(&qns)) &&
        qns == QUNS_RUNNING_D3D_FULL_SCREEN) {
        warnedFullscreen_ = true;
        ui::LogWarning(
            "Workshop menu",
            "Rocket League appears to be in Exclusive Fullscreen. Switch Video > Display Mode to "
            "Borderless in Rocket League so the in-game overlay appears on top.");
    }

    if (!EnsureWindow() || !EnsureSurface()) return;

    RefreshSlotsAndPending();
    selectedCategory_.clear();
    if (selectedIndex_ >= static_cast<int>(slots_.size())) selectedIndex_ = 0;
    if (selectedIndex_ < 0) selectedIndex_ = 0;
    activeTicket_ = backend::WorkshopLaunchTicket{};
    pollState_ = backend::WorkshopLaunchPollState::Idle;
    statusBanner_.clear();
    launchedAutoCloseAtMs_ = 0;
    nonForegroundSinceMs_ = 0;
    lastGameRect_ = RECT{};
    scrollToSelected_ = true;
    open_ = true;

    if (lastGameHwnd_ && IsWindow(lastGameHwnd_)) {
        UpdateBoundsOverGame(lastGameHwnd_);
    }
    Render();
    // Never activate or call SetForegroundWindow: activating a popup over
    // Rocket League causes Windows/UE3 to minimize Rocket League.
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void WorkshopOverlay::Toggle() {
    SetOpen(!open_);
}

void WorkshopOverlay::Tick(const std::filesystem::path& cookedDir, bool gameRunning) {
    if (!initialized_) return;
    cookedDir_ = cookedDir;

    const std::int64_t now = NowMs();
    if (now - lastSettingsPollMs_ >= 600) {
        lastSettingsPollMs_ = now;
        settings_ = backend::workshop::LoadWorkshopOverlaySettings();
    }
    if (!settings_.enabled || !gameRunning) {
        if (open_) SetOpen(false);
        return;
    }

    DWORD gamePid = 0;
    HWND gameHwnd = nullptr;
    if (!FindRocketLeagueWindow(gamePid, gameHwnd)) {
        if (open_) SetOpen(false);
        return;
    }
    lastGamePid_ = gamePid;
    lastGameHwnd_ = gameHwnd;

    const HWND fg = GetForegroundWindow();
    DWORD fgPid = 0;
    if (fg != nullptr) GetWindowThreadProcessId(fg, &fgPid);
    const bool gameForeground = (fgPid == gamePid);

    HandleTriggers(gameForeground, gameHwnd);

    if (!open_) return;

    ProcessSearchInputs();

    if (pendingRefreshAfterDownload_.exchange(false)) {
        RefreshSlotsAndPending();
    }

    // Auto-close cleanly only after Rocket League stays out of foreground for >250ms,
    // avoiding transient focus flickers while user clicks the non-activating overlay.
    if (!gameForeground) {
        if (nonForegroundSinceMs_ == 0) nonForegroundSinceMs_ = now;
        if (now - nonForegroundSinceMs_ > 250) {
            SetOpen(false);
            return;
        }
    } else {
        nonForegroundSinceMs_ = 0;
    }

    if (pollState_ == backend::WorkshopLaunchPollState::Pending) {
        std::string msg;
        const auto next = backend::workshop::PollInGameWorkshopLaunch(activeTicket_, msg);
        pollState_ = next;
        statusBanner_ = msg;
        if (next == backend::WorkshopLaunchPollState::Launched) {
            launchedAutoCloseAtMs_ = now + 1500;
        }
    } else if (launchedAutoCloseAtMs_ > 0 && now >= launchedAutoCloseAtMs_) {
        launchedAutoCloseAtMs_ = 0;
        SetOpen(false);
        return;
    }

    UpdateBoundsOverGame(gameHwnd);
    HandleNavigation();
    Render();
}

void WorkshopOverlay::HandleTriggers(bool gameForeground, HWND gameWindow) {
    const int vk = settings_.toggleVk > 0 ? settings_.toggleVk : VK_F9;
    const bool hotkeyDown = (GetAsyncKeyState(vk) & 0x8000) != 0;
    const bool hotkeyPressed = hotkeyDown && !hotkeyWasDown_;
    hotkeyWasDown_ = hotkeyDown;

    bool chordDown = false;
    if (settings_.controllerChordEnabled) {
        bool connected = false;
        const auto buttons = backend::ControllerButtons(&connected);
        if (connected) {
            chordDown = HasControllerButton(buttons, XINPUT_GAMEPAD_LEFT_SHOULDER) &&
                        HasControllerButton(buttons, XINPUT_GAMEPAD_RIGHT_SHOULDER) &&
                        HasControllerButton(buttons, XINPUT_GAMEPAD_BACK);
        }
    }
    const bool chordPressed = chordDown && !chordWasDown_;
    chordWasDown_ = chordDown;

    if ((gameForeground || open_) && (hotkeyPressed || chordPressed)) {
        lastGameHwnd_ = gameWindow;
        Toggle();
    }

    const bool escDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
    const bool escPressed = escDown && !escWasDown_;
    escWasDown_ = escDown;
    if (open_ && gameForeground && escPressed && !searchActive_.load()) {
        SetOpen(false);
    }
}

std::vector<int> WorkshopOverlay::FilteredSlotIndices() const {
    const std::string wanted = LowerAscii(selectedCategory_);
    const std::string search = LowerAscii(searchQuery_);
    std::vector<int> visible;
    visible.reserve(slots_.size());
    for (int i = 0; i < static_cast<int>(slots_.size()); ++i) {
        const auto& s = slots_[static_cast<std::size_t>(i)];
        if (!wanted.empty() && LowerAscii(s.category) != wanted) continue;
        if (!search.empty() &&
            !ContainsAsciiInsensitive(s.mapName, search) &&
            !ContainsAsciiInsensitive(s.author, search) &&
            !ContainsAsciiInsensitive(s.arenaLabel, search) &&
            !ContainsAsciiInsensitive(s.mapId, search)) {
            continue;
        }
        visible.push_back(i);
    }
    return visible;
}

std::vector<int> WorkshopOverlay::FilteredCatalogIndices() const {
    if (!catalog_) return {};
    const auto& allMaps = catalog_->All();
    const std::string needle = LowerAscii(downloadFilter_);
    const std::string search = LowerAscii(searchQuery_);
    std::vector<int> visible;
    visible.reserve(allMaps.size());
    for (int i = 0; i < static_cast<int>(allMaps.size()); ++i) {
        const auto& m = allMaps[static_cast<std::size_t>(i)];
        if (!needle.empty() && needle != "all") {
            if (!ContainsAsciiInsensitive(m.name, needle) &&
                !ContainsAsciiInsensitive(m.category, needle) &&
                !ContainsAsciiInsensitive(m.description, needle)) {
                continue;
            }
        }
        if (!search.empty() &&
            !ContainsAsciiInsensitive(m.name, search) &&
            !ContainsAsciiInsensitive(m.author, search) &&
            !ContainsAsciiInsensitive(m.category, search) &&
            !ContainsAsciiInsensitive(m.id, search)) {
            continue;
        }
        visible.push_back(i);
    }
    return visible;
}

void WorkshopOverlay::StartDownload(const backend::WorkshopMap& map) {
    if (!catalog_ || downloadBusy_.load()) return;
    JoinDownloadThread();
    {
        std::scoped_lock lock(downloadMutex_);
        downloadingMapId_ = map.id;
        downloadingMapName_ = map.name;
        lastInstalledLiveMapId_.clear();
        downloadResultMessage_.clear();
        downloadResultOk_ = true;
    }
    downloadBusy_.store(true);

    auto* catalog = catalog_;
    const std::string mapId = map.id;
    const std::string mapName = map.name;
    const std::string cookedUtf8 = backend::workshop::PathToUtf8(cookedDir_);
    ui::LogInfo("Workshop", "Downloading " + mapName + " (#" + mapId + ") in-game.");

    downloadThread_ = std::thread([this, catalog, mapId, mapName, cookedUtf8]() {
        const backend::WorkshopInstallOutcome out = catalog->DownloadAndInstall(mapId, cookedUtf8);
        {
            std::scoped_lock lock(downloadMutex_);
            downloadingMapId_.clear();
            downloadingMapName_.clear();
            downloadResultOk_ = out.ok;
            if (out.ok && out.installedLive) {
                lastInstalledLiveMapId_ = mapId;
                downloadResultMessage_ =
                    "Installed " + out.mapName + " into " + out.arenaLabel +
                    " — click Play to start immediately!";
            } else if (out.ok && out.queuedForExit) {
                downloadResultMessage_ =
                    "Queued " + out.mapName + " for " + out.arenaLabel +
                    " — exit the active match or close RL to finish installing.";
            } else {
                downloadResultMessage_ =
                    out.error.empty() ? ("Could not download " + mapName + ".") : out.error;
            }
        }
        if (out.ok && out.installedLive) {
            ui::LogInfo("Workshop", "Live-installed " + out.mapName + " into " + out.arenaLabel + ".");
        } else if (out.ok && out.queuedForExit) {
            ui::LogInfo("Workshop", "Queued " + out.mapName + " for " + out.arenaLabel + " (arena locked while open).");
        } else {
            ui::LogWarning("Workshop", "In-game download failed for " + mapName + ": " + out.error);
        }
        pendingRefreshAfterDownload_.store(true);
        downloadBusy_.store(false);
    });
}

void WorkshopOverlay::HandleNavigation() {
    if (!open_) return;

    const bool upDown = (GetAsyncKeyState(VK_UP) & 0x8000) != 0;
    const bool downDown = (GetAsyncKeyState(VK_DOWN) & 0x8000) != 0;
    const bool enterDown = (GetAsyncKeyState(VK_RETURN) & 0x8000) != 0;
    const bool upPressed = upDown && !upWasDown_;
    const bool downPressed = downDown && !downWasDown_;
    const bool enterPressed = enterDown && !enterWasDown_;
    upWasDown_ = upDown;
    downWasDown_ = downDown;
    enterWasDown_ = enterDown;

    bool padUpPressed = false;
    bool padDownPressed = false;
    bool padAPressed = false;
    bool padBPressed = false;
    {
        bool connected = false;
        const auto buttons = backend::ControllerButtons(&connected);
        if (connected) {
            const bool pu = HasControllerButton(buttons, XINPUT_GAMEPAD_DPAD_UP);
            const bool pd = HasControllerButton(buttons, XINPUT_GAMEPAD_DPAD_DOWN);
            const bool pa = HasControllerButton(buttons, XINPUT_GAMEPAD_A);
            const bool pb = HasControllerButton(buttons, XINPUT_GAMEPAD_B);
            padUpPressed = pu && !padUpWasDown_;
            padDownPressed = pd && !padDownWasDown_;
            padAPressed = pa && !padAWasDown_;
            padBPressed = pb && !padBWasDown_;
            padUpWasDown_ = pu;
            padDownWasDown_ = pd;
            padAWasDown_ = pa;
            padBWasDown_ = pb;
        } else {
            padUpWasDown_ = padDownWasDown_ = padAWasDown_ = padBWasDown_ = false;
        }
    }

    if (padBPressed) {
        SetOpen(false);
        return;
    }

    if (activeTab_ != Tab::Play || searchActive_.load()) return;

    const std::vector<int> visible = FilteredSlotIndices();
    if (visible.empty()) return;

    auto posIt = std::find(visible.begin(), visible.end(), selectedIndex_);
    int visPos = (posIt == visible.end()) ? 0 : static_cast<int>(std::distance(visible.begin(), posIt));
    selectedIndex_ = visible[static_cast<std::size_t>(visPos)];

    if (upPressed || padUpPressed) {
        visPos = (visPos - 1 + static_cast<int>(visible.size())) % static_cast<int>(visible.size());
        selectedIndex_ = visible[static_cast<std::size_t>(visPos)];
        scrollToSelected_ = true;
    } else if (downPressed || padDownPressed) {
        visPos = (visPos + 1) % static_cast<int>(visible.size());
        selectedIndex_ = visible[static_cast<std::size_t>(visPos)];
        scrollToSelected_ = true;
    }

    if (enterPressed || padAPressed) {
        LaunchSelected();
    }
}

void WorkshopOverlay::LaunchSlot(const backend::InstalledWorkshopSlot& slot) {
    if (!backend::workshop::FreeplaySupportedArena(slot.arenaFile)) {
        pollState_ = backend::WorkshopLaunchPollState::BridgeUnavailable;
        statusBanner_ = "This slot (" + slot.arenaLabel +
                        ") is not in Freeplay's Exhibition list. Re-install into a Freeplay slot.";
        return;
    }
    std::string error;
    backend::WorkshopLaunchTicket ticket;
    if (!backend::workshop::RequestInGameWorkshopLaunch(slot.arenaFile, slot.mapName, ticket, error)) {
        pollState_ = backend::WorkshopLaunchPollState::BridgeUnavailable;
        statusBanner_ = error.empty() ? "Could not queue Freeplay launch." : error;
        return;
    }
    activeTicket_ = std::move(ticket);
    pollState_ = backend::WorkshopLaunchPollState::Pending;
    statusBanner_ = "Sending Freeplay launch for " + slot.mapName + "...";
    launchedAutoCloseAtMs_ = 0;
}

void WorkshopOverlay::LaunchSelected() {
    if (selectedIndex_ < 0 || selectedIndex_ >= static_cast<int>(slots_.size())) return;
    LaunchSlot(slots_[static_cast<std::size_t>(selectedIndex_)]);
}

platform::Texture WorkshopOverlay::ResolveThumbnail(const std::string& path) {
    if (path.empty()) return {};
    const std::filesystem::path raw = backend::workshop::PathFromUtf8(path);
    const std::filesystem::path resolved = raw.is_absolute() ? raw : (assetsDir_ / raw);
    if (!std::filesystem::is_regular_file(resolved)) return {};
    return textures_.Get(backend::workshop::PathToUtf8(resolved));
}

bool WorkshopOverlay::EnsureWindow() {
    if (hwnd_ != nullptr && IsWindow(hwnd_)) return true;
    HINSTANCE hInstance = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = &WorkshopOverlay::WndProcThunk;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kOverlayClassName;
    if (RegisterClassExW(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    hwnd_ = CreateWindowExW(
        WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kOverlayClassName,
        L"RocketSwap Workshop Menu",
        WS_POPUP | WS_CLIPCHILDREN,
        100, 100, width_, height_,
        nullptr, nullptr, hInstance, this);
    if (hwnd_ == nullptr) return false;

    const BOOL darkMode = TRUE;
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkMode, sizeof(darkMode));
    const DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    dpiScale_ = std::clamp(static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f, 1.0f, 2.5f);
    return true;
}

bool WorkshopOverlay::EnsureSurface() {
    if (imguiCtx_ != nullptr && renderer_.valid()) return true;
    if (hwnd_ == nullptr) return false;
    if (!renderer_.Create(hwnd_)) return false;
    textures_.Initialize(renderer_.device());

    imguiCtx_ = ImGui::CreateContext();
    if (imguiCtx_ == nullptr) {
        textures_.Shutdown();
        renderer_.Destroy();
        return false;
    }
    OverlayContextGuard guard(imguiCtx_);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();

    const std::filesystem::path regularPath = assetsDir_ / L"fonts" / L"Inter-Regular.ttf";
    const std::filesystem::path semiboldPath = assetsDir_ / L"fonts" / L"Inter-SemiBold.ttf";
    ImFontConfig cfg;
    cfg.OversampleH = 2;
    cfg.OversampleV = 1;
    if (std::filesystem::is_regular_file(regularPath)) {
        const std::string regular = backend::workshop::PathToUtf8(regularPath);
        fontRegular_ = io.Fonts->AddFontFromFileTTF(regular.c_str(), 0.0f, &cfg);
    }
    if (std::filesystem::is_regular_file(semiboldPath)) {
        const std::string semibold = backend::workshop::PathToUtf8(semiboldPath);
        fontSemiBold_ = io.Fonts->AddFontFromFileTTF(semibold.c_str(), 0.0f, &cfg);
    }
    if (fontRegular_ == nullptr) fontRegular_ = io.Fonts->AddFontDefault();
    if (fontSemiBold_ == nullptr) fontSemiBold_ = fontRegular_;

    if (!ImGui_ImplWin32_Init(hwnd_) ||
        !ImGui_ImplDX11_Init(renderer_.device(), renderer_.context())) {
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext(imguiCtx_);
        imguiCtx_ = nullptr;
        textures_.Shutdown();
        renderer_.Destroy();
        return false;
    }
    return true;
}

void WorkshopOverlay::DestroySurface() {
    if (imguiCtx_ != nullptr) {
        OverlayContextGuard guard(imguiCtx_);
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext(imguiCtx_);
        imguiCtx_ = nullptr;
    }
    fontRegular_ = nullptr;
    fontSemiBold_ = nullptr;
    textures_.Shutdown();
    renderer_.Destroy();
}

void WorkshopOverlay::DestroyOverlayWindow() {
    if (hwnd_ != nullptr) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    UnregisterClassW(kOverlayClassName, GetModuleHandleW(nullptr));
}

void WorkshopOverlay::UpdateBoundsOverGame(HWND gameWindow) {
    if (!hwnd_ || !gameWindow || !IsWindow(gameWindow)) return;
    RECT client{};
    POINT origin{};
    if (!GetClientRect(gameWindow, &client) || !ClientToScreen(gameWindow, &origin)) return;
    const RECT gameRect{origin.x, origin.y, origin.x + client.right, origin.y + client.bottom};
    if (gameRect.right <= gameRect.left || gameRect.bottom <= gameRect.top) return;
    if (gameRect.left == lastGameRect_.left && gameRect.top == lastGameRect_.top &&
        gameRect.right == lastGameRect_.right && gameRect.bottom == lastGameRect_.bottom) {
        return;
    }
    lastGameRect_ = gameRect;

    HMONITOR monitor = MonitorFromWindow(gameWindow, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    dpiScale_ = std::clamp(ImGui_ImplWin32_GetDpiScaleForMonitor(monitor), 1.0f, 2.5f);

    const int maxW = std::max(480, static_cast<int>((info.rcMonitor.right - info.rcMonitor.left) * 0.90f));
    const int maxH = std::max(360, static_cast<int>((info.rcMonitor.bottom - info.rcMonitor.top) * 0.88f));
    const int w = std::min(maxW, static_cast<int>(std::lround(760.0f * dpiScale_)));
    const int h = std::min(maxH, static_cast<int>(std::lround(540.0f * dpiScale_)));
    const int centerX = (gameRect.left + gameRect.right) / 2;
    const int centerY = (gameRect.top + gameRect.bottom) / 2;
    const int x = std::clamp(centerX - w / 2, static_cast<int>(info.rcMonitor.left),
                             static_cast<int>(info.rcMonitor.right) - w);
    const int y = std::clamp(centerY - h / 2, static_cast<int>(info.rcMonitor.top),
                             static_cast<int>(info.rcMonitor.bottom) - h);

    width_ = w;
    height_ = h;
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
    if (renderer_.valid()) renderer_.Resize(w, h);
}

void WorkshopOverlay::Render() {
    if (!open_ || imguiCtx_ == nullptr || !renderer_.valid()) return;
    OverlayContextGuard guard(imguiCtx_);

    ImGui::GetStyle().FontScaleDpi = dpiScale_;
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    const auto& pal = theme::C();
    const float s = dpiScale_;
    const float pad = 20.0f * s;

    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(static_cast<float>(width_), static_cast<float>(height_)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10.0f * s, 10.0f * s));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::ToVec4(theme::WithAlpha(pal.canvas, settings_.opacity)));
    ImGui::PushStyleColor(ImGuiCol_Border, theme::ToVec4(pal.borderStrong));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, theme::ToVec4(pal.surfaceInset));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, theme::ToVec4(pal.surfaceHover));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, theme::ToVec4(pal.surfaceRaised));
    ImGui::PushStyleColor(ImGuiCol_Text, theme::ToVec4(pal.textPrimary));
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, theme::ToVec4(pal.textSecondary));

    constexpr ImGuiWindowFlags kFlags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("##WorkshopOverlayMenu", nullptr, kFlags)) {
        // Header row
        ImGui::PushFont(fontSemiBold_, 18.0f);
        ImGui::TextUnformatted("In-game Workshop Maps");
        ImGui::PopFont();

        const std::string hotkeyHint = backend::workshop::WorkshopHotkeyLabel(settings_.toggleVk) +
                                       (settings_.controllerChordEnabled ? " / LB+RB+Back" : "");
        const std::string closeLabel = "Close (" + hotkeyHint + ")";
        ImGui::SameLine();
        ImGui::PushFont(fontRegular_, 12.0f);
        const float closeW = ImGui::CalcTextSize(closeLabel.c_str()).x + 22.0f * s;
        ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), static_cast<float>(width_) - pad - closeW));
        ImGui::PushStyleColor(ImGuiCol_Button, theme::ToVec4(pal.surfaceRaised));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::ToVec4(pal.surfaceHover));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::ToVec4(pal.surfaceActive));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f * s);
        if (ImGui::Button(closeLabel.c_str(), ImVec2(closeW, 28.0f * s))) {
            SetOpen(false);
        }
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(3);
        ImGui::PopFont();

        ImGui::PushFont(fontRegular_, 13.0f);
        ImGui::TextColored(
            theme::ToVec4(pal.textSecondary),
            activeTab_ == Tab::Play
                ? "Switch between installed Workshop maps and load directly into Freeplay."
                : "Download & install Workshop maps right into Freeplay without closing Rocket League.");
        ImGui::PopFont();

        // Top mode tabs + focus-free live search bar
        {
            ImGui::PushFont(fontSemiBold_, 13.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 7.0f * s);
            auto drawTab = [&](const char* label, Tab tab) {
                const bool active = (activeTab_ == tab);
                ImGui::PushStyleColor(ImGuiCol_Button,
                                      theme::ToVec4(active ? pal.accent : pal.surfaceRaised));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                                      theme::ToVec4(active ? pal.accentHover : pal.surfaceHover));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                                      theme::ToVec4(active ? pal.accentActive : pal.surfaceActive));
                ImGui::PushStyleColor(ImGuiCol_Text,
                                      theme::ToVec4(active ? pal.onAccent : pal.textSecondary));
                const float tabW = ImGui::CalcTextSize(label).x + 26.0f * s;
                if (ImGui::Button(label, ImVec2(tabW, 30.0f * s))) {
                    activeTab_ = tab;
                    SetSearchActive(false);
                }
                ImGui::PopStyleColor(4);
            };
            char playTab[64];
            std::snprintf(playTab, sizeof(playTab), "Pre-installed (%zu)", slots_.size());
            drawTab(playTab, Tab::Play);
            ImGui::SameLine();
            char dlTab[80];
            if (!pendingInstalls_.empty()) {
                std::snprintf(dlTab, sizeof(dlTab), "Download maps (%zu queued)", pendingInstalls_.size());
            } else {
                std::snprintf(dlTab, sizeof(dlTab), "Download maps");
            }
            drawTab(dlTab, Tab::Download);
            ImGui::PopStyleVar();
            ImGui::PopFont();

            // Search box right-aligned on the tabs row (works across both tabs without stealing RL focus)
            ImGui::SameLine();
            ImGui::PushFont(fontRegular_, 12.5f);
            const float availRight = static_cast<float>(width_) - pad - ImGui::GetCursorPosX();
            const float searchW = std::clamp(availRight, 170.0f * s, 290.0f * s);
            ImGui::SetCursorPosX(static_cast<float>(width_) - pad - searchW);
            const ImVec2 sPos = ImGui::GetCursorScreenPos();
            const float sH = 30.0f * s;
            const bool hasClear = !searchQuery_.empty();
            const float clearW = hasClear ? 24.0f * s : 0.0f;

            ImGui::InvisibleButton("##searchHit", ImVec2(searchW - clearW, sH));
            const bool searchHovered = ImGui::IsItemHovered();
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                SetSearchActive(true);
            }
            const bool activeNow = searchActive_.load();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImRect sRect(sPos, ImVec2(sPos.x + searchW, sPos.y + sH));
            dl->AddRectFilled(sRect.Min, sRect.Max, pal.surfaceInset, 7.0f * s);
            dl->AddRect(sRect.Min, sRect.Max,
                        activeNow ? pal.accentBorder : (searchHovered ? pal.borderStrong : pal.borderSubtle),
                        7.0f * s, activeNow ? 1.5f : 1.0f, ImDrawFlags_RoundCornersAll);

            const std::string displayText =
                searchQuery_.empty()
                    ? (activeNow ? "Type to search..." : "Search maps & authors...")
                    : searchQuery_;
            const bool caretOn = activeNow && ((NowMs() / 480) % 2 == 0);
            const std::string rendered =
                (searchQuery_.empty() && !activeNow)
                    ? displayText
                    : (searchQuery_ + (caretOn ? "|" : ""));
            dl->PushClipRect(ImVec2(sRect.Min.x + 10.0f * s, sRect.Min.y),
                             ImVec2(sRect.Max.x - clearW - 6.0f * s, sRect.Max.y), true);
            const float textY = sRect.Min.y + (sH - ImGui::GetFontSize()) * 0.5f;
            dl->AddText(ImVec2(sRect.Min.x + 10.0f * s, textY),
                        (searchQuery_.empty() && !activeNow) ? pal.textTertiary : pal.textPrimary,
                        rendered.c_str());
            dl->PopClipRect();

            bool clearClicked = false;
            if (hasClear) {
                ImGui::SameLine(0.0f, 0.0f);
                ImGui::SetCursorScreenPos(ImVec2(sRect.Max.x - clearW, sRect.Min.y + 3.0f * s));
                ImGui::PushStyleColor(ImGuiCol_Button, theme::ToVec4(theme::WithAlpha(pal.surface, 0.0f)));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::ToVec4(pal.surfaceHover));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::ToVec4(pal.surfaceActive));
                ImGui::PushStyleColor(ImGuiCol_Text, theme::ToVec4(pal.textSecondary));
                if (ImGui::Button("x##clearSearch", ImVec2(clearW - 3.0f * s, sH - 6.0f * s))) {
                    searchQuery_.clear();
                    catalogPage_ = 0;
                    scrollToSelected_ = true;
                    clearClicked = true;
                }
                ImGui::PopStyleColor(4);
            }
            if (activeNow && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !searchHovered && !clearClicked) {
                SetSearchActive(false);
            }
            ImGui::PopFont();
        }

        if (activeTab_ == Tab::Play) {
            // Category filter pills (focus-free single-click filtering)
            std::vector<std::string> categories;
            for (const auto& slot : slots_) {
                if (!slot.category.empty() &&
                    std::none_of(categories.begin(), categories.end(), [&](const std::string& c) {
                        return LowerAscii(c) == LowerAscii(slot.category);
                    })) {
                    categories.push_back(slot.category);
                }
            }
            {
                ImGui::PushFont(fontRegular_, 12.5f);
                ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f * s);
                auto drawPill = [&](const char* label, const std::string& catValue) {
                    const bool active = LowerAscii(selectedCategory_) == LowerAscii(catValue);
                    ImGui::PushStyleColor(ImGuiCol_Button,
                                          theme::ToVec4(active ? pal.accentSubtle : pal.surfaceRaised));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                                          theme::ToVec4(active ? pal.accentSubtle : pal.surfaceHover));
                    ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::ToVec4(pal.surfaceActive));
                    ImGui::PushStyleColor(ImGuiCol_Text,
                                          theme::ToVec4(active ? pal.accent : pal.textSecondary));
                    const float pillW = ImGui::CalcTextSize(label).x + 20.0f * s;
                    if (ImGui::Button(label, ImVec2(pillW, 26.0f * s))) {
                        selectedCategory_ = catValue;
                        scrollToSelected_ = true;
                    }
                    ImGui::PopStyleColor(4);
                };
                drawPill("All", "");
                for (const std::string& cat : categories) {
                    ImGui::SameLine();
                    drawPill(cat.c_str(), cat);
                }
                ImGui::SameLine();
                char countBuf[40];
                std::snprintf(countBuf, sizeof(countBuf), "%zu installed", slots_.size());
                const float countW = ImGui::CalcTextSize(countBuf).x;
                ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(),
                                              static_cast<float>(width_) - pad - countW));
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(theme::ToVec4(pal.textTertiary), "%s", countBuf);
                ImGui::PopStyleVar();
                ImGui::PopFont();
            }

            const std::vector<int> visible = FilteredSlotIndices();
            if (!visible.empty() && std::find(visible.begin(), visible.end(), selectedIndex_) == visible.end()) {
                selectedIndex_ = visible.front();
            }

            const bool showPendingNote = !pendingInstalls_.empty();
            const float bannerReserve = (statusBanner_.empty() ? 0.0f : 24.0f * s) +
                                        (showPendingNote ? 22.0f * s : 0.0f);
            const float footerReserve = 52.0f * s;
            const float listHeight = std::max(130.0f * s, ImGui::GetContentRegionAvail().y - bannerReserve - footerReserve);

            ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::ToVec4(pal.surfaceInset));
            ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 9.0f * s);
            ImGui::BeginChild("##slotsList", ImVec2(-FLT_MIN, listHeight), ImGuiChildFlags_Borders);
            if (slots_.empty()) {
                ImGui::PushFont(fontSemiBold_, 15.0f);
                ImGui::SetCursorPos(ImVec2(24.0f * s, 44.0f * s));
                ImGui::TextUnformatted("No pre-installed Workshop maps yet");
                ImGui::PopFont();
                ImGui::PushFont(fontRegular_, 13.0f);
                ImGui::SetCursorPosX(24.0f * s);
                ImGui::PushTextWrapPos(static_cast<float>(width_) - pad * 2.0f - 48.0f * s);
                ImGui::TextColored(theme::ToVec4(pal.textSecondary),
                                   "Switch to \"Download maps\" above to queue Workshop maps in-game, or "
                                   "install maps in RocketSwap while Rocket League is closed.");
                ImGui::PopTextWrapPos();
                ImGui::PopFont();
            } else {
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const float rowH = 74.0f * s;
                const float rowPad = 8.0f * s;
                for (int slotIdx : visible) {
                    const auto& slot = slots_[static_cast<std::size_t>(slotIdx)];
                    const bool selected = (slotIdx == selectedIndex_);
                    const bool freeplayOk = backend::workshop::FreeplaySupportedArena(slot.arenaFile);

                    ImGui::PushID(slotIdx);
                    const ImVec2 pos = ImGui::GetCursorScreenPos();
                    const float availW = ImGui::GetContentRegionAvail().x;
                    ImGui::InvisibleButton("##row", ImVec2(availW, rowH));
                    if (selected && scrollToSelected_) {
                        ImGui::SetScrollHereY(0.5f);
                        scrollToSelected_ = false;
                    }
                    const bool hovered = ImGui::IsItemHovered();
                    const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
                    if (clicked) {
                        selectedIndex_ = slotIdx;
                        LaunchSelected();
                    }

                    const ImRect r(pos, ImVec2(pos.x + availW, pos.y + rowH));
                    const ImU32 bg = selected ? pal.accentSubtle
                                              : (hovered ? pal.surfaceHover : pal.surface);
                    const ImU32 border = selected ? pal.accentBorder : pal.borderSubtle;
                    dl->AddRectFilled(r.Min, r.Max, bg, 8.0f * s);
                    dl->AddRect(r.Min, r.Max, border, 8.0f * s, selected ? 1.5f : 1.0f,
                                ImDrawFlags_RoundCornersAll);

                    const float thumbW = 104.0f * s;
                    const float thumbH = rowH - rowPad * 2.0f;
                    const ImVec2 tMin(r.Min.x + rowPad, r.Min.y + rowPad);
                    const ImVec2 tMax(tMin.x + thumbW, tMin.y + thumbH);
                    const platform::Texture tex = ResolveThumbnail(slot.thumbnailPath);
                    if (tex.id != 0) {
                        dl->AddImageRounded(tex.id, tMin, tMax, ImVec2(0, 0), ImVec2(1, 1),
                                            IM_COL32_WHITE, 6.0f * s);
                    } else {
                        dl->AddRectFilled(tMin, tMax, pal.surfaceRaised, 6.0f * s);
                        dl->AddRect(tMin, tMax, pal.border, 6.0f * s);
                    }

                    const float textX = tMax.x + 12.0f * s;
                    const std::string badge =
                        !freeplayOk ? (slot.arenaLabel + " (No Freeplay)")
                                    : (hovered ? ("Play  ·  " + slot.arenaLabel)
                                               : ("Freeplay: " + slot.arenaLabel));
                    ImGui::PushFont(fontSemiBold_, 14.5f);
                    dl->AddText(ImVec2(textX, r.Min.y + 12.0f * s), pal.textPrimary, slot.mapName.c_str());
                    ImGui::PopFont();

                    ImGui::PushFont(fontRegular_, 12.0f);
                    const std::string meta = (slot.author.empty() ? "Community map" : ("by " + slot.author)) +
                                             (slot.category.empty() ? "" : ("  ·  " + slot.category));
                    dl->AddText(ImVec2(textX, r.Min.y + 34.0f * s), pal.textSecondary, meta.c_str());

                    const ImVec2 bSize = ImGui::CalcTextSize(badge.c_str());
                    const ImVec2 bMin(r.Max.x - bSize.x - 28.0f * s, r.Min.y + (rowH - (bSize.y + 10.0f * s)) * 0.5f);
                    const ImVec2 bMax(r.Max.x - 10.0f * s, bMin.y + bSize.y + 10.0f * s);
                    dl->AddRectFilled(bMin, bMax, freeplayOk ? pal.successSubtle : pal.warningSubtle, 5.0f * s);
                    dl->AddRect(bMin, bMax, freeplayOk ? pal.successBorder : pal.warningBorder, 5.0f * s);
                    dl->AddText(ImVec2(bMin.x + 9.0f * s, bMin.y + 5.0f * s),
                                freeplayOk ? pal.success : pal.warning, badge.c_str());
                    ImGui::PopFont();

                    ImGui::PopID();
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();

            if (!statusBanner_.empty()) {
                ImGui::PushFont(fontRegular_, 12.5f);
                ImU32 toneCol = pal.info;
                if (pollState_ == backend::WorkshopLaunchPollState::Launched) toneCol = pal.success;
                else if (pollState_ == backend::WorkshopLaunchPollState::BridgeUnavailable) toneCol = pal.warning;
                ImGui::TextColored(theme::ToVec4(toneCol), "%s", statusBanner_.c_str());
                ImGui::PopFont();
            }
            if (showPendingNote) {
                ImGui::PushFont(fontRegular_, 12.0f);
                ImGui::TextColored(theme::ToVec4(pal.accent),
                                   "%zu downloaded map(s) queued — RocketSwap installs them automatically when Rocket League closes.",
                                   pendingInstalls_.size());
                ImGui::PopFont();
            }

            // Footer bar
            ImGui::PushFont(fontRegular_, 12.0f);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(
                theme::ToVec4(pal.textTertiary),
                "Click: Play immediately   ·   D-Pad/Up/Down + A/Enter: Play   ·   Esc or B: Close");
            ImGui::PopFont();

            const bool hasSelection =
                selectedIndex_ >= 0 && selectedIndex_ < static_cast<int>(slots_.size());
            const bool canLaunch = hasSelection && backend::workshop::FreeplaySupportedArena(
                                                       slots_[static_cast<std::size_t>(selectedIndex_)].arenaFile);

            ImGui::SameLine();
            ImGui::PushFont(fontSemiBold_, 13.5f);
            const float btnW = 168.0f * s;
            ImGui::SetCursorPosX(static_cast<float>(width_) - pad - btnW);
            ImGui::BeginDisabled(!canLaunch);
            ImGui::PushStyleColor(ImGuiCol_Button, theme::ToVec4(pal.accent));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::ToVec4(pal.accentHover));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::ToVec4(pal.accentActive));
            ImGui::PushStyleColor(ImGuiCol_Text, theme::ToVec4(pal.onAccent));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 7.0f * s);
            if (ImGui::Button("Launch in Freeplay", ImVec2(btnW, 34.0f * s))) {
                LaunchSelected();
            }
            ImGui::PopStyleVar();
            ImGui::PopStyleColor(4);
            ImGui::EndDisabled();
            ImGui::PopFont();
        } else {
            // Download maps tab
            const std::vector<int> filtered = FilteredCatalogIndices();
            constexpr int kPageSize = 12;
            const int totalPages = std::max(1, (static_cast<int>(filtered.size()) + kPageSize - 1) / kPageSize);
            catalogPage_ = std::clamp(catalogPage_, 0, totalPages - 1);

            {
                ImGui::PushFont(fontRegular_, 12.5f);
                ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f * s);
                static constexpr const char* kFilterLabels[] = {
                    "All", "Rings", "Dribble", "Aerial", "Parkour", "Training", "Co-op"
                };
                for (int fi = 0; fi < static_cast<int>(std::size(kFilterLabels)); ++fi) {
                    if (fi > 0) ImGui::SameLine();
                    const char* lbl = kFilterLabels[fi];
                    const bool active = (LowerAscii(downloadFilter_) == LowerAscii(lbl));
                    ImGui::PushStyleColor(ImGuiCol_Button,
                                          theme::ToVec4(active ? pal.accentSubtle : pal.surfaceRaised));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                                          theme::ToVec4(active ? pal.accentSubtle : pal.surfaceHover));
                    ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::ToVec4(pal.surfaceActive));
                    ImGui::PushStyleColor(ImGuiCol_Text,
                                          theme::ToVec4(active ? pal.accent : pal.textSecondary));
                    const float pw = ImGui::CalcTextSize(lbl).x + 18.0f * s;
                    if (ImGui::Button(lbl, ImVec2(pw, 26.0f * s))) {
                        downloadFilter_ = lbl;
                        catalogPage_ = 0;
                    }
                    ImGui::PopStyleColor(4);
                }

                // Pagination controls right-aligned on filter row
                char pageBuf[32];
                std::snprintf(pageBuf, sizeof(pageBuf), "%d / %d", catalogPage_ + 1, totalPages);
                const float navBtnW = 28.0f * s;
                const float pageTextW = ImGui::CalcTextSize(pageBuf).x + 12.0f * s;
                const float navTotalW = navBtnW * 2.0f + pageTextW + 8.0f * s;
                ImGui::SameLine();
                ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(),
                                              static_cast<float>(width_) - pad - navTotalW));
                ImGui::PushStyleColor(ImGuiCol_Button, theme::ToVec4(pal.surfaceRaised));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::ToVec4(pal.surfaceHover));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::ToVec4(pal.surfaceActive));
                ImGui::BeginDisabled(catalogPage_ <= 0);
                if (ImGui::Button("<##dlPrev", ImVec2(navBtnW, 26.0f * s))) {
                    --catalogPage_;
                }
                ImGui::EndDisabled();
                ImGui::SameLine(0.0f, 4.0f * s);
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(theme::ToVec4(pal.textSecondary), "%s", pageBuf);
                ImGui::SameLine(0.0f, 4.0f * s);
                ImGui::BeginDisabled(catalogPage_ + 1 >= totalPages);
                if (ImGui::Button(">##dlNext", ImVec2(navBtnW, 26.0f * s))) {
                    ++catalogPage_;
                }
                ImGui::EndDisabled();
                ImGui::PopStyleColor(3);
                ImGui::PopStyleVar();
                ImGui::PopFont();
            }

            std::string activeId;
            std::string activeName;
            std::string lastLiveId;
            std::string resultMsg;
            bool resultOk = true;
            {
                std::scoped_lock lock(downloadMutex_);
                activeId = downloadingMapId_;
                activeName = downloadingMapName_;
                lastLiveId = lastInstalledLiveMapId_;
                resultMsg = downloadResultMessage_;
                resultOk = downloadResultOk_;
            }
            const bool busy = downloadBusy_.load();
            const std::string opStatus = (busy && catalog_) ? catalog_->OperationStatus() : std::string{};
            const std::string dlBanner = busy
                ? ("Downloading " + activeName + ": " + (opStatus.empty() ? "Connecting to BakkesPlugins..." : opStatus))
                : resultMsg;

            const backend::InstalledWorkshopSlot* readyToPlaySlot = nullptr;
            if (!busy && !lastLiveId.empty()) {
                for (const auto& slot : slots_) {
                    if (slot.mapId == lastLiveId && backend::workshop::FreeplaySupportedArena(slot.arenaFile)) {
                        readyToPlaySlot = &slot;
                        break;
                    }
                }
            }

            const float bannerReserve = (dlBanner.empty() ? 0.0f : 30.0f * s) +
                                        (pendingInstalls_.empty() ? 0.0f : 22.0f * s);
            const float footerReserve = 32.0f * s;
            const float listHeight = std::max(130.0f * s, ImGui::GetContentRegionAvail().y - bannerReserve - footerReserve);

            ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::ToVec4(pal.surfaceInset));
            ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 9.0f * s);
            ImGui::BeginChild("##catalogDownloadList", ImVec2(-FLT_MIN, listHeight), ImGuiChildFlags_Borders);
            if (!catalog_ || filtered.empty()) {
                ImGui::PushFont(fontRegular_, 13.0f);
                ImGui::SetCursorPos(ImVec2(24.0f * s, 44.0f * s));
                ImGui::TextColored(theme::ToVec4(pal.textSecondary),
                                   !catalog_ ? "Workshop catalog is still loading..."
                                             : "No Workshop maps matched that filter.");
                ImGui::PopFont();
            } else {
                const auto& allMaps = catalog_->All();
                const int startIdx = catalogPage_ * kPageSize;
                const int endIdx = std::min(static_cast<int>(filtered.size()), startIdx + kPageSize);
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const float rowH = 74.0f * s;
                const float rowPad = 8.0f * s;

                for (int fi = startIdx; fi < endIdx; ++fi) {
                    const int mapIdx = filtered[static_cast<std::size_t>(fi)];
                    const auto& map = allMaps[static_cast<std::size_t>(mapIdx)];

                    const auto installedIt = std::find_if(slots_.begin(), slots_.end(), [&](const auto& slot) {
                        return slot.mapId == map.id;
                    });
                    const auto pendingIt = std::find_if(pendingInstalls_.begin(), pendingInstalls_.end(), [&](const auto& p) {
                        return p.mapId == map.id;
                    });
                    const bool isInstalled = (installedIt != slots_.end());
                    const bool isPending = (pendingIt != pendingInstalls_.end());
                    const bool isThisDownloading = busy && activeId == map.id;

                    ImGui::PushID(mapIdx);
                    const ImVec2 pos = ImGui::GetCursorScreenPos();
                    const float availW = ImGui::GetContentRegionAvail().x;
                    const ImRect r(pos, ImVec2(pos.x + availW, pos.y + rowH));
                    dl->AddRectFilled(r.Min, r.Max, pal.surface, 8.0f * s);
                    dl->AddRect(r.Min, r.Max, pal.borderSubtle, 8.0f * s);

                    const float thumbW = 104.0f * s;
                    const float thumbH = rowH - rowPad * 2.0f;
                    const ImVec2 tMin(r.Min.x + rowPad, r.Min.y + rowPad);
                    const ImVec2 tMax(tMin.x + thumbW, tMin.y + thumbH);
                    const platform::Texture tex = ResolveThumbnail(map.thumbnailPath);
                    if (tex.id != 0) {
                        dl->AddImageRounded(tex.id, tMin, tMax, ImVec2(0, 0), ImVec2(1, 1),
                                            IM_COL32_WHITE, 6.0f * s);
                    } else {
                        dl->AddRectFilled(tMin, tMax, pal.surfaceRaised, 6.0f * s);
                        dl->AddRect(tMin, tMax, pal.border, 6.0f * s);
                    }

                    const float btnW = 148.0f * s;
                    const float btnH = 30.0f * s;
                    const float textMaxX = r.Max.x - btnW - 22.0f * s;
                    const float textX = tMax.x + 12.0f * s;

                    dl->PushClipRect(ImVec2(textX, r.Min.y), ImVec2(textMaxX, r.Max.y), true);
                    ImGui::PushFont(fontSemiBold_, 14.5f);
                    dl->AddText(ImVec2(textX, r.Min.y + 13.0f * s), pal.textPrimary, map.name.c_str());
                    ImGui::PopFont();
                    ImGui::PushFont(fontRegular_, 12.0f);
                    const std::string meta =
                        (map.author.empty() ? "Community" : ("by " + map.author)) + "  ·  #" + map.id;
                    dl->AddText(ImVec2(textX, r.Min.y + 35.0f * s), pal.textSecondary, meta.c_str());
                    ImGui::PopFont();
                    dl->PopClipRect();

                    ImGui::SetCursorScreenPos(
                        ImVec2(r.Max.x - btnW - 10.0f * s, r.Min.y + (rowH - btnH) * 0.5f));
                    ImGui::PushFont(fontSemiBold_, 12.5f);
                    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f * s);
                    if (isInstalled) {
                        const std::string lbl = "Play · " + installedIt->arenaLabel;
                        ImGui::PushStyleColor(ImGuiCol_Button, theme::ToVec4(pal.successSubtle));
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::ToVec4(pal.surfaceHover));
                        ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::ToVec4(pal.surfaceActive));
                        ImGui::PushStyleColor(ImGuiCol_Text, theme::ToVec4(pal.success));
                        if (ImGui::Button(lbl.c_str(), ImVec2(btnW, btnH))) {
                            LaunchSlot(*installedIt);
                            activeTab_ = Tab::Play;
                        }
                        ImGui::PopStyleColor(4);
                    } else if (isPending) {
                        const std::string lbl = "Queued (" + pendingIt->arenaLabel + ")";
                        ImGui::BeginDisabled(true);
                        ImGui::PushStyleColor(ImGuiCol_Button, theme::ToVec4(pal.accentSubtle));
                        ImGui::PushStyleColor(ImGuiCol_Text, theme::ToVec4(pal.accent));
                        ImGui::Button(lbl.c_str(), ImVec2(btnW, btnH));
                        ImGui::PopStyleColor(2);
                        ImGui::EndDisabled();
                    } else {
                        const char* lbl = isThisDownloading ? "Downloading..." : "Download";
                        ImGui::BeginDisabled(busy);
                        ImGui::PushStyleColor(ImGuiCol_Button, theme::ToVec4(pal.accent));
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::ToVec4(pal.accentHover));
                        ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::ToVec4(pal.accentActive));
                        ImGui::PushStyleColor(ImGuiCol_Text, theme::ToVec4(pal.onAccent));
                        if (ImGui::Button(lbl, ImVec2(btnW, btnH))) {
                            StartDownload(map);
                        }
                        ImGui::PopStyleColor(4);
                        ImGui::EndDisabled();
                    }
                    ImGui::PopStyleVar();
                    ImGui::PopFont();

                    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + rowH));
                    ImGui::Dummy(ImVec2(availW, 0.0f));
                    ImGui::PopID();
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();

            if (!dlBanner.empty()) {
                ImGui::PushFont(fontRegular_, 12.5f);
                const ImU32 col = busy ? pal.info : (resultOk ? pal.success : pal.warning);
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(theme::ToVec4(col), "%s", dlBanner.c_str());
                ImGui::PopFont();
                if (readyToPlaySlot != nullptr) {
                    ImGui::SameLine();
                    ImGui::PushFont(fontSemiBold_, 12.5f);
                    const std::string quickLbl = "Play " + readyToPlaySlot->arenaLabel + " now";
                    const float qW = ImGui::CalcTextSize(quickLbl.c_str()).x + 22.0f * s;
                    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), static_cast<float>(width_) - pad - qW));
                    ImGui::PushStyleColor(ImGuiCol_Button, theme::ToVec4(pal.success));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::ToVec4(pal.accentHover));
                    ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::ToVec4(pal.accentActive));
                    ImGui::PushStyleColor(ImGuiCol_Text, theme::ToVec4(pal.onAccent));
                    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f * s);
                    if (ImGui::Button(quickLbl.c_str(), ImVec2(qW, 24.0f * s))) {
                        LaunchSlot(*readyToPlaySlot);
                        activeTab_ = Tab::Play;
                    }
                    ImGui::PopStyleVar();
                    ImGui::PopStyleColor(4);
                    ImGui::PopFont();
                }
            }
            if (!pendingInstalls_.empty()) {
                ImGui::PushFont(fontRegular_, 12.0f);
                std::string queuedNames;
                for (std::size_t qi = 0; qi < pendingInstalls_.size(); ++qi) {
                    if (qi > 0) queuedNames += ", ";
                    queuedNames += pendingInstalls_[qi].mapName + " (" + pendingInstalls_[qi].arenaLabel + ")";
                }
                ImGui::TextColored(
                    theme::ToVec4(pal.accent),
                    "Queued for next RL exit: %s", queuedNames.c_str());
                ImGui::PopFont();
            }
            ImGui::PushFont(fontRegular_, 12.0f);
            ImGui::TextColored(
                theme::ToVec4(pal.textTertiary),
                "Installs live into unused Freeplay arenas so you can play immediately without restarting Rocket League.");
            ImGui::PopFont();
        }
    }
    ImGui::End();
    ImGui::PopStyleColor(7);
    ImGui::PopStyleVar(4);

    ImGui::Render();
    renderer_.BeginFrame(theme::ToVec4(pal.canvas));
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    renderer_.Present(/*vsync=*/false);
}

LRESULT CALLBACK WorkshopOverlay::WndProcThunk(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    WorkshopOverlay* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<WorkshopOverlay*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<WorkshopOverlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self != nullptr) return self->WndProc(hwnd, msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT WorkshopOverlay::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_MOUSEACTIVATE) {
        return MA_NOACTIVATE;
    }
    if (imguiCtx_ != nullptr) {
        OverlayContextGuard guard(imguiCtx_);
        if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam) != 0) {
            return TRUE;
        }
    }
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_SIZE:
            if (wParam != SIZE_MINIMIZED && renderer_.valid()) {
                const int w = LOWORD(lParam);
                const int h = HIWORD(lParam);
                if (w > 0 && h > 0) {
                    width_ = w;
                    height_ = h;
                    renderer_.Resize(w, h);
                }
            }
            return 0;
        case WM_CLOSE:
            SetOpen(false);
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

}  // namespace rs::app
