#include "backend/ControllerInput.h"
#include "backend/ControllerHostProtocol.h"
int main() {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    const HANDLE input = GetStdHandle(STD_INPUT_HANDLE), output = GetStdHandle(STD_OUTPUT_HANDLE);
    for (;;) {
        unsigned char command{}; DWORD transferred{};
        if (!ReadFile(input, &command, 1, &transferred, nullptr) || transferred != 1 || command != 1) return 0;
        rs::backend::detail::ControllerFrame frame;
        const UINT count = joyGetNumDevs();
        for (UINT i = 0; i < count; ++i) {
            JOYINFOEX state{}; state.dwSize = sizeof(state); state.dwFlags = JOY_RETURNBUTTONS | JOY_RETURNPOV;
            if (joyGetPosEx(i, &state) != JOYERR_NOERROR) continue;
            frame.connected = 1; frame.buttons |= state.dwButtons;
            std::vector<int> buttons;
            rs::backend::DecodeJoystickButtons(state, buttons);
            for (int button : buttons) if (button == 1 || button == 2 || button == 4 || button == 8) frame.dpad |= button;
        }
        if (!WriteFile(output, &frame, sizeof(frame), &transferred, nullptr) || transferred != sizeof(frame)) return 0;
    }
}
