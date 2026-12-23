#include "Removal.h"
#include <windows.h>
#include <objbase.h>
#include <commctrl.h>
#include <tlhelp32.h>
#include <future>
#include <string>

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {
using namespace rs::app::uninstall;
constexpr auto title = L"RocketSwap Uninstall";
enum class Result { Failed, Partial, Complete };
struct Lock {
    HANDLE handle;
    bool acquired;
    explicit Lock(const wchar_t* name) : handle(CreateMutexW(nullptr, TRUE, name)),
        acquired(handle && GetLastError() != ERROR_ALREADY_EXISTS) {}
    ~Lock() {
        if (acquired) ReleaseMutex(handle);
        if (handle) CloseHandle(handle);
    }
};

bool GameClosed() {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry)) {
        if (!_wcsicmp(entry.szExeFile, L"RocketLeague.exe")) {
            CloseHandle(snapshot);
            return false;
        }
    }
    const bool closed = GetLastError() == ERROR_NO_MORE_FILES;
    CloseHandle(snapshot);
    return closed;
}

bool Confirm(const Plan& plan, bool& full, const wchar_t* arguments) {
    std::wstring details = L"Program folder\n" + plan.root.wstring() + L"\n\nAdditional folders for full removal";
    for (const auto& data : plan.data) details += L"\n" + data.wstring();
    for (const auto& backup : plan.backups) details += L"\n" + backup.wstring();
    if (plan.backups.empty() && plan.data.empty()) details += L"\nNone found";
    TASKDIALOG_BUTTON choices[] = {
        {101, L"Remove the app only\nKeep settings, presets and backups."},
        {102, L"Full removal\nAlso remove shared RocketSwap data, profiles, caches and recognized installation backups."}
    };
    TASKDIALOGCONFIG dialog{};
    dialog.cbSize = sizeof(dialog);
    dialog.hInstance = GetModuleHandleW(nullptr);
    dialog.pszWindowTitle = title;
    dialog.pszMainIcon = MAKEINTRESOURCEW(1);
    dialog.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT;
    dialog.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    dialog.pszMainInstruction = L"Uninstall RocketSwap";
    dialog.pszContent = L"Choose what to remove. Rocket League and its saves stay installed. "
                        L"Restore any textures or graphics settings you want to undo before continuing.";
    dialog.pszExpandedInformation = details.c_str();
    dialog.pszCollapsedControlText = L"Show affected folders";
    dialog.pszExpandedControlText = L"Hide affected folders";
    dialog.cButtons = 2;
    dialog.pButtons = choices;
    dialog.nDefaultButton = IDCANCEL;
    int choice = 0;
    if (arguments && wcscmp(arguments, L"--review-app") == 0) choice = 101;
    else if (arguments && wcscmp(arguments, L"--review-full") == 0) choice = 102;
    else if (FAILED(TaskDialogIndirect(&dialog, &choice, nullptr, nullptr)) || (choice != 101 && choice != 102)) return false;
    full = choice == 102;
    const auto text = (full ? L"Remove RocketSwap and its shared data?\n\nThis affects all copies for this Windows account. "
        L"Profiles, presets and recovery data will be removed. Installation backups cannot be restored.\n\n" :
        L"Remove this copy of RocketSwap and its shortcut?\n\n") + plan.root.wstring();
    return MessageBoxW(nullptr, text.c_str(), title, MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) == IDYES;
}

struct Job {
    Plan plan;
    bool full = false;
    std::future<Result> task;
    Result result = Result::Failed;
};

