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
#include "ui/WorkshopFormat.h"
#include "ui/theme/Icons.h"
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

constexpr int kCatalogPageSize = 12;

// Shortens `text` with "..." to fit `maxWidth` in the current font.
std::string FitText(const std::string& text, float maxWidth) {
    if (ImGui::CalcTextSize(text.c_str()).x <= maxWidth) return text;
    std::string out = text;
    while (!out.empty() && ImGui::CalcTextSize((out + "...").c_str()).x > maxWidth) PopLastUtf8Codepoint(out);
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out.empty() ? std::string{} : out + "...";
}

// A keyboard key cap in the current font. Returns its width.
float DrawKeycap(ImDrawList* dl, const ImVec2& pos, float height, const char* label, float s) {
    const auto& pal = theme::C();
    const ImVec2 text = ImGui::CalcTextSize(label);
    const float w = std::max(height, text.x + 12.0f * s);
    const ImVec2 max(pos.x + w, pos.y + height);
    dl->AddRectFilled(pos, max, pal.surfaceRaised, 4.0f * s);
    dl->AddRect(pos, max, pal.borderStrong, 4.0f * s);
    dl->AddLine(ImVec2(pos.x + 3.0f * s, max.y - 1.0f), ImVec2(max.x - 3.0f * s, max.y - 1.0f), pal.borderStrong);
    dl->AddText(ImVec2(pos.x + (w - text.x) * 0.5f, pos.y + (height - text.y) * 0.5f - 1.0f), pal.textPrimary, label);
    return w;
}

// A thin progress track. A negative fraction shows a moving segment instead.
void DrawProgress(ImDrawList* dl, const ImVec2& min, const ImVec2& max, float fraction) {
    const auto& pal = theme::C();
    const float r = (max.y - min.y) * 0.5f;
    dl->AddRectFilled(min, max, pal.surfaceRaised, r);
    if (fraction >= 0.0f) {
        const float w = std::max(max.y - min.y, (max.x - min.x) * std::clamp(fraction, 0.0f, 1.0f));
        dl->AddRectFilled(min, ImVec2(min.x + w, max.y), pal.accent, r);
        return;
    }
    const float span = (max.x - min.x) * 0.3f;
    const float t = static_cast<float>(NowMs() % 1250) / 1250.0f;
    const float x0 = min.x - span + (max.x - min.x + span) * t;
    dl->PushClipRect(min, max, true);
    dl->AddRectFilled(ImVec2(x0, min.y), ImVec2(x0 + span, max.y), pal.accent, r);
    dl->PopClipRect();
}

// Map artwork cropped to fill the box, or a placeholder without one.
void DrawThumb(ImDrawList* dl, const platform::Texture& tex, const ImVec2& min, const ImVec2& max,
               float rounding) {
    const auto& pal = theme::C();
    if (!tex.valid()) {
        dl->AddRectFilled(min, max, pal.surfaceRaised, rounding);
        icons::DrawCentered(dl, icons::Icon::Workshop, ImVec2((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f),
                            (max.y - min.y) * 0.4f, pal.textDisabled);
        return;
    }
    ImVec2 uv0(0.0f, 0.0f), uv1(1.0f, 1.0f);
    const float boxAspect = (max.x - min.x) / std::max(1.0f, max.y - min.y);
    const float texAspect = tex.size.y > 0.0f ? tex.size.x / tex.size.y : boxAspect;
    if (texAspect > boxAspect) {
        uv0.x = (1.0f - boxAspect / texAspect) * 0.5f;
        uv1.x = 1.0f - uv0.x;
    } else if (texAspect < boxAspect) {
        uv0.y = (1.0f - texAspect / boxAspect) * 0.5f;
        uv1.y = 1.0f - uv0.y;
    }
    dl->AddImageRounded(tex.id, min, max, uv0, uv1, IM_COL32_WHITE, rounding);
}

enum class ButtonTone { Primary, Neutral, Ghost, Success, Accent };

// An ImGui button in one of the overlay's button styles.
bool ToneButton(const char* label, const ImVec2& size, ButtonTone tone, float s, bool disabled = false) {
    const auto& pal = theme::C();
    ImU32 fill = pal.surfaceRaised, hover = pal.surfaceHover, active = pal.surfaceActive, text = pal.textPrimary;
    switch (tone) {
        case ButtonTone::Primary:
            fill = pal.accent; hover = pal.accentHover; active = pal.accentActive; text = pal.onAccent; break;
        case ButtonTone::Success:
            fill = pal.successSubtle; hover = pal.surfaceHover; text = pal.success; break;
        case ButtonTone::Accent:
            fill = pal.accentSubtle; hover = pal.accentSubtle; text = pal.accent; break;
        case ButtonTone::Ghost:
            fill = theme::WithAlpha(pal.surface, 0.0f); text = pal.textSecondary; break;
        case ButtonTone::Neutral: break;
    }
    ImGui::PushStyleColor(ImGuiCol_Button, theme::ToVec4(fill));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::ToVec4(hover));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::ToVec4(active));
    ImGui::PushStyleColor(ImGuiCol_Text, theme::ToVec4(text));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 7.0f * s);
    ImGui::BeginDisabled(disabled);
    const bool clicked = ImGui::Button(label, size);
    ImGui::EndDisabled();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(4);
    return clicked;
}

