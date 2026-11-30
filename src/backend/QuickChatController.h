#pragma once
#include "backend/QuickChat.h"
#include <algorithm>

namespace rs::backend::quickchat {
inline std::vector<int> ControllerBindings(const Config& config) {
    std::vector<int> bindings;
    for (const auto& message : config.messages) {
        if (!message.enabled || !message.controller || message.text.find_first_not_of(' ') == std::string::npos) continue;
        bindings.push_back(message.controller);
        if (message.controllerModifier) bindings.push_back(message.controllerModifier);
    }
    return bindings;
}
// The worker calls this before any hardware read, including when disabled.
// Track only fresh presses after focus/enable resumes to avoid phantom chats.
class ControllerShortcuts {
public:
    template<class ReadButtons>
    std::vector<std::size_t> Update(const Config& config, bool foregroundGame, ReadButtons&& read) {
        const bool needed = config.enabled && foregroundGame && !ControllerBindings(config).empty();
        if (!needed) { down_.clear(); sampling_ = false; return {}; }
        const auto buttons = read();
        const bool baseline = !sampling_;
        sampling_ = true;
        down_.resize(config.messages.size(), false);
        std::vector<std::size_t> pressed;
        for (std::size_t i = 0; i < config.messages.size(); ++i) {
            const auto& message = config.messages[i];
            const bool held = message.enabled && message.controller != 0 &&
                message.text.find_first_not_of(' ') != std::string::npos &&
                std::find(buttons.begin(), buttons.end(), message.controller) != buttons.end() &&
                (!message.controllerModifier || std::find(buttons.begin(), buttons.end(), message.controllerModifier) != buttons.end());
            if (held && !down_[i] && !baseline) pressed.push_back(i);
            down_[i] = held;
        }
        return pressed;
    }
private:
    std::vector<bool> down_;
    bool sampling_ = false;
};
}
