#pragma once

#include <atomic>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

#include <windows.h>
#include "app/FpsComparison.h"

namespace rs::app {

class GameFpsOverlay {
public:
    static GameFpsOverlay& Instance();

    void Initialize(const std::filesystem::path& assets);
    void Tick();
    void Shutdown();

    bool enabled() const { return enabled_; }
    bool showFps() const { return showFps_; }
    bool showFrameTime() const { return showFrameTime_; }
    int corner() const { return corner_; }
    float size() const { return size_; }
    void SetEnabled(bool value);
    void SetShowFps(bool value);
    void SetShowFrameTime(bool value);
    void SetCorner(int value);
    void SetSize(float value);
    FpsComparison Comparison() {
        std::lock_guard lock(sampleMutex_);
        return comparison_;
    }
    void Measure(int slot) {
        std::lock_guard lock(sampleMutex_);
        comparison_.Start(slot);
    }

private:
    GameFpsOverlay() = default;
    void Load();
    void Save() const;
    void EnsureWindow();
    void UpdateWindow(HWND gameWindow);
    void StartCapture(DWORD processId);
    void StopCapture();
    void ReadCapture(HANDLE pipe);
    static LRESULT CALLBACK WindowProc(HWND, UINT, WPARAM, LPARAM);

    std::filesystem::path presentMon_;
    HWND window_ = nullptr;
    HANDLE captureProcess_ = nullptr;
    std::thread reader_;
    std::atomic<bool> stopping_{false};
    DWORD capturedProcessId_ = 0;
    std::mutex sampleMutex_;
    FpsComparison comparison_;
    std::atomic<bool> inGame_{false};
    double frameTimeMs_ = 0.0;
    std::chrono::steady_clock::time_point lastSample_{};
    std::chrono::steady_clock::time_point nextTick_{};
    bool enabled_ = false;
    bool showFps_ = true;
    bool showFrameTime_ = true;
    int corner_ = 1; // 0 TL, 1 TR, 2 BL, 3 BR
    float size_ = 1.0f;
};

}  // namespace rs::app
