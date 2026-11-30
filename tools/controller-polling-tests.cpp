#include "backend/ControllerSampleCache.h"
#include "backend/QuickChatController.h"
#include "backend/ControllerRouting.h"
#include <atomic>
#include <thread>
#include <iostream>
#include <stdexcept>
using namespace std::chrono_literals;
void require(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
int main() {
    try {
        using namespace rs::backend;
        using namespace rs::backend::quickchat;
        Config config; config.enabled = true;
        Message message; message.controller = 64; message.text = "fixture";
        config.messages = {message};
        ControllerShortcuts shortcuts;
        unsigned reads = 0; std::vector<int> buttons;
        auto poll = [&] { ++reads; return buttons; };
        config.enabled = false; shortcuts.Update(config, true, poll);
        config.enabled = true; shortcuts.Update(config, false, poll);
        config.messages[0].enabled = false; shortcuts.Update(config, true, poll);
        config.messages[0].enabled = true; config.messages[0].controller = 0; shortcuts.Update(config, true, poll);
        config.messages[0].controller = 64; config.messages[0].text = "  "; shortcuts.Update(config, true, poll);
        require(reads == 0, "Inactive shortcuts touched controller hardware");
        config.messages[0].text = "fixture";
        buttons = {64}; require(shortcuts.Update(config, true, poll).empty(), "Held-on-resume button sent a phantom chat");
        buttons.clear(); shortcuts.Update(config, true, poll);
        buttons = {64}; require(shortcuts.Update(config, true, poll) == std::vector<std::size_t>{0}, "Fresh controller press was lost");
        require(shortcuts.Update(config, true, poll).empty(), "Held button repeated");
        shortcuts.Update(config, false, poll);
        require(shortcuts.Update(config, true, poll).empty(), "Focus regain resent a held button");
        buttons.clear(); shortcuts.Update(config, true, poll);
        config.messages[0].controllerModifier = 256;
        buttons = {64}; require(shortcuts.Update(config, true, poll).empty(), "Controller chord ignored its modifier");
        buttons = {64,256}; require(shortcuts.Update(config, true, poll).size() == 1, "Controller chord failed");
        config.enabled = false; shortcuts.Update(config, true, poll);
        config.enabled = true; require(shortcuts.Update(config, true, poll).empty(), "Re-enable sent a held chord");

        detail::ControllerSampleCache cache;
        auto time = std::chrono::steady_clock::time_point{};
        unsigned samples = 0;
        auto sample = [&] { ++samples; return detail::ControllerSample{{64},true}; };
        auto clock = [&] { return time; };
        auto first = cache.Sample(sample, clock); first.buttons.clear();
        require(cache.Sample(sample, clock).buttons == std::vector<int>{64} && samples == 1, "Consumers did not share an independent cached copy");
        time += 7ms; cache.Sample(sample, clock); require(samples == 1, "Hardware was polled before the sampling interval");
        time += 1ms;
        auto release = [&] { ++samples; return detail::ControllerSample{{},false}; };
        auto disconnected = cache.Sample(release, clock);
        require(!disconnected.connected && disconnected.buttons.empty() && samples == 2, "Disconnect left stale held buttons");

        detail::ControllerSampleCache shared;
        std::atomic<unsigned> active{}, overlap{}, total{};
        auto slow = [&] {
            if (active.fetch_add(1)) ++overlap;
            ++total; std::this_thread::sleep_for(4ms); --active;
            return detail::ControllerSample{{0x408},true};
        };
        std::vector<std::thread> workers;
        for (unsigned i = 0; i < 12; ++i)
            workers.emplace_back([&] { auto result = shared.Sample(slow, clock); require(result.connected, "Concurrent sample lost device state"); });
        for (auto& worker : workers) worker.join();
        require(overlap == 0 && total == 1, "Concurrent consumers entered hardware polling more than once");
        unsigned xboxReads = 0, legacyReads = 0;
        bool xboxConnected = true;
        auto xbox = [&] { ++xboxReads; return detail::ControllerSample{{32},xboxConnected}; };
        auto legacy = [&] { ++legacyReads; return detail::ControllerSample{{0x408},true}; };
        auto routed = [&](std::vector<int> bindings) {
            return detail::ReadControllerRequest(detail::RequestForBindings(bindings), xbox, legacy);
        };
        routed({32}); routed({64,256}); routed({0x500});
        require(xboxReads == 3 && legacyReads == 0, "Xbox bindings touched the failing legacy path");
        routed({1}); require(legacyReads == 1, "Shared D-pad bind lost legacy input with an Xbox controller present");
        xboxConnected = false; routed({1}); require(legacyReads == 2, "Legacy D-pad input was lost");
        const auto before = xboxReads; routed({0x408});
        require(xboxReads == before && legacyReads == 3, "PlayStation/native button routing changed");
        routed({}); require(xboxReads == before && legacyReads == 3, "Empty bindings polled a device");
        auto combined = routed({32,0x408});
        require(combined.buttons == std::vector<int>({32,0x408}), "Mixed bindings lost input");
        std::cout << "PASS: disabled/no-focus/keyboard-only/empty bindings never poll; fresh presses and chords survive; resume does not emit phantom chats; cached controller state releases on disconnect; concurrent consumers share one serialized read.\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
