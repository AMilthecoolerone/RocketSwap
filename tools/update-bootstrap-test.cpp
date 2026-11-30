// Contract tests for the update bootstrap's lock checks (UpdateLocks.h).
// Usage: RocketSwapUpdateBootstrapContracts.exe <new empty folder>
// Everything happens inside that folder; nothing outside it is touched.

#include "UpdateLocks.h"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int failures = 0;

void Expect(bool condition, const char* what) {
    std::cout << (condition ? "PASS: " : "FAIL: ") << what << "\n";
    if (!condition) ++failures;
}

bool WriteZip(const fs::path& path, const std::vector<std::string>& names) {
    mz_zip_archive zip{};
    if (!mz_zip_writer_init_heap(&zip, 0, 0)) return false;
    for (const auto& name : names) {
        const bool directory = !name.empty() && name.back() == '/';
        const char data[] = "fixture";
        if (!mz_zip_writer_add_mem(&zip, name.c_str(), directory ? nullptr : data,
                                   directory ? 0 : sizeof(data) - 1, MZ_DEFAULT_LEVEL)) {
            mz_zip_writer_end(&zip);
            return false;
        }
    }
    void* buffer = nullptr;
    size_t size = 0;
    const bool finalized = mz_zip_writer_finalize_heap_archive(&zip, &buffer, &size) != 0;
    if (finalized) {
        std::ofstream(path, std::ios::binary).write(static_cast<const char*>(buffer), static_cast<std::streamsize>(size));
        mz_free(buffer);
    }
    mz_zip_writer_end(&zip);
    return finalized;
}

bool Contains(const std::vector<fs::path>& files, const fs::path& wanted) {
    for (const auto& file : files)
        if (file == wanted) return true;
    return false;
}

