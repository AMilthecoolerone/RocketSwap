#include <windows.h>
#include <iostream>
#include <cassert>
#define private public
#include "backend/QuickChat.h"
#undef private
std::vector<INPUT> delivered;
UINT TestSendInput(UINT count, LPINPUT input, int) {
    delivered.insert(delivered.end(), input, input + count);
    return count;
}
HHOOK WINAPI TestKeyboardHook(int, HOOKPROC, HINSTANCE, DWORD) { return nullptr; }
HWND WINAPI TestForegroundWindow() { return nullptr; }
SHORT WINAPI TestKeyState(int) { return 0; }
#define SendInput TestSendInput
#define SetWindowsHookExW TestKeyboardHook
#define GetForegroundWindow TestForegroundWindow
#define GetAsyncKeyState TestKeyState
#include "backend/QuickChat.cpp"
#undef SendInput
#undef SetWindowsHookExW
#undef GetForegroundWindow
#undef GetAsyncKeyState
namespace rs::ui {
void Log(LogLevel, const std::string &, const std::string &) {}
} // namespace rs::ui
using namespace rs::backend::quickchat;
int main() {
    try {
        const auto root = std::filesystem::absolute("build/quick-chat-tests/settings");
        SetEnvironmentVariableW(L"LOCALAPPDATA", root.c_str());
        auto config = Load();
        assert(config.messages.size() == 4 && !config.enabled);
        std::string error;
        auto invalid = config;
        invalid.messages.push_back(invalid.messages[0]);
        assert(!Valid(invalid, error));
        invalid = config;
        invalid.messages[0].text = "one\ntwo";
        assert(!Valid(invalid, error));
        invalid = config;
        invalid.messages[0].text = std::string(121, 'x');
        assert(!Valid(invalid, error));
        invalid = config;
        invalid.messages[0].key = config.globalKey;
        assert(!Valid(invalid, error));
        config.globalKey=VK_OEM_1; // Virtual keys above 127 must survive JSON loading.
    config.messages[0].channel = 1;
        config.messages[0].controller = 1;
        config.messages[0].controllerModifier = 256;
        config.messages[0].modifiers = 1;
        assert(Save(config).first);
        loaded = false;
        auto restored = Load();
    assert(restored.openDelay==60 && restored.cooldown==250);
    assert(restored.globalKey==VK_OEM_1);
        assert(restored.messages[0].controller == 1 && restored.messages[0].controllerModifier == 256 &&
               restored.messages[0].channel == 1 && restored.messages[0].modifiers == 1);
        assert(TextInput("Hi! ").size() == 8);
        assert(TextInput("\xc3\xa9").size() == 2);
        const HWND window = reinterpret_cast<HWND>(1);
        // Record OS input requests in this translation unit; never send chats or focus user apps.
        Runtime::Impl runtime;
        runtime.thread.request_stop();
        runtime.thread.join();
        config.enabled = true;
        Message message;
        message.text = "Quick chat works!";
        message.channel = 1;
        runtime.Queue(message, config, window);
        assert(runtime.stage == 1);
        runtime.Tick(config, window); // openKey down
        assert(runtime.stage == 2);
        Sleep(30);
        runtime.Tick(config, window); // openKey up
        assert(runtime.stage == 3);
        Sleep(95);
        while (runtime.stage == 3) {
            runtime.Tick(config, window); // chunked typing
            Sleep(12);
        }
        assert(runtime.stage == 4);
        Sleep(35);
        runtime.Tick(config, window); // VK_RETURN down
        assert(runtime.stage == 5);
        Sleep(30);
        runtime.Tick(config, window); // VK_RETURN up
        assert(runtime.stage == 0);
        assert(delivered.front().ki.wVk == 'Y' && delivered.front().ki.wScan != 0);
        assert(delivered.back().ki.wVk == VK_RETURN && delivered.back().ki.wScan != 0 &&
               (delivered.back().ki.dwFlags & KEYEVENTF_KEYUP) != 0);
        // Verify hardware scan codes are populated on all VK events and text events were delivered.
        assert(delivered.size() >= 30);
        for (const auto &input : delivered)
            if (input.ki.wVk != 0)
                assert(input.ki.wScan != 0);
        auto sent = delivered.size();
        // Controller shortcut must still fire even if keyboard typing flag was set earlier.
        runtime.typing = true;
        runtime.typingAt = Clock::now();
        Sleep(300);
        runtime.Queue(message, config, window, true);
        assert(runtime.stage == 1);
        runtime.Cancel();
        runtime.typing = false;
        runtime.Queue(message, config, window);
        assert(!runtime.stage); // cooldown blocks repeated sends
        Sleep(370);
        runtime.Queue(message, config, window);
        assert(runtime.stage == 1);
        runtime.Tick(config, nullptr);
        assert(runtime.stage == 0);
        assert(delivered.size() == sent); // focus loss cancels
        Sleep(370);
        runtime.Queue(message, config, window);
        config.enabled = false;
        runtime.Tick(config, window);
        assert(!runtime.stage);
        std::cout
            << "PASS: saved keyboard/controller/channels, duplicate and invalid message rejection, staged "
               "hardware-scancode input + Enter, controller bypass of stale typing, cooldown, focus-loss cancellation, disable cancellation.\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
