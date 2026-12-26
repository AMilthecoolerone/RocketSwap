#include "app/GameFpsOverlay.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <vector>

#include <tlhelp32.h>

namespace rs::app {
namespace {

std::filesystem::path SettingsPath() {
    wchar_t local[MAX_PATH]{};
    return GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)
        ? std::filesystem::path(local) / L"RocketSwapRS" / L"performance-overlay.tsv"
        : std::filesystem::path();
}

bool FindGame(DWORD& processId, HWND& window) {
    processId = 0; window = nullptr;
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W entry{sizeof(entry)};
    if (Process32FirstW(snapshot, &entry)) do {
        if (_wcsicmp(entry.szExeFile, L"RocketLeague.exe") == 0) {
            processId = entry.th32ProcessID; break;
        }
    } while (Process32NextW(snapshot, &entry));
    CloseHandle(snapshot);
    if (!processId) return false;
    struct Search { DWORD pid; HWND hwnd; } search{processId, nullptr};
    EnumWindows([](HWND hwnd, LPARAM value) -> BOOL {
        auto* search = reinterpret_cast<Search*>(value); DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid == search->pid && IsWindowVisible(hwnd) && GetWindow(hwnd, GW_OWNER) == nullptr) {
            search->hwnd = hwnd; return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    window = search.hwnd;
    return window != nullptr;
}

}  // namespace

GameFpsOverlay& GameFpsOverlay::Instance() { static GameFpsOverlay value; return value; }

void GameFpsOverlay::Initialize(const std::filesystem::path& assets) {
    presentMon_ = assets / L"tools" / L"presentmon" / L"PresentMon.exe";
    Load();
}

void GameFpsOverlay::Load() {
    std::ifstream input(SettingsPath());
    int enabled = 0, fps = 1, ms = 1, corner = 1;
    if (input >> enabled >> fps >> ms >> corner) {
        enabled_ = enabled != 0; showFps_ = fps != 0; showFrameTime_ = ms != 0;
        corner_ = std::clamp(corner, 0, 3);
        float savedSize = 1.0f;
        if (input >> savedSize) size_ = std::clamp(savedSize, 0.5f, 3.0f);
    }
}

void GameFpsOverlay::Save() const {
    const auto path = SettingsPath(); if (path.empty()) return;
    std::error_code ec; std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream output(path, std::ios::trunc);
    output << enabled_ << '\t' << showFps_ << '\t' << showFrameTime_ << '\t' << corner_
           << '\t' << size_;
}

void GameFpsOverlay::SetEnabled(bool value) { enabled_ = value; Save(); if (!value) { StopCapture(); if (window_) ShowWindow(window_, SW_HIDE); } }
void GameFpsOverlay::SetShowFps(bool value) { showFps_ = value; if (!showFps_ && !showFrameTime_) showFrameTime_ = true; Save(); }
void GameFpsOverlay::SetShowFrameTime(bool value) { showFrameTime_ = value; if (!showFps_ && !showFrameTime_) showFps_ = true; Save(); }
void GameFpsOverlay::SetCorner(int value) { corner_ = std::clamp(value, 0, 3); Save(); }
void GameFpsOverlay::SetSize(float value) { size_ = std::clamp(value, 0.5f, 3.0f); Save(); }

void GameFpsOverlay::EnsureWindow() {
    if (window_) return;
    static const wchar_t* className = L"RocketSwapPerformanceOverlay";
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc{}; wc.lpfnWndProc = WindowProc; wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = className; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = CreateSolidBrush(RGB(1, 2, 3));
        registered = RegisterClassW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    }
    window_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW |
                                  WS_EX_NOACTIVATE | WS_EX_TOPMOST,
                              className, L"", WS_POPUP, 0, 0, 240, 48, nullptr, nullptr,
                              GetModuleHandleW(nullptr), this);
    if (window_) SetLayeredWindowAttributes(window_, RGB(1, 2, 3), 255, LWA_COLORKEY);
}

LRESULT CALLBACK GameFpsOverlay::WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* self = reinterpret_cast<GameFpsOverlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_NCHITTEST) return HTTRANSPARENT;
    if (message == WM_PAINT && self) {
        PAINTSTRUCT paint{}; HDC dc = BeginPaint(hwnd, &paint); RECT rect{}; GetClientRect(hwnd, &rect);
        HBRUSH key = CreateSolidBrush(RGB(1, 2, 3)); FillRect(dc, &rect, key); DeleteObject(key);
        std::wstring text;
        double ms = 0.0; bool fresh = false;
        { std::lock_guard lock(self->sampleMutex_); ms = self->frameTimeMs_;
          fresh = self->lastSample_.time_since_epoch().count() != 0 &&
                  std::chrono::steady_clock::now() - self->lastSample_ < std::chrono::seconds(3); }
        wchar_t buffer[96]{};
        const auto run = self->Comparison();
        if (run.slot && fresh && ms > 0.0) {
            std::swprintf(buffer, 96, L"%.0f FPS   %ls %ds", 1000.0 / ms,
                          run.elapsed < 0 ? L"Ready" : L"Test",
                          static_cast<int>(std::ceil(((run.elapsed < 0 ? 0.0 : 30000.0) - run.elapsed) / 1000.0)));
        } else if (fresh && ms > 0.0) {
            if (self->showFps_ && self->showFrameTime_) std::swprintf(buffer, 96, L"%.0f FPS  \u00B7  %.1f ms", 1000.0 / ms, ms);
            else if (self->showFps_) std::swprintf(buffer, 96, L"%.0f FPS", 1000.0 / ms);
            else std::swprintf(buffer, 96, L"%.1f ms", ms);
        } else std::swprintf(buffer, 96, L"FPS --  \u00B7  -- ms");
        text = buffer;
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(255, 255, 255));
        HFONT font = CreateFontW(-static_cast<int>(std::lround(22.0f * self->size_)), 0, 0, 0,
                                 FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                 DEFAULT_PITCH, L"Segoe UI");
        const HGDIOBJ old = SelectObject(dc, font); DrawTextW(dc, text.c_str(), -1, &rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, old); DeleteObject(font); EndPaint(hwnd, &paint); return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

