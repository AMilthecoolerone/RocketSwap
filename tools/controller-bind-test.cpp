#include "backend/ControllerInput.h"
#include <cassert>
#include <iostream>
int main() {
    for (int mask : {1,2,4,8,16,32,64,128,256,512,4096,8192,16384,32768}) {
        XINPUT_GAMEPAD input{}; input.wButtons=static_cast<WORD>(mask);
        std::vector<int> keys; rs::backend::DecodeXInputButtons(input,keys);
        assert(keys==std::vector<int>{mask});
    }
    XINPUT_GAMEPAD input{}; input.bLeftTrigger=255; input.bRightTrigger=255;
    std::vector<int> keys; rs::backend::DecodeXInputButtons(input,keys);
    assert((keys==std::vector<int>{0x500,0x501}));
    for(int i=0;i<32;++i) {
        JOYINFOEX state{}; state.dwButtons=DWORD{1}<<i; state.dwPOV=JOY_POVCENTERED;
        keys.clear(); rs::backend::DecodeJoystickButtons(state,keys);
        assert(keys==std::vector<int>{0x400+i});
    }
    JOYINFOEX state{}; state.dwPOV=4500; keys.clear();
    rs::backend::DecodeJoystickButtons(state,keys);
    assert((keys==std::vector<int>{1,8}));
    state.dwPOV=JOY_POVCENTERED; keys.clear(); rs::backend::DecodeJoystickButtons(state,keys);
    assert(keys.empty());
    std::cout << "PASS: Xbox buttons, triggers, 32 joystick buttons, diagonal D-pad and release. Hardware not tested.\n";
}
