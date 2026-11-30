#include "backend/QuickChat.h"
#include "backend/ControllerInput.h"
#include "backend/QuickChatController.h"
#include "ui/ConsoleLog.h"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <array>
#include <chrono>
#include <algorithm>
namespace rs::backend::quickchat {
namespace {
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;
std::mutex configMutex;
Config current;
bool loaded = false;
std::filesystem::path Path() {
    wchar_t local[32768]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, 32768))
        throw std::runtime_error("Local settings are unavailable.");
    return std::filesystem::path(local) / L"RocketSwapRS" / L"quick-chat.json";
}
std::wstring Wide(const std::string &text) {
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), (int)text.size(), nullptr, 0);
    if (!n)
        return {};
    std::wstring out(n, 0);
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), (int)text.size(), out.data(), n);
    return out;
}
bool ControllerValid(int b) {
    return !b || (b >= 0x400 && b < 0x420) || b == 0x500 || b == 0x501 || b == 1 || b == 2 || b == 4 ||
           b == 8 || b == 16 || b == 32 || b == 64 || b == 128 || b == 256 || b == 512 || b == 4096 ||
           b == 8192 || b == 16384 || b == 32768;
}
HWND GameWindow() {
    HWND window = GetForegroundWindow();
    DWORD id = 0;
    GetWindowThreadProcessId(window, &id);
    static thread_local HWND cachedWindow = nullptr;
    static thread_local DWORD cachedId = 0;
    static thread_local bool cachedGame = false;
    if (window == cachedWindow && id == cachedId)
        return cachedGame ? window : nullptr;
    cachedWindow = window;
    cachedId = id;
    cachedGame = false;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id);
    if (!process)
        return nullptr;
    wchar_t path[32768]{};
    DWORD size = 32768;
    bool game = QueryFullProcessImageNameW(process, 0, path, &size) &&
                _wcsicmp(std::filesystem::path(path).filename().c_str(), L"RocketLeague.exe") == 0;
    CloseHandle(process);
    cachedGame = game;
    return game ? window : nullptr;
}
int Modifiers() {
    return ((GetAsyncKeyState(VK_CONTROL) & 0x8000) ? 1 : 0) |
           ((GetAsyncKeyState(VK_SHIFT) & 0x8000) ? 2 : 0) | ((GetAsyncKeyState(VK_MENU) & 0x8000) ? 4 : 0);
}
bool IsExtendedKey(int key, UINT vsc) {
    if ((vsc >> 8) == 0xE0 || (vsc >> 8) == 0xE1)
        return true;
    switch (key) {
    case VK_INSERT:
    case VK_DELETE:
    case VK_HOME:
    case VK_END:
    case VK_PRIOR:
    case VK_NEXT:
    case VK_LEFT:
    case VK_RIGHT:
    case VK_UP:
    case VK_DOWN:
    case VK_DIVIDE:
    case VK_NUMLOCK:
    case VK_RCONTROL:
    case VK_RMENU:
    case VK_LWIN:
    case VK_RWIN:
        return true;
    default:
        return false;
    }
}
INPUT Key(int key, bool up = false) {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = (WORD)key;
    const UINT vsc = MapVirtualKeyW((UINT)key, MAPVK_VK_TO_VSC_EX);
    input.ki.wScan = (WORD)(vsc & 0xFF);
    DWORD flags = up ? KEYEVENTF_KEYUP : 0;
    if (IsExtendedKey(key, vsc))
        flags |= KEYEVENTF_EXTENDEDKEY;
    input.ki.dwFlags = flags;
    input.ki.dwExtraInfo = 0x52535143;
    return input;
}
bool SendKeyEvent(int key, bool up) {
    INPUT input = Key(key, up);
    return SendInput(1, &input, sizeof(INPUT)) == 1;
}
void AppendUnicodeChar(std::vector<INPUT> &inputs, wchar_t c) {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wScan = c;
    input.ki.dwFlags = KEYEVENTF_UNICODE;
    input.ki.dwExtraInfo = 0x52535143;
    inputs.push_back(input);
    input.ki.dwFlags |= KEYEVENTF_KEYUP;
    inputs.push_back(input);
}
std::vector<INPUT> TextInputSlice(const std::wstring &slice, HKL layout, bool useVirtualKeys) {
    std::vector<INPUT> inputs;
    const bool capsLock = useVirtualKeys && ((GetKeyState(VK_CAPITAL) & 1) != 0);
    const bool physicalShift = useVirtualKeys && ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0);
    for (wchar_t c : slice) {
        if (useVirtualKeys && !physicalShift && c >= 32 && c < 127) {
            const SHORT mapped = VkKeyScanExW(c, layout);
            if (mapped != -1) {
                const int vk = LOBYTE(mapped);
                const int shiftState = HIBYTE(mapped);
                // Only use VK+scancode when no Ctrl/Alt/AltGr chord is required.
                if (vk > 0 && (shiftState & ~1) == 0) {
                    bool needShift = (shiftState & 1) != 0;
                    if ((c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z'))
                        needShift = needShift ^ capsLock;
                    if (needShift)
                        inputs.push_back(Key(VK_LSHIFT, false));
                    inputs.push_back(Key(vk, false));
                    inputs.push_back(Key(vk, true));
                    if (needShift)
                        inputs.push_back(Key(VK_LSHIFT, true));
                    continue;
                }
            }
        }
        AppendUnicodeChar(inputs, c);
    }
    return inputs;
}
std::vector<INPUT> TextInput(const std::string &text) {
    return TextInputSlice(Wide(text), GetKeyboardLayout(0), false);
}
} // namespace
bool Valid(const Config &c, std::string &error) {
    if (c.messages.size() > 24 || c.globalKey < 1 || c.globalKey > 254 || c.teamKey < 1 || c.teamKey > 254 ||
        c.openDelay < 30 || c.openDelay > 300 || c.cooldown < 250 || c.cooldown > 3000) {
        error = "Choose valid chat keys and timing, with up to 24 messages.";
        return false;
    }
    for (size_t i = 0; i < c.messages.size(); ++i) {
        const auto &m = c.messages[i];
        const auto text = Wide(m.text);
        if (m.channel < 0 || m.channel > 1 || m.key < 0 || m.key > 254 || m.modifiers < 0 ||
            m.modifiers > 7 || !ControllerValid(m.controller) || !ControllerValid(m.controllerModifier) ||
            (m.controller && m.controller == m.controllerModifier) || m.text.size() > 480 ||
            text.size() > 120 || (!m.text.empty() && text.empty()) ||
            std::any_of(text.begin(), text.end(), [](wchar_t ch) { return ch < 32 || ch == 127; })) {
            error = "Messages must be one line, up to 120 characters, with a valid bind.";
            return false;
        }
        if (!m.enabled)
            continue;
        if (m.key &&
            (m.key == VK_RETURN || m.key == VK_ESCAPE || m.key == c.globalKey || m.key == c.teamKey ||
             m.key == 'U' || m.key == VK_CONTROL || m.key == VK_SHIFT || m.key == VK_MENU)) {
            error = "Choose a shortcut other than Enter, Escape, or the chat-opening keys.";
            return false;
        }
        for (size_t j = 0; j < i; ++j) {
            const auto &n = c.messages[j];
            if (n.enabled && ((m.key && m.key == n.key && m.modifiers == n.modifiers) ||
                              (m.controller && m.controller == n.controller &&
                               m.controllerModifier == n.controllerModifier))) {
                error = "Two enabled messages cannot share the same bind.";
                return false;
            }
        }
    }
    return true;
}
Config Load() {
    std::lock_guard lock(configMutex);
    if (loaded)
        return current;
    loaded = true;
    current.messages = {{true, "Nice shot!", 0, VK_F5},
                        {true, "I got it!", 1, VK_F6},
                        {true, "Great pass!", 0, VK_F7},
                        {true, "Defending!", 1, VK_F8}};
    try {
        if (std::filesystem::file_size(Path()) > 64 * 1024)
            return current;
        std::ifstream in(Path());
        Json root;
        in >> root;
        if (!root.is_object() || !root.contains("messages") || !root["messages"].is_array() ||
            root["messages"].size() > 24)
            return current;
        Config c;
        c.enabled = root.value("enabled", false);
        c.globalKey = root.value("globalKey", int('T'));
        c.teamKey = root.value("teamKey", int('Y'));
        c.openDelay = 60;
        c.cooldown = 250;
        for (const auto &row : root.at("messages"))
            c.messages.push_back({row.value("enabled", true), row.value("text", ""), row.value("channel", 0),
                                  row.value("key", 0), row.value("modifiers", 0), row.value("controller", 0),
                                  row.value("controllerModifier", 0)});
        std::string error;
        if (Valid(c, error))
            current = c;
    } catch (...) {
    }
    return current;
}
std::pair<bool, std::string> Save(const Config &c) {
    std::string error;
    if (!Valid(c, error))
        return {false, error};
    std::lock_guard lock(configMutex);
    try {
        Json root = {
            {"version", 2},    {"enabled", c.enabled}, {"globalKey", c.globalKey}, {"teamKey", c.teamKey},
            {"openDelay", 60}, {"cooldown", 250},      {"messages", Json::array()}};
        for (const auto &m : c.messages)
            root["messages"].push_back({{"enabled", m.enabled},
                                        {"text", m.text},
                                        {"channel", m.channel},
                                        {"key", m.key},
                                        {"modifiers", m.modifiers},
                                        {"controller", m.controller},
                                        {"controllerModifier", m.controllerModifier}});
        const auto path = Path(), temp = std::filesystem::path(path.wstring() + L".tmp");
        std::filesystem::create_directories(path.parent_path());
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out << root.dump(2);
        out.close();
        if (!out ||
            !MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("Quick chats could not be saved.");
        current = c;
        current.openDelay = 60;
        current.cooldown = 250;
        loaded = true;
        return {true, "Saved"};
    } catch (const std::exception &e) {
        return {false, e.what()};
    }
}
std::string KeyName(int key) {
    if (!key)
        return "Set key";
    UINT vsc = MapVirtualKeyW((UINT)key, MAPVK_VK_TO_VSC_EX);
    LONG lparam = static_cast<LONG>((vsc & 0xFF) << 16);
    if (IsExtendedKey(key, vsc))
        lparam |= (1 << 24);
    wchar_t text[80]{};
    GetKeyNameTextW(lparam, text, 80);
    int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    std::string result(n > 0 ? n : 1, 0);
    WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), (int)result.size(), nullptr, nullptr);
    if (!result.empty() && result.back() == 0)
        result.pop_back();
    return result.empty() ? "Key " + std::to_string(key) : result;
}
std::string ControllerName(int b) {
    if (!b)
        return "Set gamepad";
    switch (b) {
    case 1:
        return "D-pad up";
    case 2:
        return "D-pad down";
    case 4:
        return "D-pad left";
    case 8:
        return "D-pad right";
    case 16:
        return "Menu / Start";
    case 32:
        return "View / Back";
    case 64:
        return "Left stick";
    case 128:
        return "Right stick";
    case 256:
        return "Left bumper";
    case 512:
        return "Right bumper";
    case 4096:
        return "A / Cross";
    case 8192:
        return "B / Circle";
    case 16384:
        return "X / Square";
    case 32768:
        return "Y / Triangle";
    case 0x500:
        return "Left trigger";
    case 0x501:
        return "Right trigger";
    }
    return "Gamepad " + std::to_string(b - 0x400 + 1);
}
struct Runtime::Impl {
    static inline thread_local Impl *active = nullptr;
    std::jthread thread;
    std::array<bool, 256> down{}, swallowed{};
    ControllerShortcuts controllerShortcuts;
    bool typing = false;
    Clock::time_point typingAt{};
    HWND previousWindow = nullptr, target = nullptr;
    int stage = 0;
    int heldKey = 0;
    Message pending;
    std::wstring pendingWide;
    size_t textCursor = 0;
    Config sendConfig;
    Clock::time_point due{}, waitUntil{}, lastSend{};
    Impl() {
        Load();
        thread = std::jthread([this](std::stop_token stop) { Run(stop); });
    }
    ~Impl() {
        thread.request_stop();
        if (thread.joinable())
            thread.join();
    }
    void ReleaseHeldKey() {
        if (heldKey) {
            SendKeyEvent(heldKey, true);
            heldKey = 0;
        }
    }
    void Cancel() {
        ReleaseHeldKey();
        stage = 0;
        pendingWide.clear();
        textCursor = 0;
    }
    void Queue(const Message &m, const Config &c, HWND window, bool fromController = false) {
        auto now = Clock::now();
        if (typing && now - typingAt > std::chrono::seconds(12))
            typing = false;
        if (stage || (!fromController && typing) || m.text.find_first_not_of(" ") == std::string::npos ||
            now - lastSend < std::chrono::milliseconds(c.cooldown > 0 ? c.cooldown : 250))
            return;
        pending = m;
        pendingWide = Wide(m.text);
        if (pendingWide.empty())
            return;
        textCursor = 0;
        sendConfig = c;
        target = window;
        stage = 1;
        due = now;
        waitUntil = now + std::chrono::milliseconds(1500);
        lastSend = now;
    }
    static LRESULT CALLBACK Hook(int code, WPARAM message, LPARAM value) {
        auto *self = active;
        if (code < 0 || !self)
            return CallNextHookEx(nullptr, code, message, value);
        const auto &key = *(KBDLLHOOKSTRUCT *)value;
        if (key.flags & LLKHF_INJECTED)
            return CallNextHookEx(nullptr, code, message, value);
        if (key.vkCode > 254)
            return CallNextHookEx(nullptr, code, message, value);
        const bool up = message == WM_KEYUP || message == WM_SYSKEYUP;
        const auto vk = key.vkCode;
        bool repeated = self->down[vk];
        self->down[vk] = !up;
        if (up && self->swallowed[vk]) {
            self->swallowed[vk] = false;
            return 1;
        }
        if (!up && self->swallowed[vk])
            return 1;
        const auto window = GameWindow();
        Config c;
        {
            std::lock_guard lock(configMutex);
            c = current;
        }
        if (!window || !c.enabled)
            return CallNextHookEx(nullptr, code, message, value);
        if (!up && !repeated && !self->stage) {
            const auto now = Clock::now();
            if (self->typing && now - self->typingAt > std::chrono::seconds(12))
                self->typing = false;
            if (vk == VK_RETURN || vk == VK_ESCAPE) {
                self->typing = false;
            } else if (vk == (unsigned)c.globalKey || vk == (unsigned)c.teamKey || vk == 'U') {
                self->typing = true;
                self->typingAt = now;
            } else if (!self->typing) {
                const int mods = Modifiers();
                const Message *matched = nullptr;
                for (const auto &m : c.messages) {
                    if (m.enabled && m.key == (int)vk && m.modifiers == mods) {
                        matched = &m;
                        break;
                    }
                }
                // Allow KBM players holding Shift (Powerslide/Air Roll) to trigger
                // unmodified quick chats when no Shift+key bind exists for that key.
                if (!matched && mods == 2) {
                    for (const auto &m : c.messages) {
                        if (m.enabled && m.key == (int)vk && m.modifiers == 0) {
                            matched = &m;
                            break;
                        }
                    }
                }
                if (matched) {
                    self->Queue(*matched, c, window, false);
                    self->swallowed[vk] = true;
                    return 1;
                }
            } else if (vk != VK_SHIFT && vk != VK_LSHIFT && vk != VK_RSHIFT &&
                       vk != VK_CONTROL && vk != VK_LCONTROL && vk != VK_RCONTROL &&
                       vk != VK_MENU && vk != VK_LMENU && vk != VK_RMENU) {
                self->typingAt = now;
            }
        }
        return CallNextHookEx(nullptr, code, message, value);
    }
    void Tick(const Config &c, HWND window) {
        auto now = Clock::now();
        if (!stage)
            return;
        if (!c.enabled || window != target) {
            Cancel();
            return;
        }
        if (now < due)
            return;
        const int openKey = pending.channel ? sendConfig.teamKey : sendConfig.globalKey;
        if (stage == 1) {
            // Only wait for modifiers that interfere with opening chat (Ctrl/Alt, or Shift if bound).
            const int mods = Modifiers();
            const int blocking = (mods & (1 | 4)) | ((pending.modifiers & 2) ? (mods & 2) : 0);
            if (blocking) {
                if (now > waitUntil)
                    Cancel();
                return;
            }
            if (!SendKeyEvent(openKey, false)) {
                Fail();
                return;
            }
            heldKey = openKey;
            stage = 2;
            due = now + std::chrono::milliseconds(24);
        } else if (stage == 2) {
            if (!SendKeyEvent(openKey, true)) {
                heldKey = 0;
                Fail();
                return;
            }
            heldKey = 0;
            stage = 3;
            const int waitMs = std::max(85, sendConfig.openDelay);
            due = now + std::chrono::milliseconds(waitMs);
        } else if (stage == 3) {
            constexpr size_t kChunkChars = 8;
            const size_t remaining = pendingWide.size() - textCursor;
            const size_t take = std::min(kChunkChars, remaining);
            const std::wstring slice = pendingWide.substr(textCursor, take);
            DWORD tid = target ? GetWindowThreadProcessId(target, nullptr) : 0;
            HKL layout = tid ? GetKeyboardLayout(tid) : GetKeyboardLayout(0);
            auto inputs = TextInputSlice(slice, layout, true);
            if (inputs.empty() ||
                SendInput((UINT)inputs.size(), inputs.data(), sizeof(INPUT)) != inputs.size()) {
                Fail();
                return;
            }
            textCursor += take;
            if (textCursor < pendingWide.size()) {
                due = now + std::chrono::milliseconds(8);
            } else {
                stage = 4;
                due = now + std::chrono::milliseconds(30);
            }
        } else if (stage == 4) {
            if (!SendKeyEvent(VK_RETURN, false)) {
                Fail();
                return;
            }
            heldKey = VK_RETURN;
            stage = 5;
            due = now + std::chrono::milliseconds(24);
        } else {
            if (!SendKeyEvent(VK_RETURN, true)) {
                heldKey = 0;
                Fail();
                return;
            }
            heldKey = 0;
            stage = 0;
            pendingWide.clear();
            textCursor = 0;
        }
    }
    void Fail() {
        Cancel();
        rs::ui::LogWarning("Quick Chats", "Chat input could not be sent. Run RocketSwap and Rocket League "
                                          "with the same administrator setting.");
    }
    void Run(std::stop_token stop) {
        active = this;
        HHOOK hook = SetWindowsHookExW(WH_KEYBOARD_LL, Hook, GetModuleHandleW(nullptr), 0);
        if (!hook) {
            rs::ui::LogWarning("Quick Chats", "Keyboard shortcuts could not start.");
        }
        while (!stop.stop_requested()) {
            MSG message;
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            Config c;
            {
                std::lock_guard lock(configMutex);
                c = current;
            }
            HWND window = GameWindow();
            if (window != previousWindow) {
                typing = false;
                previousWindow = window;
            }
            for (const auto index : controllerShortcuts.Update(c, window != nullptr, [&] {
                    return ControllerButtonsForBindings(ControllerBindings(c));
                }))
                Queue(c.messages[index], c, window, true);
            Tick(c, window);
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 8, QS_ALLINPUT);
        }
        Cancel();
        if (hook)
            UnhookWindowsHookEx(hook);
        active = nullptr;
    }
};
Runtime::Runtime() : impl_(std::make_unique<Impl>()) {}
Runtime::~Runtime() = default;
} // namespace rs::backend::quickchat
