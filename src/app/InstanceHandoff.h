#pragma once
#include <windows.h>
#include <string>

namespace rs::app {
// Called before creating the UI, touching game state or taking the instance mutex.
bool WaitForPreviousInstance(DWORD processId, DWORD timeoutMs, std::wstring& error);
}
