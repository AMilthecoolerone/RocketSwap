#include "app/InstanceHandoff.h"
namespace rs::app {
bool WaitForPreviousInstance(DWORD processId, DWORD timeoutMs, std::wstring& error) {
    if (!processId) return true;
    if (processId == GetCurrentProcessId()) { error = L"RocketSwap cannot wait for itself."; return false; }
    const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, processId);
    if (!process) {
        if (GetLastError() == ERROR_INVALID_PARAMETER) return true; // Parent already exited.
        error = L"Windows could not verify that the previous RocketSwap closed. Please close it and launch the selected version again.";
        return false;
    }
    const DWORD result = WaitForSingleObject(process, timeoutMs);
    CloseHandle(process);
    if (result == WAIT_OBJECT_0) return true;
    error = L"The previous RocketSwap has not finished closing. Please close it before opening the selected version.";
    return false;
}
}
