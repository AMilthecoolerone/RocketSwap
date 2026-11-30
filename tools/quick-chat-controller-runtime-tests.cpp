#include <windows.h>
#include <atomic>
#include <chrono>
#include <thread>
#include <stdexcept>
#include <iostream>
#define private public
#include "backend/QuickChat.h"
#undef private
// Consume the production header under a different symbol so this worker test
// can count hardware requests without touching a real controller or driver.
#define ControllerButtons OriginalControllerButtons
#include "backend/ControllerInput.h"
#undef ControllerButtons
namespace {
std::atomic<unsigned> hardwareReads{}, iterations{};
HWND WINAPI NoForegroundWindow() { return nullptr; }
BOOL WINAPI PumpFixture(LPMSG, HWND, UINT, UINT, UINT) { ++iterations; return FALSE; }
HHOOK WINAPI NoKeyboardHook(int, HOOKPROC, HINSTANCE, DWORD) { return nullptr; }
UINT WINAPI NoInput(UINT, LPINPUT, int) { throw std::runtime_error("Fixture attempted real input"); }
void require(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
}
namespace rs::backend {
std::vector<int> ControllerButtonsForBindings(const std::vector<int>&) {
    ++hardwareReads; return {};
}
std::vector<int> ControllerButtons(bool* connected = nullptr) {
    ++hardwareReads; if (connected) *connected = false; return {};
}
}
#define GetForegroundWindow NoForegroundWindow
#define PeekMessageW PumpFixture
#define SetWindowsHookExW NoKeyboardHook
#define SendInput NoInput
#include "backend/QuickChat.cpp"
#undef GetForegroundWindow
#undef PeekMessageW
#undef SetWindowsHookExW
#undef SendInput
namespace rs::ui { void Log(LogLevel, const std::string&, const std::string&) {} }

int main() {
    using namespace rs::backend::quickchat;
    try {
        for (int scenario = 0; scenario != 3; ++scenario) {
            Config config;
            config.enabled = scenario != 0;
            Message message; message.text = "fixture"; message.controller = scenario == 1 ? 0 : 64;
            config.messages.push_back(message);
            { std::lock_guard lock(configMutex); current = config; loaded = true; }
            hardwareReads = 0; iterations = 0;
            {
                Runtime::Impl runtime;
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
                while (iterations < 8 && std::chrono::steady_clock::now() < deadline)
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                runtime.thread.request_stop(); runtime.thread.join();
            }
            require(iterations >= 8, "Worker did not run enough fixture iterations");
            if (hardwareReads) {
                std::cerr << "Unexpected controller reads: " << hardwareReads << ", scenario " << scenario << '\n';
                throw std::runtime_error("Disabled, keyboard-only or unfocused Quick Chats polled controllers");
            }
        }
        std::cout << "PASS: real Quick Chats worker makes zero controller requests when disabled, keyboard-only or outside the foreground game. No real devices, hooks, input or user settings used.\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
