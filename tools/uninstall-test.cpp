#include "Removal.h"
#include <windows.h>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;
using rs::app::uninstall::RemoveFiles;

void Check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

int main() {
    try {
        const auto base = fs::temp_directory_path() /
            (L"RocketSwap-uninstall-test-" + std::to_wstring(GetCurrentProcessId()));
        Check(fs::create_directory(base), "Fixture must be new");
        const auto root = base / L"Games & Apps" / L"RocketSwapApp";
        const auto exe = root / L"RocketSwap.exe";
        const auto font = root / L"assets/fonts/Inter-Regular.ttf";
        const auto logo = root / L"assets/images/logo.png";
        auto write = [](const fs::path& path) {
            fs::create_directories(path.parent_path());
            Check(bool(std::ofstream(path) << "fixture"), "Cannot write fixture");
        };
        write(exe);
        Check(!RemoveFiles(exe) && fs::exists(exe), "Unknown installation removed");
        write(font);
        write(logo);
        write(root / L"updater.exe");
        write(root / L"assets/images/personal.png");
        write(root / L"notes.txt");
        write(base / L"RocketSwapApp-backup" / L"RocketSwap.exe");
        Check(!RemoveFiles(root / L"Other.exe"), "Accepted another executable");
        HANDLE lock = CreateFileW(logo.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        Check(lock != INVALID_HANDLE_VALUE, "Lock fixture failed");
        const bool removed = RemoveFiles(exe);
        CloseHandle(lock);
        Check(!removed && fs::exists(exe) && fs::exists(font) && fs::exists(root / L"updater.exe"),
              "Partial uninstall on locked file");
        const auto outside = base / L"outside";
        write(outside / L"helpers.zip");
        const auto link = root / L"assets/repair";
        std::error_code ec;
        fs::create_directory_symlink(outside, link, ec);
        if (!ec) {
            Check(!RemoveFiles(exe) && fs::exists(outside / L"helpers.zip"), "Followed a directory link");
            fs::remove(link);
        } else std::cout << "Directory symlink fixture unavailable\n";
        Check(RemoveFiles(exe), "Removal failed");
        Check(!fs::exists(exe) && !fs::exists(font) && !fs::exists(logo) && !fs::exists(root / L"updater.exe"),
              "Installed files remain");
        Check(fs::exists(root / L"notes.txt") && fs::exists(root / L"assets/images/personal.png") &&
              fs::exists(base / L"RocketSwapApp-backup/RocketSwap.exe"), "Unrelated files removed");
        for (const auto& file : {root / L"notes.txt", root / L"assets/images/personal.png",
                                base / L"RocketSwapApp-backup/RocketSwap.exe", outside / L"helpers.zip"})
            fs::remove(file);
        Check(fs::remove(root / L"assets/images") && fs::remove(root / L"assets"), "Unexpected asset files");
        write(exe); write(font); write(logo);
        Check(RemoveFiles(exe) && !fs::exists(root), "Empty app directory was not removed");
        const auto uninstaller = root / L"Uninstall.exe";
        const auto script = root / L"RocketSwap-Uninstall.cmd";
        write(uninstaller);
        write(script);
        Check(!rs::app::uninstall::StartBatch(root) && fs::exists(script), "Overwrote an existing script");
        fs::remove(script);
        HANDLE self = CreateFileW(uninstaller.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                  OPEN_EXISTING, 0, nullptr);
        Check(self != INVALID_HANDLE_VALUE, "Uninstaller lock failed");
        Check(rs::app::uninstall::StartBatch(root), "Batch startup failed");
        Sleep(350);
        Check(fs::exists(uninstaller), "Did not wait for the executable to close");
        CloseHandle(self);
        for (int attempt = 0; attempt < 100 && fs::exists(root); ++attempt) Sleep(50);
        Check(!fs::exists(uninstaller) && !fs::exists(script), "Self cleanup failed");
        Check(!fs::exists(root), "Cleanup left an empty RocketSwapApp folder");
        fs::remove(root.parent_path());
        fs::remove(base / L"RocketSwapApp-backup");
        fs::remove(outside);
        fs::remove(base);
        std::cout << "PASS: install validation, locked files, file ownership, custom location and batch self cleanup\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