HRESULT CALLBACK Progress(HWND window, UINT msg, WPARAM, LPARAM, LONG_PTR data) {
    auto& job = *reinterpret_cast<Job*>(data);
    if (msg == TDN_CREATED) {
        SendMessageW(window, TDM_ENABLE_BUTTON, IDOK, FALSE);
        SendMessageW(window, TDM_SET_PROGRESS_BAR_MARQUEE, TRUE, 30);
        try {
            job.task = std::async(std::launch::async, [&job] {
                if (!GameClosed() || !RemoveFiles(job.plan.root / L"RocketSwap.exe")) return Result::Failed;
                if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return Result::Partial;
                bool ok = false;
                try { ok = Cleanup(job.plan, job.full); } catch (...) {}
                CoUninitialize();
                return ok ? Result::Complete : Result::Partial;
            });
        } catch (...) {
            SendMessageW(window, TDM_SET_ELEMENT_TEXT, TDE_MAIN_INSTRUCTION, reinterpret_cast<LPARAM>(L"Could not start removal"));
            SendMessageW(window, TDM_SET_ELEMENT_TEXT, TDE_CONTENT, reinterpret_cast<LPARAM>(L"Close this window and try again."));
            PostMessageW(window, TDM_ENABLE_BUTTON, IDOK, TRUE);
        }
    } else if (msg == TDN_TIMER && job.task.valid() &&
               job.task.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready) {
        try { job.result = job.task.get(); } catch (...) {}
        SendMessageW(window, TDM_SET_PROGRESS_BAR_MARQUEE, FALSE, 0);
        SendMessageW(window, TDM_SET_MARQUEE_PROGRESS_BAR, FALSE, 0);
        SendMessageW(window, TDM_SET_PROGRESS_BAR_POS, 100, 0);
        const bool failed = job.result == Result::Failed;
        const wchar_t* heading = failed ? L"Could not finish uninstalling" :
            job.result == Result::Partial ? L"Some files remain" : L"RocketSwap was uninstalled";
        const wchar_t* text = failed ? L"Close Rocket League, Setup and any helpers. Check for locked files, linked folders or missing permissions, then try again." :
            job.result == Result::Partial ? L"Program files were removed. Check the desktop shortcut and selected folders for remaining files." :
            job.full ? L"Full removal finished. Rocket League and its saves were left in place." :
                       L"Your settings, presets and backups were kept.";
        SendMessageW(window, TDM_SET_ELEMENT_TEXT, TDE_MAIN_INSTRUCTION, reinterpret_cast<LPARAM>(heading));
        SendMessageW(window, TDM_SET_ELEMENT_TEXT, TDE_CONTENT, reinterpret_cast<LPARAM>(text));
        if (job.result != Result::Complete) SendMessageW(window, TDM_SET_PROGRESS_BAR_STATE, PBST_ERROR, 0);
        SendMessageW(window, TDM_ENABLE_BUTTON, IDOK, TRUE);
    } else if (msg == TDN_BUTTON_CLICKED && job.task.valid()) return S_FALSE;
    return S_OK;
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR arguments, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t image[32768]{};
    const auto len = GetModuleFileNameW(nullptr, image, 32768);
    if (!len || len >= 32768) return 1;
    const std::filesystem::path self(image);
    Job job;
    try {
        if (_wcsicmp(self.filename().c_str(), L"Uninstall.exe")) return 1;
        job.plan = Inspect(self.parent_path());
    } catch (...) {
        MessageBoxW(nullptr, L"Open Uninstall.exe from a complete RocketSwap installation.", title, MB_ICONERROR);
        return 1;
    }
    if (!Confirm(job.plan, job.full, arguments)) return 0;
    Lock app(L"Local\\RocketSwapRS.Application.SingleInstance");
    Lock setup(L"Local\\RocketSwapInstaller20-install");
    if (!app.acquired || !setup.acquired || !GameClosed()) {
        MessageBoxW(nullptr, L"Close Rocket League, RocketSwap and Setup, then try again.", title, MB_ICONINFORMATION);
        return 1;
    }
    TASKDIALOGCONFIG dialog{};
    dialog.cbSize = sizeof(dialog);
    dialog.hInstance = instance;
    dialog.pszWindowTitle = title;
    dialog.pszMainIcon = MAKEINTRESOURCEW(1);
    dialog.dwFlags = TDF_SHOW_MARQUEE_PROGRESS_BAR | TDF_CALLBACK_TIMER;
    dialog.dwCommonButtons = TDCBF_OK_BUTTON;
    dialog.pszMainInstruction = L"Uninstalling RocketSwap";
    dialog.pszContent = L"Checking files and removing RocketSwap. Please wait.";
    dialog.pfCallback = Progress;
    dialog.lpCallbackData = reinterpret_cast<LONG_PTR>(&job);
    if (FAILED(TaskDialogIndirect(&dialog, nullptr, nullptr, nullptr)) || job.result == Result::Failed) return 1;
    if (!StartBatch(job.plan.root)) {
        MessageBoxW(nullptr, L"After closing this window, delete Uninstall.exe from the program folder.", title, MB_ICONINFORMATION);
        return 1;
    }
    return job.result == Result::Complete ? 0 : 1;
}