void GameFpsOverlay::Tick() {
    const auto now = std::chrono::steady_clock::now();
    if (now < nextTick_) return; nextTick_ = now + std::chrono::milliseconds(100);
    if (!enabled_ && !Comparison().slot) {
        inGame_ = false;
        if (window_) ShowWindow(window_, SW_HIDE);
        StopCapture();
        return;
    }
    DWORD pid = 0; HWND game = nullptr;
    if (!FindGame(pid, game)) {
        inGame_ = false;
        if (window_) ShowWindow(window_, SW_HIDE);
        StopCapture(); return;
    }
    DWORD foregroundPid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &foregroundPid);
    inGame_ = foregroundPid == pid;
    if (foregroundPid != pid) {
        if (window_) ShowWindow(window_, SW_HIDE);
        return;
    }
    EnsureWindow();
    if (captureProcess_) {
        DWORD exitCode = STILL_ACTIVE;
        if (!GetExitCodeProcess(captureProcess_, &exitCode) || exitCode != STILL_ACTIVE)
            StopCapture();
    }
    if (capturedProcessId_ != pid || !captureProcess_) StartCapture(pid);
    UpdateWindow(game);
}

void GameFpsOverlay::UpdateWindow(HWND gameWindow) {
    if (!window_) return;
    HMONITOR monitor = MonitorFromWindow(gameWindow, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)}; GetMonitorInfoW(monitor, &info);
    const int width = static_cast<int>(std::lround(240.0f * size_));
    const int height = static_cast<int>(std::lround(48.0f * size_));
    const int inset = static_cast<int>(std::lround(18.0f * size_));
    const bool right = corner_ == 1 || corner_ == 3, bottom = corner_ >= 2;
    const int x = right ? info.rcMonitor.right - width - inset : info.rcMonitor.left + inset;
    const int y = bottom ? info.rcMonitor.bottom - height - inset : info.rcMonitor.top + inset;
    SetWindowPos(window_, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(window_, nullptr, FALSE);
}

void GameFpsOverlay::StartCapture(DWORD processId) {
    StopCapture(); capturedProcessId_ = processId;
    if (!std::filesystem::is_regular_file(presentMon_)) return;
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE}; HANDLE readPipe = nullptr, writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &security, 0)) return;
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
    std::wstring command = L"\"" + presentMon_.wstring() + L"\" -process_id " + std::to_wstring(processId) +
                           L" -output_stdout -no_top -terminate_on_proc_exit -exclude_dropped -stop_existing_session -session_name RocketSwapFps";
    STARTUPINFOW startup{sizeof(startup)}; startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE; startup.hStdOutput = writePipe; startup.hStdError = writePipe;
    PROCESS_INFORMATION process{}; std::vector<wchar_t> mutableCommand(command.begin(), command.end()); mutableCommand.push_back(0);
    if (!CreateProcessW(presentMon_.c_str(), mutableCommand.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                        nullptr, presentMon_.parent_path().c_str(), &startup, &process)) {
        CloseHandle(readPipe); CloseHandle(writePipe); capturedProcessId_ = 0; return;
    }
    CloseHandle(writePipe); CloseHandle(process.hThread); captureProcess_ = process.hProcess;
    stopping_ = false; reader_ = std::thread([this, readPipe] { ReadCapture(readPipe); CloseHandle(readPipe); });
}

void GameFpsOverlay::ReadCapture(HANDLE pipe) {
    std::string pending; char buffer[8192]; DWORD read = 0; int column = -1;
    while (!stopping_ && ReadFile(pipe, buffer, sizeof(buffer), &read, nullptr) && read) {
        pending.append(buffer, read); size_t end = 0;
        while ((end = pending.find('\n')) != std::string::npos) {
            std::string line = pending.substr(0, end); pending.erase(0, end + 1);
            std::vector<std::string> fields; std::stringstream stream(line); std::string field;
            while (std::getline(stream, field, ',')) fields.push_back(field);
            if (column < 0) {
                for (size_t i = 0; i < fields.size(); ++i)
                    if (fields[i].find("msBetweenPresents") != std::string::npos ||
                        fields[i].find("MsBetweenPresents") != std::string::npos) column = static_cast<int>(i);
            } else if (column < static_cast<int>(fields.size())) {
                try {
                    std::string value = fields[column];
                    value.erase(std::remove(value.begin(), value.end(), '\"'), value.end());
                    double sample = std::stod(value); if (sample > 0.0 && sample < 1000.0) {
                    std::lock_guard lock(sampleMutex_); frameTimeMs_ = frameTimeMs_ <= 0.0 ? sample : frameTimeMs_ * 0.78 + sample * 0.22;
                    if (inGame_) comparison_.Add(sample);
                    lastSample_ = std::chrono::steady_clock::now();
                }} catch (...) {}
            }
        }
    }
}

void GameFpsOverlay::StopCapture() {
    stopping_ = true;
    if (captureProcess_) { TerminateProcess(captureProcess_, 0); WaitForSingleObject(captureProcess_, 2000); CloseHandle(captureProcess_); captureProcess_ = nullptr; }
    if (reader_.joinable()) reader_.join(); capturedProcessId_ = 0;
}

void GameFpsOverlay::Shutdown() {
    StopCapture(); if (window_) { DestroyWindow(window_); window_ = nullptr; }
}

}  // namespace rs::app