struct MessageBar {
    std::string text;
    ImU32 tone = 0;
    ImU32 fill = 0;
    ImU32 border = 0;
    std::string action;  // optional button label
};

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
        catalogSelected_ = 0;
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
    keyboardNav_ = false;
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

    const auto edge = [](int vk, bool& wasDown) {
        const bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
        const bool pressed = down && !wasDown;
        wasDown = down;
        return pressed;
    };
    const bool upPressed = edge(VK_UP, upWasDown_);
    const bool downPressed = edge(VK_DOWN, downWasDown_);
    const bool leftPressed = edge(VK_LEFT, leftWasDown_);
    const bool rightPressed = edge(VK_RIGHT, rightWasDown_);
    const bool enterPressed = edge(VK_RETURN, enterWasDown_);

    bool padUpPressed = false;
    bool padDownPressed = false;
    bool padLeftPressed = false;
    bool padRightPressed = false;
    bool padAPressed = false;
    bool padBPressed = false;
    {
        bool connected = false;
        const auto buttons = backend::ControllerButtons(&connected);
        if (connected) {
            const auto padEdge = [&](int code, bool& wasDown) {
                const bool down = HasControllerButton(buttons, code);
                const bool pressed = down && !wasDown;
                wasDown = down;
                return pressed;
            };
            padUpPressed = padEdge(XINPUT_GAMEPAD_DPAD_UP, padUpWasDown_);
            padDownPressed = padEdge(XINPUT_GAMEPAD_DPAD_DOWN, padDownWasDown_);
            padLeftPressed = padEdge(XINPUT_GAMEPAD_DPAD_LEFT, padLeftWasDown_);
            padRightPressed = padEdge(XINPUT_GAMEPAD_DPAD_RIGHT, padRightWasDown_);
            padAPressed = padEdge(XINPUT_GAMEPAD_A, padAWasDown_);
            padBPressed = padEdge(XINPUT_GAMEPAD_B, padBWasDown_);
        } else {
            padUpWasDown_ = padDownWasDown_ = padLeftWasDown_ = padRightWasDown_ = false;
            padAWasDown_ = padBWasDown_ = false;
        }
    }

    if (padBPressed) {
        SetOpen(false);
        return;
    }
    if (searchActive_.load()) return;

    // Left/Right (keyboard or D-pad) switch between the two tabs.
    if (leftPressed || rightPressed || padLeftPressed || padRightPressed) {
        activeTab_ = activeTab_ == Tab::Play ? Tab::Download : Tab::Play;
        scrollToSelected_ = true;
        return;
    }
    const bool up = upPressed || padUpPressed;
    const bool down = downPressed || padDownPressed;
    const bool confirm = enterPressed || padAPressed;

    if (activeTab_ == Tab::Play) {
        const std::vector<int> visible = FilteredSlotIndices();
        if (visible.empty()) return;
        auto posIt = std::find(visible.begin(), visible.end(), selectedIndex_);
        int visPos = (posIt == visible.end()) ? 0 : static_cast<int>(std::distance(visible.begin(), posIt));
        const int count = static_cast<int>(visible.size());
        if (up) visPos = (visPos - 1 + count) % count;
        else if (down) visPos = (visPos + 1) % count;
        selectedIndex_ = visible[static_cast<std::size_t>(visPos)];
        if (up || down) {
            scrollToSelected_ = true;
            keyboardNav_ = true;
        }
        if (confirm) LaunchSelected();
        return;
    }

    const std::vector<int> visible = FilteredCatalogIndices();
    if (visible.empty()) return;
    const int count = static_cast<int>(visible.size());
    catalogSelected_ = std::clamp(catalogSelected_, 0, count - 1);
    if (up) catalogSelected_ = (catalogSelected_ - 1 + count) % count;
    else if (down) catalogSelected_ = (catalogSelected_ + 1) % count;
    if (up || down) {
        catalogPage_ = catalogSelected_ / kCatalogPageSize;
        scrollToSelected_ = true;
        keyboardNav_ = true;
    }
    if (confirm) ActivateCatalogMap(visible[static_cast<std::size_t>(catalogSelected_)]);
}