void Touch(const fs::path& file) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << "installed";
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && std::wstring(argv[1]) == L"--sleep") {
        Sleep(60'000);
        return 0;
    }
    if (argc != 2) {
        std::cerr << "usage: RocketSwapUpdateBootstrapContracts <new empty folder>\n";
        return 2;
    }
    const fs::path root = fs::absolute(argv[1]);
    std::error_code ec;
    if (fs::exists(root, ec) && !fs::is_empty(root, ec)) {
        std::cerr << "The fixture folder must be new or empty.\n";
        return 2;
    }
    fs::create_directories(root);

    // Package layout: a single release folder is stripped.
    {
        const auto zip = root / L"nested.zip";
        WriteZip(zip, {"RocketSwap-2.6.3/", "RocketSwap-2.6.3/RocketSwap.exe",
                       "RocketSwap-2.6.3/assets/tools/save-data/RocketSwap.SaveDataBridge.exe"});
        std::vector<fs::path> files;
        Expect(rs::update::PackageFiles(zip, files) && files.size() == 2 &&
                   Contains(files, L"RocketSwap.exe") &&
                   Contains(files, fs::path(L"assets\\tools\\save-data\\RocketSwap.SaveDataBridge.exe")),
               "a single top-level release folder is removed from package paths");
    }
    // Package layout: release at the root is kept as is.
    {
        const auto zip = root / L"flat.zip";
        WriteZip(zip, {"RocketSwap.exe", "assets/tools/a.dll", "updater.exe"});
        std::vector<fs::path> files;
        Expect(rs::update::PackageFiles(zip, files) && files.size() == 3 &&
                   Contains(files, fs::path(L"assets\\tools\\a.dll")),
               "a root-level package keeps its paths");
    }
    // A shared first folder without RocketSwap.exe is part of the install path.
    {
        const auto zip = root / L"assets-only.zip";
        WriteZip(zip, {"assets/tools/a.dll", "assets/tools/b.dll"});
        std::vector<fs::path> files;
        Expect(rs::update::PackageFiles(zip, files) && Contains(files, fs::path(L"assets\\tools\\a.dll")),
               "a common assets folder is not mistaken for a release folder");
    }
    // Unsafe names are skipped, unreadable packages are reported.
    {
        const auto zip = root / L"unsafe.zip";
        WriteZip(zip, {"../outside.txt", "RocketSwap.exe"});
        std::vector<fs::path> files;
        Expect(rs::update::PackageFiles(zip, files) && files.size() == 1 && files[0] == L"RocketSwap.exe",
               "parent-folder entries are ignored");
        const auto broken = root / L"broken.zip";
        std::ofstream(broken, std::ios::binary) << "not a zip";
        Expect(!rs::update::PackageFiles(broken, files), "an unreadable package is reported");
    }

    const fs::path install = root / L"install";
    const fs::path helper = fs::path(L"assets") / L"tools" / L"save-data" / L"RocketSwap.SaveDataBridge.exe";
    Touch(install / L"RocketSwap.exe");
    Touch(install / helper);
    const std::vector<fs::path> files = {L"RocketSwap.exe", helper, fs::path(L"assets") / L"new-file.txt"};

    Expect(!rs::update::FindBlocker(install, files), "a free install with a new (missing) file has no blocker");

    // The 2.6.2 check accepted a handle that shares everything; the updater
    // still cannot replace such a file. The exclusive check must catch it.
    {
        const HANDLE reader = CreateFileW((install / helper).c_str(), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        fs::path hint;
        const auto blocker = rs::update::FindBlocker(install, files, &hint);
        Expect(blocker && blocker->file == helper && blocker->error == ERROR_SHARING_VIOLATION && hint == helper,
               "a file open by another handle (even share-all) blocks the update");
        if (blocker) {
            const auto message = rs::update::BlockerMessage(*blocker);
            Expect(message.find(L"RocketSwap.SaveDataBridge.exe") != std::wstring::npos &&
                       message.find(L"Cancel") != std::wstring::npos,
                   "the message names the locked file and the Cancel choice");
        }
        CloseHandle(reader);
        Expect(!rs::update::FindBlocker(install, files, &hint) && hint.empty(),
               "the blocker clears once the handle closes");
    }

    // A helper running from assets\tools is reported by name.
    {
        wchar_t self[32768]{};
        GetModuleFileNameW(nullptr, self, 32768);
        const fs::path sleeper = install / L"assets" / L"tools" / L"sleeper" / L"RocketSwap.SleepFixture.exe";
        fs::create_directories(sleeper.parent_path());
        fs::copy_file(self, sleeper, fs::copy_options::overwrite_existing);
        std::wstring command = L"\"" + sleeper.wstring() + L"\" --sleep";
        STARTUPINFOW startup{sizeof(startup)};
        PROCESS_INFORMATION process{};
        const bool started = CreateProcessW(sleeper.c_str(), command.data(), nullptr, nullptr, FALSE,
                                            CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process) != FALSE;
        Expect(started, "the sleeping helper fixture starts");
        if (started) {
            const auto blocker = rs::update::FindBlocker(install, files);
            Expect(blocker && blocker->process == L"RocketSwap.SleepFixture.exe" &&
                       blocker->file == fs::path(L"assets\\tools\\sleeper\\RocketSwap.SleepFixture.exe"),
                   "a helper running from assets\\tools is named");
            if (blocker)
                Expect(rs::update::BlockerMessage(*blocker).find(L"RocketSwap is still finishing its cleanup (RocketSwap.SleepFixture.exe)") !=
                           std::wstring::npos,
                       "a RocketSwap helper is described as its own cleanup, by name");
            DWORD error = ERROR_SUCCESS;
            Expect(!rs::update::FileFree(sleeper, error) && error != ERROR_SUCCESS,
                   "a running image cannot be opened for replacement");
            TerminateProcess(process.hProcess, 0);
            WaitForSingleObject(process.hProcess, 10'000);
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
            Expect(!rs::update::FindBlocker(install, files), "the blocker clears once the helper exits");
        }
    }

    // Another program holding a file is named as something to close.
    {
        rs::update::Blocker other{L"SomeEditor.exe", L"assets\\tools\\a.dll", ERROR_SHARING_VIOLATION, false};
        Expect(rs::update::BlockerMessage(other).find(L"SomeEditor.exe is still running") != std::wstring::npos,
               "another program is named as one to close");
    }

    // Rocket League guidance takes priority in the message.
    {
        rs::update::Blocker blocker{L"RocketSwap.TitleProxyHost.exe", L"assets\\tools\\title-proxy\\RocketSwap.TitleProxyHost.exe",
                                    ERROR_SHARING_VIOLATION, true};
        Expect(rs::update::BlockerMessage(blocker).find(L"Close Rocket League") != std::wstring::npos,
               "a running Rocket League is named as the thing to close");
    }

    std::cout << (failures ? "FAILED: " : "All update bootstrap contracts passed: ")
              << (failures ? std::to_string(failures) + " contract(s)" : std::string("ok")) << "\n";
    return failures ? 1 : 0;
}
