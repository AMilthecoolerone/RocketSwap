#pragma once
#include <windows.h>

namespace rs::backend {
inline void NotifyLobbyAppearanceChanged() {
    if (HANDLE event = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\RocketSwapLobbyAppearanceV4")) {
        SetEvent(event);
        CloseHandle(event);
    }
}
}
