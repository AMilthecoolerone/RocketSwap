#include "backend/ControllerHostProtocol.h"
#include <windows.h>
#include <fstream>
#include <filesystem>
#include <string>
int wmain(int argc, wchar_t** argv) {
    if (argc != 3) return 2;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    { std::ofstream marker(std::filesystem::path(argv[2]), std::ios::app); marker << GetCurrentProcessId() << '\n'; }
    const std::wstring mode = argv[1]; unsigned sequence = 0;
    for (;;) {
        unsigned char command{}; DWORD count{};
        if (!ReadFile(GetStdHandle(STD_INPUT_HANDLE), &command, 1, &count, nullptr) || count != 1) return 0;
        if (mode == L"hang") Sleep(INFINITE);
        if (mode == L"crash" || (mode == L"disconnect" && sequence++)) {
            TerminateProcess(GetCurrentProcess(), 0xC0000005); return 3;
        }
        rs::backend::detail::ControllerFrame frame;
        frame.connected = 1; frame.buttons = 1u << 8; frame.dpad = 2;
        if (mode == L"malformed") frame.magic = 0;
        const DWORD size = mode == L"short" ? 8 : sizeof(frame);
        if (!WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), &frame, size, &count, nullptr)) return 0;
        if (mode == L"short") return 0;
    }
}
