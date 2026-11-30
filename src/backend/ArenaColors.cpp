#include "backend/ArenaColors.h"
#include "backend/LobbyAppearanceChanged.h"
#include <windows.h>
#include <fstream>
#include <nlohmann/json.hpp>

namespace rs::backend {
namespace {
std::wstring Quote(const std::filesystem::path& p) { return L"\"" + p.wstring() + L"\""; }
bool Run(const std::filesystem::path& exe, std::wstring args) {
    std::wstring command = Quote(exe) + L" " + args;
    STARTUPINFOW start{sizeof(start)}; start.dwFlags = STARTF_USESHOWWINDOW; start.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
        nullptr, exe.parent_path().c_str(), &start, &process)) return false;
    const auto wait = WaitForSingleObject(process.hProcess, 120000);
    DWORD code = 1;
    if (wait == WAIT_OBJECT_0) GetExitCodeProcess(process.hProcess, &code);
    else { TerminateProcess(process.hProcess, 124); WaitForSingleObject(process.hProcess, 5000); }
    CloseHandle(process.hThread); CloseHandle(process.hProcess);
    return wait == WAIT_OBJECT_0 && code == 0;
}
}
std::pair<bool, std::string> ApplyArenaColors(ServiceHub hub,
    const std::filesystem::path& assets, ArenaThemeConfig config, bool restore) {
    struct Finish { ~Finish() { arenaColorsBusy.store(false); } } finish;
    try {
        if (!hub.titles) return {false, "Arena color services are unavailable."};
#if ROCKETSWAP_LIVE_GAME_BRIDGE
        config.enabled = !restore;
        if (restore) {
            config.name = "Original";
            config.blueColor = "#1973FF";
            config.orangeColor = "#C36419";
        }
        if (!hub.titles->SetArenaTheme(config))
            return {false, "Arena color settings could not be saved."};
        NotifyLobbyAppearanceChanged();
        return {true, restore ? "Original arena colors restored in the lobby and next match." :
            "Arena colors applied to the lobby and your next match or Freeplay."};
#else
        if (!hub.game || !hub.swaps) return {false, "Arena color services are unavailable."};
        hub.game->Refresh();
        if (hub.game->Status().running) return {false, "Close Rocket League before changing arena colors."};
        const auto cooked = std::filesystem::u8path(hub.game->Status().installPath) / L"TAGame/CookedPCConsole";
        const auto live = cooked / L"TAGame.upk";
        const auto tool = assets / L"tools/car-colors/runtime/rocketswap_car_colors_patcher.exe";
        wchar_t local[MAX_PATH]{};
        if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH))
            return {false, "RocketSwap cannot access its local settings folder."};
        if (!std::filesystem::is_regular_file(live))
            return {false, "Rocket League's arena file is missing. Check the game location or verify its files."};
        if (!std::filesystem::is_regular_file(tool))
            return {false, "The arena helper is missing. Use Settings > Repair to restore it."};
        const auto backup = std::filesystem::path(local) / L"RocketSwapRS/arena-colors-original-v2.json";
        // Use a new field-only backup. Never copy a whole arena backup over
        // active item redirects, and never use a legacy backup as the new base.
        if (restore && !std::filesystem::is_regular_file(backup)) {
            return {false, "The original arena backup is missing. Defaults could not be verified; no game files were changed."};
        }
        if (!hub.swaps->RestoreSessionFiles())
            return {false, "Item recovery must finish before arena colors can change. Restore equipped items and retry."};
        const auto stage = cooked / L"TAGame.upk.rs-arena-stage";
        // Retain failed-operation recovery copies without making every later
        // retry fail. Never restore these over the item engine's tracked state.
        const auto previous = cooked / (L"TAGame.upk.rs-arena-previous-" +
            std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
        std::wstring args = L"--input " + Quote(live) + L" --output " + Quote(stage) +
            L" --keys-dir " + Quote(assets / L"tools/custom-textures") + L" --arena-backup " + Quote(backup);
        if (restore) args += L" --arena-restore-stock";
        else args += L" --arena-blue " + Quote(std::filesystem::u8path(config.blueColor)) +
                     L" --arena-orange " + Quote(std::filesystem::u8path(config.orangeColor));
        if (!Run(tool, args)) {
            std::error_code ec; std::filesystem::remove(stage, ec);
            return {false, "Arena colors could not be verified. Game files were not replaced; equipped selections remain saved."};
        }
        hub.game->Refresh();
        if (hub.game->Status().running) return {false, "Rocket League opened during preparation. Close it and retry."};
        if (!ReplaceFileW(live.c_str(), stage.c_str(), previous.c_str(), 0, nullptr, nullptr))
            return {false, "Windows could not replace the arena package. Close Rocket League and retry."};
        // Saved item redirects are revalidated against the new arena base.
        // If this fails, keep the verified arena file and the old recovery copy;
        // do not copy old redirect bytes back over the new tracker state.
        if (!hub.swaps->ApplyEquipped())
            return {false, "Arena colors changed, but equipped items need recovery. Use Restore in Equip Items before launching."};
        config.enabled = !restore;
        if (restore) {
            config.name = "Original";
            config.blueColor = "#1973FF";
            config.orangeColor = "#C36419";
        }
        if (!hub.titles->SetArenaTheme(config))
            return {false, "Arena colors changed, but settings could not be saved. Retry before launching."};
        std::error_code ec; std::filesystem::remove(previous, ec);
        if (restore) {
            // A later Apply must capture the then-current game originals.
            auto archive = backup.wstring() + L".restored";
            MoveFileExW(backup.c_str(), archive.c_str(), MOVEFILE_REPLACE_EXISTING);
        }
        return {true, restore ? "Original arena colors restored. Launch Rocket League to see the change." :
            "Arena colors prepared. Launch Rocket League to see the change."};
#endif
    } catch (...) { return {false, "Arena preparation stopped. Recovery files and equipped selections were retained."}; }
}
}
