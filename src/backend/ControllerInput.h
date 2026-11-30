#pragma once
#include <windows.h>
#include <xinput.h>
#include <mmsystem.h>
#include <vector>

namespace rs::backend {
inline void DecodeXInputButtons(const XINPUT_GAMEPAD& gamepad, std::vector<int>& buttons) {
    for (int mask : {1,2,4,8,16,32,64,128,256,512,4096,8192,16384,32768})
        if (gamepad.wButtons & mask) buttons.push_back(mask);
    if (gamepad.bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD) buttons.push_back(0x500);
    if (gamepad.bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD) buttons.push_back(0x501);
}
inline void DecodeJoystickButtons(const JOYINFOEX& state, std::vector<int>& buttons) {
    for (int b = 0; b < 32; ++b)
        if (state.dwButtons & (DWORD{1} << b)) buttons.push_back(0x400 + b);
    if (state.dwPOV != JOY_POVCENTERED) {
        if (state.dwPOV >= 31500 || state.dwPOV <= 4500) buttons.push_back(1);
        if (state.dwPOV >= 4500 && state.dwPOV <= 13500) buttons.push_back(8);
        if (state.dwPOV >= 13500 && state.dwPOV <= 22500) buttons.push_back(2);
        if (state.dwPOV >= 22500 && state.dwPOV <= 31500) buttons.push_back(4);
    }
}
// Keep legacy XInput masks; reserve unused values for native joystick buttons.
// All consumers share one serialized, short-lived hardware sample.
std::vector<int> ControllerButtons(bool* connected = nullptr);
std::vector<int> ControllerButtonsForBindings(const std::vector<int>& bindings);
}