void WorkshopOverlay::ActivateCatalogMap(int mapIndex) {
    if (!catalog_) return;
    const auto& allMaps = catalog_->All();
    if (mapIndex < 0 || mapIndex >= static_cast<int>(allMaps.size())) return;
    const auto& map = allMaps[static_cast<std::size_t>(mapIndex)];
    const auto slot = std::find_if(slots_.begin(), slots_.end(),
                                   [&](const auto& item) { return item.mapId == map.id; });
    if (slot != slots_.end()) {
        LaunchSlot(*slot);
        activeTab_ = Tab::Play;
        return;
    }
    const bool queued = std::any_of(pendingInstalls_.begin(), pendingInstalls_.end(),
                                    [&](const auto& item) { return item.mapId == map.id; });
    if (!queued && !downloadBusy_.load()) StartDownload(map);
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
    const int w = std::min(maxW, static_cast<int>(std::lround(880.0f * dpiScale_)));
    const int h = std::min(maxH, static_cast<int>(std::lround(600.0f * dpiScale_)));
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
    const float pad = 22.0f * s;
    const float winW = static_cast<float>(width_);

    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(winW, static_cast<float>(height_)));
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
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float leftX = ImGui::GetCursorScreenPos().x;
        const float rightX = winW - pad;
        const std::string hotkey = backend::workshop::WorkshopHotkeyLabel(settings_.toggleVk);

        // --- header: mark, title, close --------------------------------------
        {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float mark = 38.0f * s;
            dl->AddRectFilled(p, ImVec2(p.x + mark, p.y + mark), pal.accentSubtle, 9.0f * s);
            dl->AddRect(p, ImVec2(p.x + mark, p.y + mark), pal.accentBorder, 9.0f * s);
            icons::DrawCentered(dl, icons::Icon::Workshop, ImVec2(p.x + mark * 0.5f, p.y + mark * 0.5f),
                                20.0f * s, pal.accent);
            const float textX = p.x + mark + 12.0f * s;
            ImGui::PushFont(fontSemiBold_, 18.0f);
            dl->AddText(ImVec2(textX, p.y), pal.textPrimary, "Workshop Maps");
            ImGui::PopFont();
            ImGui::PushFont(fontRegular_, 12.5f);
            dl->AddText(ImVec2(textX, p.y + 22.0f * s), pal.textSecondary,
                        activeTab_ == Tab::Play ? "Jump into a map you installed. It loads in Freeplay."
                                                : "Get new maps without leaving Rocket League.");

            const char* closeText = "Close";
            const float keyH = 20.0f * s;
            const float keyW = std::max(keyH, ImGui::CalcTextSize(hotkey.c_str()).x + 12.0f * s);
            const float closeW = 14.0f * s + ImGui::CalcTextSize(closeText).x + 8.0f * s + keyW + 8.0f * s;
            const float closeH = 30.0f * s;
            ImGui::SetCursorScreenPos(ImVec2(rightX - closeW, p.y + (mark - closeH) * 0.5f));
            if (ToneButton("##closeOverlay", ImVec2(closeW, closeH), ButtonTone::Neutral, s)) SetOpen(false);
            const ImVec2 b = ImGui::GetItemRectMin();
            const float textY = b.y + (closeH - ImGui::GetFontSize()) * 0.5f;
            dl->AddText(ImVec2(b.x + 14.0f * s, textY), pal.textSecondary, closeText);
            DrawKeycap(dl, ImVec2(b.x + 14.0f * s + ImGui::CalcTextSize(closeText).x + 8.0f * s,
                                  b.y + (closeH - keyH) * 0.5f),
                       keyH, hotkey.c_str(), s);
            ImGui::PopFont();
            ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + mark + 16.0f * s));
        }

        // --- tabs and search --------------------------------------------------
        {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float h = 36.0f * s;
            const float inset = 3.0f * s;
            ImGui::PushFont(fontSemiBold_, 13.0f);
            struct TabSpec { const char* label; Tab tab; std::size_t count; };
            const TabSpec tabs[] = {{"Installed", Tab::Play, slots_.size()},
                                    {"Get maps", Tab::Download, pendingInstalls_.size()}};
            float widths[2]{};
            float total = inset * 2.0f;
            for (int i = 0; i < 2; ++i) {
                widths[i] = ImGui::CalcTextSize(tabs[i].label).x + 32.0f * s +
                            (tabs[i].count > 0 ? 26.0f * s : 0.0f);
                total += widths[i];
            }
            dl->AddRectFilled(p, ImVec2(p.x + total, p.y + h), pal.surfaceInset, 10.0f * s);
            dl->AddRect(p, ImVec2(p.x + total, p.y + h), pal.borderSubtle, 10.0f * s);
            float x = p.x + inset;
            for (int i = 0; i < 2; ++i) {
                const ImVec2 min(x, p.y + inset);
                const ImVec2 max(x + widths[i], p.y + h - inset);
                ImGui::SetCursorScreenPos(min);
                ImGui::PushID(i);
                if (ImGui::InvisibleButton("##tab", ImVec2(max.x - min.x, max.y - min.y))) {
                    activeTab_ = tabs[i].tab;
                    SetSearchActive(false);
                    scrollToSelected_ = true;
                }
                const bool hovered = ImGui::IsItemHovered();
                ImGui::PopID();
                const bool active = activeTab_ == tabs[i].tab;
                if (active) {
                    dl->AddRectFilled(min, max, pal.surfaceRaised, 8.0f * s);
                    dl->AddRect(min, max, pal.border, 8.0f * s);
                }
                const ImU32 textCol = active ? pal.textPrimary : (hovered ? pal.textPrimary : pal.textSecondary);
                const ImVec2 t = ImGui::CalcTextSize(tabs[i].label);
                const float tx = min.x + 16.0f * s;
                dl->AddText(ImVec2(tx, min.y + (max.y - min.y - t.y) * 0.5f), textCol, tabs[i].label);
                if (tabs[i].count > 0) {
                    ImGui::PushFont(fontSemiBold_, 11.0f);
                    const std::string count = std::to_string(tabs[i].count);
                    const ImVec2 c = ImGui::CalcTextSize(count.c_str());
                    const float bw = std::max(18.0f * s, c.x + 10.0f * s);
                    const ImVec2 bMin(tx + t.x + 8.0f * s, (min.y + max.y) * 0.5f - 9.0f * s);
                    const ImVec2 bMax(bMin.x + bw, bMin.y + 18.0f * s);
                    dl->AddRectFilled(bMin, bMax, active ? pal.accentSubtle : pal.surfaceRaised, 9.0f * s);
                    dl->AddText(ImVec2(bMin.x + (bw - c.x) * 0.5f, bMin.y + (18.0f * s - c.y) * 0.5f),
                                active ? pal.accent : pal.textTertiary, count.c_str());
                    ImGui::PopFont();
                }
                x += widths[i];
            }
            ImGui::PopFont();

            // Search box: typing goes through a keyboard hook, so the overlay
            // never takes focus from Rocket League.
            ImGui::PushFont(fontRegular_, 13.0f);
            const float searchW = std::clamp(rightX - (p.x + total) - 16.0f * s, 180.0f * s, 300.0f * s);
            const ImRect sRect(ImVec2(rightX - searchW, p.y), ImVec2(rightX, p.y + h));
            const bool hasClear = !searchQuery_.empty();
            const float clearW = hasClear ? 28.0f * s : 0.0f;
            ImGui::SetCursorScreenPos(sRect.Min);
            ImGui::InvisibleButton("##searchHit", ImVec2(searchW - clearW, h));
            const bool searchHovered = ImGui::IsItemHovered();
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) SetSearchActive(true);
            const bool activeNow = searchActive_.load();
            dl->AddRectFilled(sRect.Min, sRect.Max, pal.surfaceInset, 10.0f * s);
            dl->AddRect(sRect.Min, sRect.Max,
                        activeNow ? pal.accentBorder : (searchHovered ? pal.borderStrong : pal.borderSubtle),
                        10.0f * s, activeNow ? 1.5f : 1.0f);
            icons::DrawCentered(dl, icons::Icon::Search, ImVec2(sRect.Min.x + 18.0f * s, sRect.GetCenter().y),
                                14.0f * s, activeNow ? pal.accent : pal.textTertiary);
            const bool caretOn = activeNow && ((NowMs() / 480) % 2 == 0);
            const std::string shown = searchQuery_.empty()
                ? (activeNow ? std::string(caretOn ? "|" : "") : std::string("Search maps and authors"))
                : searchQuery_ + (caretOn ? "|" : "");
            const float textX = sRect.Min.x + 34.0f * s;
            dl->PushClipRect(ImVec2(textX, sRect.Min.y), ImVec2(sRect.Max.x - clearW - 6.0f * s, sRect.Max.y), true);
            dl->AddText(ImVec2(textX, sRect.Min.y + (h - ImGui::GetFontSize()) * 0.5f),
                        searchQuery_.empty() && !activeNow ? pal.textTertiary : pal.textPrimary, shown.c_str());
            dl->PopClipRect();
            bool clearClicked = false;
            if (hasClear) {
                const ImVec2 cMin(sRect.Max.x - clearW, sRect.Min.y + 4.0f * s);
                ImGui::SetCursorScreenPos(cMin);
                if (ImGui::InvisibleButton("##clearSearch", ImVec2(clearW - 4.0f * s, h - 8.0f * s))) {
                    searchQuery_.clear();
                    catalogPage_ = 0;
                    catalogSelected_ = 0;
                    scrollToSelected_ = true;
                    clearClicked = true;
                }
                const ImVec2 cMax = ImGui::GetItemRectMax();
                if (ImGui::IsItemHovered()) dl->AddRectFilled(cMin, cMax, pal.surfaceHover, 7.0f * s);
                icons::DrawCentered(dl, icons::Icon::Close, ImVec2((cMin.x + cMax.x) * 0.5f, (cMin.y + cMax.y) * 0.5f),
                                    12.0f * s, pal.textSecondary);
            }
            if (activeNow && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !searchHovered && !clearClicked) {
                SetSearchActive(false);
            }
            ImGui::PopFont();
            ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h + 14.0f * s));
        }

        // Shared bottom area: message bars, then key hints and the main action.
        const float footerH = 34.0f * s;
        const float barH = 34.0f * s;
        const float rowH = 82.0f * s;
        const auto drawBars = [&](const std::vector<MessageBar>& bars) -> int {
            int clicked = -1;
            for (int i = 0; i < static_cast<int>(bars.size()); ++i) {
                const MessageBar& bar = bars[static_cast<std::size_t>(i)];
                const ImVec2 p = ImGui::GetCursorScreenPos();
                const ImVec2 max(rightX, p.y + barH);
                dl->AddRectFilled(p, max, bar.fill, 8.0f * s);
                dl->AddRect(p, max, bar.border, 8.0f * s);
                dl->AddRectFilled(p, ImVec2(p.x + 3.0f * s, max.y), bar.tone, 8.0f * s, ImDrawFlags_RoundCornersLeft);
                ImGui::PushFont(fontRegular_, 12.5f);
                float textRight = max.x - 12.0f * s;
                if (!bar.action.empty()) {
                    ImGui::PushFont(fontSemiBold_, 12.5f);
                    const float bw = ImGui::CalcTextSize(bar.action.c_str()).x + 24.0f * s;
                    ImGui::SetCursorScreenPos(ImVec2(max.x - bw - 4.0f * s, p.y + 4.0f * s));
                    ImGui::PushID(i);
                    if (ToneButton(bar.action.c_str(), ImVec2(bw, barH - 8.0f * s), ButtonTone::Primary, s)) clicked = i;
                    ImGui::PopID();
                    ImGui::PopFont();
                    textRight = max.x - bw - 14.0f * s;
                }
                const std::string text = FitText(bar.text, textRight - (p.x + 14.0f * s));
                dl->AddText(ImVec2(p.x + 14.0f * s, p.y + (barH - ImGui::GetFontSize()) * 0.5f), bar.tone, text.c_str());
                ImGui::PopFont();
                ImGui::SetCursorScreenPos(ImVec2(p.x, max.y + 8.0f * s));
            }
            return clicked;
        };
        const auto drawHints = [&](const std::vector<std::pair<const char*, const char*>>& hints) {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::PushFont(fontRegular_, 12.0f);
            const float keyH = 22.0f * s;
            float x = p.x;
            const float y = p.y + (footerH - keyH) * 0.5f;
            for (const auto& [key, action] : hints) {
                x += DrawKeycap(dl, ImVec2(x, y), keyH, key, s) + 7.0f * s;
                dl->AddText(ImVec2(x, p.y + (footerH - ImGui::GetFontSize()) * 0.5f), pal.textTertiary, action);
                x += ImGui::CalcTextSize(action).x + 18.0f * s;
            }
            ImGui::PopFont();
            // ImGui needs a real item where the cursor was moved to.
            ImGui::SetCursorScreenPos(p);
            ImGui::Dummy(ImVec2(1.0f, footerH));
        };
        const auto beginList = [&](const char* id, float height) {
            ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::ToVec4(pal.surfaceInset));
            ImGui::PushStyleColor(ImGuiCol_Border, theme::ToVec4(pal.borderSubtle));
            ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 10.0f * s);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f * s, 8.0f * s));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f * s, 6.0f * s));
            ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 8.0f * s);
            ImGui::BeginChild(id, ImVec2(rightX - leftX, height), ImGuiChildFlags_Borders);
        };
        const auto endList = [&] {
            ImGui::EndChild();
            ImGui::PopStyleVar(4);
            ImGui::PopStyleColor(2);
        };
        const auto emptyState = [&](const char* title, const char* body) {
            const ImVec2 avail = ImGui::GetContentRegionAvail();
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            ImDrawList* ldl = ImGui::GetWindowDrawList();
            const ImVec2 center(origin.x + avail.x * 0.5f, origin.y + std::max(70.0f * s, avail.y * 0.36f));
            ldl->AddCircleFilled(center, 26.0f * s, pal.surfaceRaised);
            icons::DrawCentered(ldl, icons::Icon::Workshop, center, 22.0f * s, pal.textTertiary);
            ImGui::PushFont(fontSemiBold_, 15.0f);
            const ImVec2 t = ImGui::CalcTextSize(title);
            ldl->AddText(ImVec2(center.x - t.x * 0.5f, center.y + 38.0f * s), pal.textPrimary, title);
            ImGui::PopFont();
            ImGui::PushFont(fontRegular_, 13.0f);
            const ImVec2 b = ImGui::CalcTextSize(body, nullptr, false, avail.x * 0.7f);
            ImGui::SetCursorScreenPos(ImVec2(center.x - b.x * 0.5f, center.y + 64.0f * s));
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + b.x + 1.0f);
            ImGui::TextColored(theme::ToVec4(pal.textSecondary), "%s", body);
            ImGui::PopTextWrapPos();
            ImGui::PopFont();
        };

        if (activeTab_ == Tab::Play) {
            const std::vector<int> visible = FilteredSlotIndices();
            if (!visible.empty() && std::find(visible.begin(), visible.end(), selectedIndex_) == visible.end()) {
                selectedIndex_ = visible.front();
            }

            std::vector<MessageBar> bars;
            if (!statusBanner_.empty()) {
                MessageBar bar{statusBanner_, pal.info, pal.infoSubtle, pal.infoBorder, {}};
                if (pollState_ == backend::WorkshopLaunchPollState::Launched) {
                    bar.tone = pal.success; bar.fill = pal.successSubtle; bar.border = pal.successBorder;
                } else if (pollState_ == backend::WorkshopLaunchPollState::BridgeUnavailable) {
                    bar.tone = pal.warning; bar.fill = pal.warningSubtle; bar.border = pal.warningBorder;
                }
                bars.push_back(std::move(bar));
            }
            if (!pendingInstalls_.empty()) {
                bars.push_back({std::to_string(pendingInstalls_.size()) +
                                    (pendingInstalls_.size() == 1 ? " map installs" : " maps install") +
                                    " when Rocket League closes.",
                                pal.accent, pal.accentSubtle, pal.accentBorder, {}});
            }
            const float reserve = static_cast<float>(bars.size()) * (barH + 8.0f * s) + footerH + 6.0f * s;
            const float listHeight = std::max(140.0f * s, ImGui::GetContentRegionAvail().y - reserve);

            beginList("##slotsList", listHeight);
            if (slots_.empty()) {
                emptyState("No maps installed yet",
                           "Open Get maps to install one now, or install maps in RocketSwap while "
                           "Rocket League is closed.");
            } else if (visible.empty()) {
                emptyState("No installed maps match", "Try another search.");
            } else {
                ImDrawList* ldl = ImGui::GetWindowDrawList();
                for (int slotIdx : visible) {
                    const auto& slot = slots_[static_cast<std::size_t>(slotIdx)];
                    // The selection only shows once the keyboard or a controller is used.
                    const bool selected = keyboardNav_ && slotIdx == selectedIndex_;
                    const bool freeplayOk = backend::workshop::FreeplaySupportedArena(slot.arenaFile);

                    ImGui::PushID(slotIdx);
                    const ImVec2 pos = ImGui::GetCursorScreenPos();
                    const float availW = ImGui::GetContentRegionAvail().x;
                    ImGui::InvisibleButton("##row", ImVec2(availW, rowH));
                    if (slotIdx == selectedIndex_ && scrollToSelected_) {
                        ImGui::SetScrollHereY(0.5f);
                        scrollToSelected_ = false;
                    }
                    const bool hovered = ImGui::IsItemHovered();
                    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                        selectedIndex_ = slotIdx;
                        keyboardNav_ = false;
                        LaunchSelected();
                    }

                    const ImVec2 rMax(pos.x + availW, pos.y + rowH);
                    ldl->AddRectFilled(pos, rMax, selected ? pal.accentSubtle : (hovered ? pal.surfaceHover : pal.surface),
                                       9.0f * s);
                    ldl->AddRect(pos, rMax, selected ? pal.accentBorder : pal.borderSubtle, 9.0f * s, selected ? 1.5f : 1.0f);

                    const float inset = 8.0f * s;
                    const float thumbH = rowH - inset * 2.0f;
                    const ImVec2 tMin(pos.x + inset, pos.y + inset);
                    const ImVec2 tMax(tMin.x + std::round(thumbH * 16.0f / 9.0f), tMin.y + thumbH);
                    DrawThumb(ldl, ResolveThumbnail(slot.thumbnailPath), tMin, tMax, 6.0f * s);

                    // Right side: the Play pill, or why this slot cannot play.
                    ImGui::PushFont(fontSemiBold_, 13.0f);
                    const char* action = freeplayOk ? "Play" : "Labs mode only";
                    const float pillW = ImGui::CalcTextSize(action).x + (freeplayOk ? 40.0f : 24.0f) * s;
                    const float pillH = 32.0f * s;
                    const ImVec2 pMin(rMax.x - inset - 6.0f * s - pillW, pos.y + (rowH - pillH) * 0.5f);
                    const ImVec2 pMax(pMin.x + pillW, pMin.y + pillH);
                    if (freeplayOk) {
                        const bool hot = selected || hovered;
                        ldl->AddRectFilled(pMin, pMax, hot ? pal.accent : pal.surfaceRaised, 8.0f * s);
                        if (!hot) ldl->AddRect(pMin, pMax, pal.border, 8.0f * s);
                        const ImU32 fg = hot ? pal.onAccent : pal.textSecondary;
                        const float iconX = pMin.x + 16.0f * s;
                        const float cy = (pMin.y + pMax.y) * 0.5f;
                        ldl->AddTriangleFilled(ImVec2(iconX - 4.0f * s, cy - 6.0f * s), ImVec2(iconX - 4.0f * s, cy + 6.0f * s),
                                               ImVec2(iconX + 6.0f * s, cy), fg);
                        ldl->AddText(ImVec2(iconX + 12.0f * s, cy - ImGui::GetFontSize() * 0.5f), fg, action);
                    } else {
                        ldl->AddRectFilled(pMin, pMax, pal.warningSubtle, 8.0f * s);
                        ldl->AddRect(pMin, pMax, pal.warningBorder, 8.0f * s);
                        ldl->AddText(ImVec2(pMin.x + 12.0f * s, (pMin.y + pMax.y) * 0.5f - ImGui::GetFontSize() * 0.5f),
                                     pal.warning, action);
                    }
                    ImGui::PopFont();

                    const float textX = tMax.x + 14.0f * s;
                    const float textW = pMin.x - 14.0f * s - textX;
                    ImGui::PushFont(fontSemiBold_, 15.0f);
                    ldl->AddText(ImVec2(textX, pos.y + 12.0f * s), pal.textPrimary, FitText(slot.mapName, textW).c_str());
                    ImGui::PopFont();
                    ImGui::PushFont(fontRegular_, 12.5f);
                    const std::string by = slot.author.empty() ? "Community map" : "by " + slot.author;
                    ldl->AddText(ImVec2(textX, pos.y + 34.0f * s), pal.textSecondary, FitText(by, textW).c_str());
                    const std::string where = freeplayOk ? "Freeplay  \xC2\xB7  " + slot.arenaLabel
                                                         : slot.arenaLabel + "  \xC2\xB7  reinstall into a Freeplay arena";
                    ldl->AddText(ImVec2(textX, pos.y + 54.0f * s), freeplayOk ? pal.textTertiary : pal.warning,
                                 FitText(where, textW).c_str());
                    ImGui::PopFont();
                    ImGui::PopID();
                }
            }
            endList();

            ImGui::SetCursorScreenPos(ImVec2(leftX, ImGui::GetCursorScreenPos().y + 2.0f * s));
            drawBars(bars);

            const ImVec2 footer = ImGui::GetCursorScreenPos();
            drawHints({{"Up / Down", "Select"}, {"Enter", "Play"}, {"Left / Right", "Get maps"}, {"Esc", "Close"}});
            const bool hasSelection = selectedIndex_ >= 0 && selectedIndex_ < static_cast<int>(slots_.size());
            const bool canLaunch = hasSelection && backend::workshop::FreeplaySupportedArena(
                                                       slots_[static_cast<std::size_t>(selectedIndex_)].arenaFile);
            ImGui::PushFont(fontSemiBold_, 13.5f);
            const float btnW = 170.0f * s;
            ImGui::SetCursorScreenPos(ImVec2(rightX - btnW, footer.y));
            if (ToneButton("Play in Freeplay", ImVec2(btnW, footerH), ButtonTone::Primary, s, !canLaunch)) {
                LaunchSelected();
            }
            ImGui::PopFont();
        } else {
            // --- Get maps tab --------------------------------------------------
            const std::vector<int> filtered = FilteredCatalogIndices();
            const int totalPages = std::max(1, (static_cast<int>(filtered.size()) + kCatalogPageSize - 1) / kCatalogPageSize);
            catalogPage_ = std::clamp(catalogPage_, 0, totalPages - 1);
            if (!filtered.empty()) {
                catalogSelected_ = std::clamp(catalogSelected_, 0, static_cast<int>(filtered.size()) - 1);
                if (catalogSelected_ / kCatalogPageSize != catalogPage_) catalogSelected_ = catalogPage_ * kCatalogPageSize;
            }

            // Filter chips and the pager.
            {
                const ImVec2 p = ImGui::GetCursorScreenPos();
                const float chipH = 28.0f * s;
                ImGui::PushFont(fontRegular_, 12.5f);
                static constexpr const char* kFilterLabels[] = {"All", "Rings", "Dribble", "Aerial",
                                                                "Parkour", "Training", "Co-op"};
                float x = p.x;
                for (int fi = 0; fi < static_cast<int>(std::size(kFilterLabels)); ++fi) {
                    const char* label = kFilterLabels[fi];
                    const bool active = LowerAscii(downloadFilter_) == LowerAscii(label);
                    const float w = ImGui::CalcTextSize(label).x + 22.0f * s;
                    ImGui::SetCursorScreenPos(ImVec2(x, p.y));
                    ImGui::PushID(fi);
                    if (ImGui::InvisibleButton("##chip", ImVec2(w, chipH))) {
                        downloadFilter_ = label;
                        catalogPage_ = 0;
                        catalogSelected_ = 0;
                    }
                    const bool hovered = ImGui::IsItemHovered();
                    ImGui::PopID();
                    const ImVec2 max(x + w, p.y + chipH);
                    dl->AddRectFilled(ImVec2(x, p.y), max,
                                      active ? pal.accentSubtle : (hovered ? pal.surfaceHover : pal.surface), chipH * 0.5f);
                    dl->AddRect(ImVec2(x, p.y), max, active ? pal.accentBorder : pal.borderSubtle, chipH * 0.5f);
                    const ImVec2 t = ImGui::CalcTextSize(label);
                    dl->AddText(ImVec2(x + (w - t.x) * 0.5f, p.y + (chipH - t.y) * 0.5f),
                                active ? pal.accent : pal.textSecondary, label);
                    x += w + 6.0f * s;
                }

                char pageBuf[32];
                std::snprintf(pageBuf, sizeof(pageBuf), "%d / %d", catalogPage_ + 1, totalPages);
                const float navW = chipH;
                const float pageTextW = ImGui::CalcTextSize(pageBuf).x + 14.0f * s;
                float nx = rightX - (navW * 2.0f + pageTextW);
                if (nx > x + 8.0f * s) {
                    ImGui::SetCursorScreenPos(ImVec2(nx, p.y));
                    if (ToneButton("<##dlPrev", ImVec2(navW, chipH), ButtonTone::Neutral, s, catalogPage_ <= 0)) {
                        --catalogPage_;
                        catalogSelected_ = catalogPage_ * kCatalogPageSize;
                    }
                    nx += navW;
                    const ImVec2 t = ImGui::CalcTextSize(pageBuf);
                    dl->AddText(ImVec2(nx + (pageTextW - t.x) * 0.5f, p.y + (chipH - t.y) * 0.5f), pal.textSecondary, pageBuf);
                    nx += pageTextW;
                    ImGui::SetCursorScreenPos(ImVec2(nx, p.y));
                    if (ToneButton(">##dlNext", ImVec2(navW, chipH), ButtonTone::Neutral, s, catalogPage_ + 1 >= totalPages)) {
                        ++catalogPage_;
                        catalogSelected_ = catalogPage_ * kCatalogPageSize;
                    }
                }
                ImGui::PopFont();
                ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + chipH + 12.0f * s));
            }

            std::string activeId, activeName, lastLiveId, resultMsg;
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
            float activeSizeMb = 0.0f;
            if (busy && catalog_) {
                for (const auto& map : catalog_->All()) {
                    if (map.id == activeId) { activeSizeMb = map.sizeMb; break; }
                }
            }
            const float activeProgress = busy ? ui::workshopfmt::InstallProgress(opStatus, activeSizeMb) : 0.0f;

            const backend::InstalledWorkshopSlot* readyToPlaySlot = nullptr;
            if (!busy && !lastLiveId.empty()) {
                for (const auto& slot : slots_) {
                    if (slot.mapId == lastLiveId && backend::workshop::FreeplaySupportedArena(slot.arenaFile)) {
                        readyToPlaySlot = &slot;
                        break;
                    }
                }
            }

            std::vector<MessageBar> bars;
            if (busy) {
                std::string text = "Installing " + activeName;
                if (activeProgress >= 0.0f) {
                    text += "  \xC2\xB7  " + std::to_string(static_cast<int>(std::lround(activeProgress * 100.0f))) + "%";
                }
                if (!opStatus.empty()) text += "  \xC2\xB7  " + opStatus;
                bars.push_back({text, pal.info, pal.infoSubtle, pal.infoBorder, {}});
            } else if (!resultMsg.empty()) {
                MessageBar bar{resultMsg, pal.success, pal.successSubtle, pal.successBorder, {}};
                if (!resultOk) { bar.tone = pal.warning; bar.fill = pal.warningSubtle; bar.border = pal.warningBorder; }
                if (readyToPlaySlot != nullptr) bar.action = "Play now";
                bars.push_back(std::move(bar));
            }
            if (!pendingInstalls_.empty()) {
                std::string names;
                for (std::size_t qi = 0; qi < pendingInstalls_.size(); ++qi) {
                    if (qi > 0) names += ", ";
                    names += pendingInstalls_[qi].mapName;
                }
                bars.push_back({"Installs when Rocket League closes: " + names, pal.accent, pal.accentSubtle,
                                pal.accentBorder, {}});
            }
            const float reserve = static_cast<float>(bars.size()) * (barH + 8.0f * s) + footerH + 6.0f * s;
            const float listHeight = std::max(140.0f * s, ImGui::GetContentRegionAvail().y - reserve);

            beginList("##catalogDownloadList", listHeight);
            if (!catalog_) {
                emptyState("Loading maps...", "The Workshop list is still loading.");
            } else if (filtered.empty()) {
                emptyState("No maps match", "Try another filter or search.");
            } else {
                const auto& allMaps = catalog_->All();
                const int startIdx = catalogPage_ * kCatalogPageSize;
                const int endIdx = std::min(static_cast<int>(filtered.size()), startIdx + kCatalogPageSize);
                ImDrawList* ldl = ImGui::GetWindowDrawList();

                for (int fi = startIdx; fi < endIdx; ++fi) {
                    const int mapIdx = filtered[static_cast<std::size_t>(fi)];
                    const auto& map = allMaps[static_cast<std::size_t>(mapIdx)];
                    const auto installedIt = std::find_if(slots_.begin(), slots_.end(),
                                                          [&](const auto& slot) { return slot.mapId == map.id; });
                    const auto pendingIt = std::find_if(pendingInstalls_.begin(), pendingInstalls_.end(),
                                                        [&](const auto& item) { return item.mapId == map.id; });
                    const bool isInstalled = installedIt != slots_.end();
                    const bool isPending = pendingIt != pendingInstalls_.end();
                    const bool isThisDownloading = busy && activeId == map.id;
                    const bool selected = keyboardNav_ && fi == catalogSelected_;

                    ImGui::PushID(mapIdx);
                    const ImVec2 pos = ImGui::GetCursorScreenPos();
                    const float availW = ImGui::GetContentRegionAvail().x;
                    const ImVec2 rMax(pos.x + availW, pos.y + rowH);
                    const float inset = 8.0f * s;
                    const float btnW = 150.0f * s;
                    const float btnH = 32.0f * s;
                    const ImVec2 bMin(rMax.x - inset - 6.0f * s - btnW, pos.y + (rowH - btnH) * 0.5f);

                    // The row selects; the button acts. They do not overlap.
                    ImGui::InvisibleButton("##row", ImVec2(bMin.x - pos.x - 6.0f * s, rowH));
                    const bool hovered = ImGui::IsItemHovered();
                    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                        catalogSelected_ = fi;
                        keyboardNav_ = false;
                    }
                    if (fi == catalogSelected_ && scrollToSelected_) {
                        ImGui::SetScrollHereY(0.5f);
                        scrollToSelected_ = false;
                    }

                    ldl->AddRectFilled(pos, rMax, selected ? pal.surfaceHover : (hovered ? pal.surfaceHover : pal.surface),
                                       9.0f * s);
                    ldl->AddRect(pos, rMax, (selected || isThisDownloading) ? pal.accentBorder : pal.borderSubtle, 9.0f * s, (selected || isThisDownloading) ? 1.5f : 1.0f);

                    const float thumbH = rowH - inset * 2.0f;
                    const ImVec2 tMin(pos.x + inset, pos.y + inset);
                    const ImVec2 tMax(tMin.x + std::round(thumbH * 16.0f / 9.0f), tMin.y + thumbH);
                    DrawThumb(ldl, ResolveThumbnail(map.thumbnailPath), tMin, tMax, 6.0f * s);

                    const float textX = tMax.x + 14.0f * s;
                    const float textW = bMin.x - 14.0f * s - textX;
                    ImGui::PushFont(fontSemiBold_, 15.0f);
                    ldl->AddText(ImVec2(textX, pos.y + 12.0f * s), pal.textPrimary, FitText(map.name, textW).c_str());
                    ImGui::PopFont();
                    ImGui::PushFont(fontRegular_, 12.5f);
                    const std::string by = map.author.empty() ? "Community map" : "by " + map.author;
                    ldl->AddText(ImVec2(textX, pos.y + 34.0f * s), pal.textSecondary, FitText(by, textW).c_str());

                    const float statsY = pos.y + 56.0f * s;
                    if (isThisDownloading) {
                        const float barW = std::max(60.0f * s, textW);
                        DrawProgress(ldl, ImVec2(textX, statsY + 4.0f * s), ImVec2(textX + barW, statsY + 9.0f * s),
                                     activeProgress);
                    } else {
                        float sx = textX;
                        const float lineH = ImGui::GetFontSize();
                        if (map.rating > 0.0f) {
                            icons::DrawCentered(ldl, icons::Icon::Star, ImVec2(sx + 6.0f * s, statsY + lineH * 0.5f),
                                                12.0f * s, theme::Hex(0xF5C451));
                            char rating[16];
                            std::snprintf(rating, sizeof(rating), "%.1f", map.rating);
                            ldl->AddText(ImVec2(sx + 15.0f * s, statsY), pal.textTertiary, rating);
                            sx += 15.0f * s + ImGui::CalcTextSize(rating).x + 12.0f * s;
                        }
                        std::string stats;
                        if (map.subscribers > 0) stats = ui::workshopfmt::CompactCount(map.subscribers) + " downloads";
                        const std::string size = ui::workshopfmt::Size(map.sizeMb);
                        if (!size.empty()) stats += (stats.empty() ? "" : "  \xC2\xB7  ") + size;
                        if (stats.empty()) stats = "Map #" + map.id;
                        ldl->AddText(ImVec2(sx, statsY), pal.textTertiary,
                                     FitText(stats, textX + textW - sx).c_str());
                    }
                    ImGui::PopFont();

                    ImGui::SetCursorScreenPos(bMin);
                    ImGui::PushFont(fontSemiBold_, 13.0f);
                    if (isInstalled) {
                        if (ToneButton(("Play  \xC2\xB7  " + FitText(installedIt->arenaLabel, btnW - 70.0f * s)).c_str(),
                                       ImVec2(btnW, btnH), ButtonTone::Success, s)) {
                            catalogSelected_ = fi;
                            ActivateCatalogMap(mapIdx);
                        }
                    } else if (isPending) {
                        ToneButton("Queued", ImVec2(btnW, btnH), ButtonTone::Accent, s, true);
                    } else if (isThisDownloading) {
                        const std::string label = activeProgress >= 0.0f
                            ? "Installing " + std::to_string(static_cast<int>(std::lround(activeProgress * 100.0f))) + "%"
                            : std::string("Installing...");
                        ToneButton(label.c_str(), ImVec2(btnW, btnH), ButtonTone::Accent, s, true);
                    } else if (ToneButton("Download", ImVec2(btnW, btnH),
                                          selected ? ButtonTone::Primary : ButtonTone::Neutral, s, busy)) {
                        catalogSelected_ = fi;
                        ActivateCatalogMap(mapIdx);
                    }
                    ImGui::PopFont();

                    ImGui::SetCursorScreenPos(ImVec2(pos.x, rMax.y + 6.0f * s));
                    ImGui::Dummy(ImVec2(availW, 0.0f));
                    ImGui::PopID();
                }
            }
            endList();

            ImGui::SetCursorScreenPos(ImVec2(leftX, ImGui::GetCursorScreenPos().y + 2.0f * s));
            if (drawBars(bars) >= 0 && readyToPlaySlot != nullptr) {
                LaunchSlot(*readyToPlaySlot);
                activeTab_ = Tab::Play;
            }

            const ImVec2 footer = ImGui::GetCursorScreenPos();
            drawHints({{"Up / Down", "Select"}, {"Enter", "Download or play"}, {"Left / Right", "Installed"},
                       {"Esc", "Close"}});
            ImGui::PushFont(fontRegular_, 12.0f);
            const char* note = "Goes into a free Freeplay arena";
            const ImVec2 t = ImGui::CalcTextSize(note);
            dl->AddText(ImVec2(rightX - t.x, footer.y + (footerH - t.y) * 0.5f), pal.textTertiary, note);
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
