#pragma once
#include "backend/ControllerSampleCache.h"

namespace rs::backend::detail {
enum class LegacyRead { Never, Always };
struct ControllerRequest { bool xInput = false; LegacyRead legacy = LegacyRead::Never; };
inline ControllerRequest RequestForBindings(const std::vector<int>& bindings) {
    ControllerRequest request;
    bool dpad = false;
    for (int button : bindings) {
        if (!button) continue;
        if (button >= 0x400 && button < 0x420) request.legacy = LegacyRead::Always;
        else {
            request.xInput = true;
            dpad |= button == 1 || button == 2 || button == 4 || button == 8;
        }
    }
    // D-pad IDs are shared by Xbox and legacy devices in existing settings.
    // Preserve both sources for those binds, including mixed-controller setups.
    if (dpad) request.legacy = LegacyRead::Always;
    return request;
}
template<class XInput, class Legacy>
ControllerSample ReadControllerRequest(ControllerRequest request, XInput&& xInput, Legacy&& legacy) {
    ControllerSample sample;
    if (request.xInput) sample = xInput();
    if (request.legacy == LegacyRead::Always) {
        auto other = legacy();
        sample.connected |= other.connected;
        sample.buttons.insert(sample.buttons.end(), other.buttons.begin(), other.buttons.end());
    }
    return sample;
}
}
