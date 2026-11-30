#include <windows.h>
#include <shellapi.h>

#include <filesystem>
#include <string>
#include <vector>

namespace {

std::filesystem::path ExecutableDirectory() {
    std::vector<wchar_t> buffer(512);
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, buffer.data(),
                                                static_cast<DWORD>(buffer.size()));
        if (length == 0) return {};
        if (length < buffer.size() - 1)
            return std::filesystem::path(std::wstring(buffer.data(), length)).parent_path();
        buffer.resize(buffer.size() * 2);
    }
}

std::wstring QuoteArgument(const std::wstring& value) {
    std::wstring quoted = L"\"";
    std::size_t backslashes = 0;
    for (const wchar_t c : value) {
        if (c == L'\\') {
            ++backslashes;
        } else if (c == L'\"') {
            quoted.append(backslashes * 2 + 1, L'\\');
            quoted.push_back(c);
            backslashes = 0;
        } else {
            quoted.append(backslashes, L'\\');
            backslashes = 0;
            quoted.push_back(c);
        }
    }
    quoted.append(backslashes * 2, L'\\');
    quoted.push_back(L'\"');
    return quoted;
}

std::wstring ForwardedArguments() {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring result;
    for (int i = 1; argv && i < argc; ++i) {
        if (!result.empty()) result.push_back(L' ');
        result += QuoteArgument(argv[i]);
    }
    if (argv) LocalFree(argv);
    return result;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    const std::filesystem::path directory = ExecutableDirectory();
    const std::filesystem::path application = directory / L"RocketSwap.exe";
    std::error_code ec;
    if (directory.empty() || !std::filesystem::is_regular_file(application, ec)) {
        MessageBoxW(nullptr,
                    L"RocketSwap.exe is missing. Reinstall RocketSwap or download the release again.",
                    L"RocketSwap", MB_OK | MB_ICONERROR);
        return 2;
    }

    const std::wstring parameters = ForwardedArguments();
    SHELLEXECUTEINFOW execute{};
    execute.cbSize = sizeof(execute);
    execute.fMask = SEE_MASK_NOCLOSEPROCESS;
    execute.lpVerb = L"open";
    execute.lpFile = application.c_str();
    execute.lpParameters = parameters.empty() ? nullptr : parameters.c_str();
    execute.lpDirectory = directory.c_str();
    execute.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&execute) || !execute.hProcess) {
        MessageBoxW(nullptr, L"RocketSwap could not be started.", L"RocketSwap",
                    MB_OK | MB_ICONERROR);
        return 3;
    }
    CloseHandle(execute.hProcess);
    return 0;
}
