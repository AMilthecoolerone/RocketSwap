#include "app/Application.h"
#include "app/GameLog.h"
#include "app/DiagnosticReporting.h"
#include "backend/DiagnosticContext.h"
#include "backend/ArenaColors.h"
#include "backend/LaunchSupport.h"
#include "backend/Appearance.h"
#include "backend/AerialTrainer.h"
#include "backend/CarColors.h"
#include "backend/CustomCars.h"
#include "backend/WheelTrim.h"
#include "backend/GameClose.h"
#include "backend/LaunchPreparation.h"
#include "backend/MatchMap.h"
#include "backend/NameHelperStart.h"
#include "backend/WorkshopSlots.h"
#include "app/SpecialTitles.h"
#include "app/HolidayEvent.h"
#include "app/NewYear.h"
#include "backend/RLBotService.h"
#include "update/GameKeys.h"

#include <windows.h>
#include <tlhelp32.h>
#include <thread>
#include <shellapi.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

#include <nlohmann/json.hpp>

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include "ui/core/Anim.h"
#include "ui/core/AnimatedBackground.h"
#include "ui/ConsoleLog.h"
#include "ui/components/Toast.h"
#include "ui/pages/CustomTexturesPage.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"
#include "app/GameFpsOverlay.h"
#include "app/Uninstall.h"
#include "app/WorkshopOverlay.h"
#include "app/LegacyMigration.h"
#include "app/Localization.h"

namespace rs::app {
namespace {

std::filesystem::path ExecutableDirectory() {
    wchar_t path[MAX_PATH] = {0};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    return std::filesystem::path(path).parent_path();
}

// The pages read the assets folder as UTF-8. path::string() uses the Windows
// code page instead, and throws for a folder name that page cannot hold, which
// closed RocketSwap before its window opened (for example a Cyrillic user name).
std::string Utf8Path(const std::filesystem::path& path) {
    const auto text = path.u8string();
    return std::string(text.begin(), text.end());
}

bool LooksLikeAssets(const std::filesystem::path& directory) {
    std::error_code ec;
    return std::filesystem::exists(directory / "fonts" / "Inter-Regular.ttf", ec) ||
           std::filesystem::exists(directory / "images" / "logo.png", ec);
}

std::filesystem::path PreferencesPath() {
    wchar_t local[MAX_PATH]{};
    return GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)
        ? std::filesystem::path(local) / L"RocketSwapRS" / L"preferences.json"
        : std::filesystem::path();
}

void LoadPreferences(Preferences& p) {
    try {
        std::ifstream input(PreferencesPath(), std::ios::binary); nlohmann::json j; input >> j;
        const int defaultBackground = HolidayEvent::IsChristmasSeason() || NewYear::Now().year
            ? ui::kSnowBackground : ui::kOffBackground;
        const int backgroundVersion = j.value("backgroundOptionsVersion", 0);
        if (backgroundVersion < 6) {
            p.accentId = "lavender";
            p.animatedBackground = defaultBackground;
        } else {
            if (const auto accent = j.find("accentColor"); accent != j.end() && accent->is_string())
                p.accentId = theme::AccentById(accent->get<std::string>()).id;
            const int storedBackground = j.value("animatedBackground", p.animatedBackground);
            p.animatedBackground = (storedBackground >= 0 && storedBackground < ui::kAnimatedBackgroundCount)
                ? storedBackground : defaultBackground;
        }
        p.uiScaleIndex = 1;
        p.reduceMotion = false;
        p.showTooltips = true;
        p.discordRichPresence = j.value("discordRichPresence", p.discordRichPresence);
        p.automaticCertificateRemoval = j.value("automaticCertificateRemoval", false);
        p.ownedInventorySynced = j.value("ownedInventorySynced", false);
        p.customFontPath = j.value("customFontPath", std::string{});
        p.languageIndex = std::clamp(j.value("language", p.languageIndex), 0, static_cast<int>(LanguageNames().size()) - 1);
    } catch (...) {}
}

void SavePreferences(const Preferences& p) {
    try {
        const auto path = PreferencesPath(); if (path.empty()) return;
        std::filesystem::create_directories(path.parent_path());
        nlohmann::json j{{"appearanceStyleVersion",1},{"accent",p.accentId},
            {"accentColor",p.accentId},{"surface",static_cast<int>(p.surface)},{"themePreset","deep-dark"},
            {"uiScale",1},{"reduceMotion",false},{"showTooltips",true},
            {"language",p.languageIndex},
            {"animatedBackground",p.animatedBackground},
            {"backgroundOptionsVersion",6},
            {"ownedInventorySynced",p.ownedInventorySynced},
            {"customFontPath",p.customFontPath},
            {"discordRichPresence",p.discordRichPresence},
            {"automaticCertificateRemoval",p.automaticCertificateRemoval}};
        // Helpers read preferences during shutdown; publish complete JSON atomically.
        auto temporary = path; temporary += L".tmp";
        {
            std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
            output << j.dump(2); output.close();
            if (!output) return;
        }
        MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    } catch (...) {}
}

bool NeedsFirstLaunchGameFolder() {
    const auto root = PreferencesPath().parent_path();
    const auto saved = root / L"game-path.txt";
    std::ifstream input(saved, std::ios::binary);
    std::string selected;
    std::getline(input, selected);
    if (selected.empty()) return true;
    const auto folder = std::filesystem::u8path(selected);
    std::error_code ec;
    return !std::filesystem::is_directory(folder / L"TAGame", ec) ||
           !std::filesystem::is_directory(folder / L"Binaries", ec);
}

bool ProcessRunning(const wchar_t* executable) {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W entry{sizeof(entry)}; bool found = false;
    if (Process32FirstW(snapshot, &entry)) do {
        if (_wcsicmp(entry.szExeFile, executable) == 0) { found = true; break; }
    } while (Process32NextW(snapshot, &entry));
    CloseHandle(snapshot); return found;
}

std::string RocketLeagueExitDiagnostic(bool historical = false,
    std::filesystem::file_time_type notBefore = std::filesystem::file_time_type::min()) {
    const auto path = LatestRocketLeagueLog(RocketLeagueLogDirectories(), notBefore);
    if (path.empty())
        return historical ? "" : "Rocket League stopped, but no log from this session was found to identify why. Check Documents access if this repeats. [RS-G02]";
    std::ifstream input(path, std::ios::binary);
    if (!input)
        return historical ? "" : "Rocket League stopped, but its newest log could not be read. Check Documents access and Windows Security protection history. [RS-G02]";
    input.seekg(0, std::ios::end);
    const auto length = input.tellg();
    const std::streamoff keep = 256 * 1024;
    if (length > keep) input.seekg(length - keep); else input.seekg(0);
    std::string text{std::istreambuf_iterator<char>(input),
                           std::istreambuf_iterator<char>()};
    if (historical && !HasConfirmedGameFailure(text)) return {};
    if (const auto opened = text.rfind("Log file open,"); opened != std::string::npos)
        text.erase(0, opened);
    const auto newestOf = [&](const char* first, const char* second) {
        const size_t a = text.rfind(first);
        const size_t b = text.rfind(second);
        if (a == std::string::npos) return b;
        if (b == std::string::npos) return a;
        return std::max(a, b);
    };
    const size_t normal = newestOf("appRequestExit(0)", "Exit: Exiting.");
    const size_t fatal = newestOf("=== Critical error: ===", "Fatal error!");

    // Launch.log can be appended across runs. Only the newest terminal marker
    // describes the session that just ended; older crashes are historical.
    if (normal != std::string::npos && (fatal == std::string::npos || normal > fatal))
        return "Rocket League exited normally.";
    if (fatal != std::string::npos) {
        const size_t hud = text.rfind("GFX_Hud_SF.upk");
        const size_t corrupt = text.rfind("unrecognizable data");
        if (hud != std::string::npos && corrupt != std::string::npos &&
            hud <= fatal && corrupt <= fatal)
            return "Rocket League could not load its HUD. Restore custom HUD textures and verify game files in your launcher. [RS-G01]";
        if (text.rfind("out of video memory") != std::string::npos)
            return "Rocket League reported that it ran out of video memory before closing. Reduce GPU memory use and retry. [RS-G02]";
        if (text.rfind("DXGI_ERROR_DEVICE_HUNG") != std::string::npos)
            return "Rocket League reported DXGI_ERROR_DEVICE_HUNG before closing. Update or clean-install the graphics driver and remove GPU overclocks before retrying. [RS-G02]";
        if (text.rfind("DXGI_ERROR_DEVICE_REMOVED") != std::string::npos)
            return "Rocket League reported DXGI_ERROR_DEVICE_REMOVED before closing. The graphics driver or device reset during the session. [RS-G02]";
        if (text.rfind("DXGI_ERROR_DEVICE_RESET") != std::string::npos)
            return "Rocket League reported DXGI_ERROR_DEVICE_RESET before closing. The graphics device reset during the session. [RS-G02]";
        if (corrupt != std::string::npos && corrupt <= fatal)
            return "Rocket League reported unrecognizable game-package data before closing. Verify game files and restore recent package changes. [RS-G02]";
        return "Rocket League closed unexpectedly. Retry with customizations restored; verify game files if it happens again. [RS-G02]";
    }
    return "Rocket League stopped unexpectedly; its newest log contained neither a normal shutdown marker nor a recognized crash signature. [RS-G02]";
}

bool RunHiddenCleanup(const std::filesystem::path& helper, const wchar_t* argument) {
    if (!std::filesystem::is_regular_file(helper)) return false;
    std::wstring command = L"\"" + helper.wstring() + L"\" " + argument;
    STARTUPINFOW startup{sizeof(startup)}; startup.dwFlags = STARTF_USESHOWWINDOW; startup.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION process{};
    if (CreateProcessW(helper.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                       nullptr, helper.parent_path().c_str(), &startup, &process)) {
        const DWORD wait = WaitForSingleObject(process.hProcess, 15000);
        DWORD exitCode = 1;
        if (wait == WAIT_OBJECT_0) GetExitCodeProcess(process.hProcess, &exitCode);
        CloseHandle(process.hThread); CloseHandle(process.hProcess);
        return wait == WAIT_OBJECT_0 && exitCode == 0;
    }
    return false;
}

void CleanupStaleProxyState(const std::filesystem::path& assets) {
    if (ProcessRunning(L"RocketLeague.exe")) return;
    wchar_t local[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) return;
    const std::filesystem::path data(local);
    const auto nameData = data / L"RocketSwapRS" / L"NameSpoofing";
    // Always ask the helper to clean up when the game is not running. Older
    // crashes could lose their marker files while leaving WinINet pointed at
    // the stopped loopback proxy; the helper only removes RocketSwap's exact
    // endpoint and preserves unrelated personal/work proxy settings.
    RunHiddenCleanup(assets / L"tools" / L"name-spoof" / L"RocketSwap.NameSpoofBridge.exe", L"cleanup");
    RunHiddenCleanup(assets / L"tools" / L"title-proxy" / L"RocketSwap.TitleProxyHost.exe", L"cleanup");
}

void RestoreAbandonedRankPatch(const backend::GameStatus& game) {
    if (game.running || game.installPath.empty()) return;

    wchar_t local[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) return;
    const auto root = std::filesystem::path(local) / L"RocketSwapRS" / L"RankSpoofing";
    const auto ready = root / L"ready";
    const auto backup = root / L"Backups" / L"GFX_PlayMenuV4_SF.upk.orig";
    const auto live = std::filesystem::u8path(game.installPath) / L"TAGame" / L"CookedPCConsole" /
                      L"GFX_PlayMenuV4_SF.upk";
    if (!std::filesystem::is_regular_file(ready) || !std::filesystem::is_regular_file(backup)) return;
    std::error_code ec;
    const auto temporary = live.wstring() + L".rocketswap_restore";
    std::filesystem::copy_file(backup, temporary, std::filesystem::copy_options::overwrite_existing, ec);
    if (!ec && MoveFileExW(temporary.c_str(), live.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        std::filesystem::remove(ready, ec);
    else
        std::filesystem::remove(temporary, ec);
}

// Runs the C# car/arena colour patcher in "restore" mode against the live
// TAGame.upk. The patcher writes a verified package to a staging file; only on a
// clean exit do we atomically move it over the live package, so a timeout or
// failure leaves the current file untouched for the next attempt to retry.
bool RunColorPatcherRestore(const std::filesystem::path& patcher,
                            const std::filesystem::path& keysDir,
                            const std::filesystem::path& liveUpk,
                            const std::wstring& extraArgs, DWORD waitMs) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(patcher) ||
        !std::filesystem::is_regular_file(keysDir / L"keys.txt") ||
        !std::filesystem::is_regular_file(liveUpk))
        return false;
    const auto stage = std::filesystem::path(liveUpk.wstring() + L".rocketswap_revert_stage");
    std::filesystem::remove(stage, ec);
    std::wstring command = L"\"" + patcher.wstring() + L"\" --input \"" + liveUpk.wstring() +
        L"\" --output \"" + stage.wstring() + L"\" --keys-dir \"" + keysDir.wstring() + L"\" " + extraArgs;
    STARTUPINFOW startup{sizeof(startup)}; startup.dwFlags = STARTF_USESHOWWINDOW; startup.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(patcher.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, patcher.parent_path().c_str(), &startup, &process)) {
        std::filesystem::remove(stage, ec); return false;
    }
    const DWORD wait = WaitForSingleObject(process.hProcess, waitMs);
    DWORD exitCode = 1; bool ok = false;
    if (wait == WAIT_OBJECT_0) { GetExitCodeProcess(process.hProcess, &exitCode); ok = (exitCode == 0); }
    else if (wait == WAIT_TIMEOUT) { TerminateProcess(process.hProcess, 124); WaitForSingleObject(process.hProcess, 2000); }
    CloseHandle(process.hThread); CloseHandle(process.hProcess);
    if (ok && MoveFileExW(stage.c_str(), liveUpk.c_str(),
                          MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    std::filesystem::remove(stage, ec);
    return false;
}

void CommitPendingWorkshopsIfReady(const backend::ServiceHub& hub) {
    if (!hub.workshop || !hub.game) return;
    hub.game->Refresh();
    const backend::GameStatus game = hub.game->Status();
    if (game.running || game.installPath.empty()) return;
    const std::string cooked = backend::workshop::PathToUtf8(
        backend::workshop::PathFromUtf8(game.installPath) / L"TAGame" / L"CookedPCConsole");
    int pendingCommitted = 0;
    const bool pendingOk = hub.workshop->InstallPending(cooked, &pendingCommitted);
    if (pendingCommitted > 0) {
        ui::LogInfo("Workshop", "Installed " + std::to_string(pendingCommitted) +
                                    " queued Workshop map(s) into Freeplay.");
    }
    if (!pendingOk && !hub.workshop->LastError().empty()) {
        ui::LogWarning("Workshop", hub.workshop->LastError());
    }
}

// Reverts every persistent Rocket League file modification RocketSwap applies so
// they are active only while the app is open — matching the title proxy, which
// stops on close. Force-arena visuals, arena team colours and car colours all
// bake into local packages, so without this they would keep working after the
// app is gone. Skipped while Rocket League is running (its files are locked and
// a live session must not be disturbed); the startup call then catches anything
// a crash or a mid-game close left applied.
bool RevertRocketSwapGameMods(backend::ServiceHub hub, const std::filesystem::path& assets,
                              bool restoreArenaColors = true) {
    if (!hub.game) return false;
    hub.game->Refresh();
    const backend::GameStatus game = hub.game->Status();
    if (game.running) return false;
    if (game.installPath.empty()) return true;
    bool ok = true;

    if (!ui::CustomTexturesPage::RestoreSessionTextures(assets, game.installPath)) {
        ok = false;
        ui::LogError("Texture restore", "Restore incomplete. Retry Restore in Custom Textures; backups were retained.");
    }

    const std::string cooked = game.installPath + "\\TAGame\\CookedPCConsole";
    const auto liveUpk = std::filesystem::u8path(game.installPath) / L"TAGame" /
                         L"CookedPCConsole" / L"TAGame.upk";
    const auto patcher = assets / L"tools" / L"car-colors" / L"runtime" /
                         L"rocketswap_car_colors_patcher.exe";
    const auto keys = assets / L"tools" / L"custom-textures";

    // Force local arena visual — pure file restore, fast.
    if (hub.workshop && hub.workshop->ArenaVisualActive(cooked))
        ok = hub.workshop->RestoreArenaVisuals(cooked) && ok;
    const auto matchMap = backend::RestoreMatchMap(assets, std::filesystem::u8path(game.installPath));
    if (!matchMap.first) { ok = false; ui::LogError("Match Map", matchMap.second); }

    wchar_t local[MAX_PATH]{};
    const bool haveLocal = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH) != 0;

    // One-time recovery of the old package-based arena implementation. The
    // proxy path never writes this package. Also recover when disabled.
    if (restoreArenaColors && haveLocal && !std::filesystem::exists(
        std::filesystem::path(local) / L"RocketSwapRS/arena-colors-original-v2.json") && !std::filesystem::exists(
        std::filesystem::path(local) / L"RocketSwapRS/arena-colors-original-v2.json.restored")) {
        const auto backup = std::filesystem::path(local) / L"RocketSwapRS" / L"arena-colors-stock.json";
        const std::wstring extra = L"--arena-backup \"" + backup.wstring() + L"\" --arena-restore-stock";
        if (std::filesystem::is_regular_file(backup) &&
            RunColorPatcherRestore(patcher, keys, liveUpk, extra, 120000)) {
            // Preserve the backup as recovery evidence, without repeating the
            // migration at every launch. Never archive it on a failed restore.
            const auto archived = std::filesystem::path(backup.wstring() + L".proxy-migrated");
            std::error_code ec;
            std::filesystem::rename(backup, archived, ec);
        } else if (std::filesystem::is_regular_file(backup)) {
            ok = false;
            ui::LogError("Arena colors", "Original arena colors could not be restored; the backup was retained.");
        }
    }

    const auto aerialTrainer = backend::RestoreAerialTrainer(assets);
    if (!aerialTrainer.first) { ok = false; ui::LogError("Aerial Trainer", aerialTrainer.second); }
    const auto customCars = backend::RestoreCustomCars(assets);
    if (!customCars.first) { ok = false; ui::LogError("Custom Cars", customCars.second); }
    const auto appearance = backend::RestoreAppearance(assets);
    if (!appearance.first) { ok = false; ui::LogError("Appearance", appearance.second); }
    const auto wheelTrim = backend::RestoreWheelTrim(assets);
    if (!wheelTrim.first) { ok = false; ui::LogError("Wheel Trim", wheelTrim.second); }

    const auto colors = backend::RestoreCarColors(game.installPath, assets);
    if (!colors.first) { ok = false; ui::LogError("Car Colors", colors.second); }
    return ok;
}

bool RestoreItemSwapsForSession(backend::ServiceHub hub, bool scheduleIfRunning) {
    if (!hub.game || !hub.swaps) return true;
    hub.game->Refresh();
    if (hub.game->Status().running) {
        if (!scheduleIfRunning) return false;
        const bool scheduled = hub.swaps->RestoreWhenGameCloses();
        if (scheduled)
            ui::LogInfo("Item swaps", "Original item files will be restored when Rocket League closes.");
        else
            ui::LogError("Item swaps", hub.swaps->LastError());
        return scheduled;
    }
    const bool restored = hub.swaps->RestoreSessionFiles();
    if (restored)
        ui::LogInfo("Item swaps", "Restored and verified the original item files.");
    else
        ui::LogError("Item swaps", hub.swaps->LastError());
    return restored;
}

}  // namespace

Application::Application() = default;
Application::~Application() {
    Shutdown();
}

std::string Application::LocateAssets() {
    const std::filesystem::path exeDir = ExecutableDirectory();
    // Staged next to the executable by the build, then a few developer-tree
    // fallbacks so running from the build directory works without a copy step.
    const std::filesystem::path candidates[] = {
        exeDir / "assets",
        exeDir / ".." / "assets",
        exeDir / ".." / ".." / "assets",
        exeDir / ".." / ".." / ".." / "assets",
        std::filesystem::current_path() / "assets",
    };
    for (const std::filesystem::path& candidate : candidates) {
        std::error_code ec;
        if (LooksLikeAssets(candidate)) {
            return Utf8Path(std::filesystem::weakly_canonical(candidate, ec));
        }
    }
    return Utf8Path(exeDir / "assets");
}

bool Application::Initialize() {
    ui::InitializeHelperErrors();
    if (RemoveRetiredSignIn() > 0)
        ui::LogInfo("Migration", "Removed the saved sign-in from earlier versions; RocketSwap no longer needs an account.");
    const LegacyCleanupResult legacyCleanup =
        CleanupLegacyCSharpInstall(ExecutableDirectory());
    if (legacyCleanup.detected) {
        ui::LogInfo("Migration", "Removed " + std::to_string(legacyCleanup.filesRemoved) +
                                     " legacy C# files and " +
                                     std::to_string(legacyCleanup.directoriesRemoved) +
                                     " legacy runtime folders.");
        if (legacyCleanup.failures) {
            ui::LogError("Migration", std::to_string(legacyCleanup.failures) +
                                          " legacy artifacts could not be removed.");
        }
    }
    assetsDir_ = LocateAssets();
    const auto pendingRepair = backend::ResumePendingHelperRepair();
    if (!pendingRepair.first) ui::LogError("Repair", pendingRepair.second);
    else if (!pendingRepair.second.empty()) ui::LogInfo("Repair", "Pending helper repair completed.");
    std::string recoveryError;
    if (!backend::EnsureSessionRecovery(recoveryError)) ui::LogError("Session cleanup", recoveryError);
    GameFpsOverlay::Instance().Initialize(std::filesystem::u8path(assetsDir_));
    WorkshopOverlay::Instance().Initialize(std::filesystem::u8path(assetsDir_));
    LoadPreferences(state_.preferences);
    state_.inventoryLaunchPromptSeen = state_.preferences.ownedInventorySynced;
    SetLanguage(state_.preferences.languageIndex);
    CleanupStaleProxyState(std::filesystem::u8path(assetsDir_));

    platform::WindowConfig config;
    config.title = L"RocketSwap";
    if (const auto icon = HolidayEvent::AppBranding().icon) {
        std::error_code icoEc;
        const auto seasonalIcon = std::filesystem::u8path(assetsDir_) / L"images" / icon;
        if (std::filesystem::is_regular_file(seasonalIcon, icoEc)) {
            config.iconPath = seasonalIcon.wstring();
        }
    }
    if (!window_.Create(config)) {
        MessageBoxW(nullptr, L"The application window could not be created.", L"RocketSwap",
                    MB_ICONERROR | MB_OK);
        return false;
    }

    if (!renderer_.Create(window_.handle())) {
        MessageBoxW(nullptr,
                    L"A Direct3D 11 device could not be created. Update your graphics driver "
                    L"and try again.",
                    L"RocketSwap", MB_ICONERROR | MB_OK);
        return false;
    }

    textures_.Initialize(renderer_.device());

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;   // layout is fully driven by our own state
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigInputTextCursorBlink = true;
    io.ConfigWindowsMoveFromTitleBarOnly = true;

    ImGui_ImplWin32_Init(window_.handle());
    ImGui_ImplDX11_Init(renderer_.device(), renderer_.context());
    imguiReady_ = true;

    std::string fontError;
    if (!type::LoadFonts(assetsDir_, &fontError, state_.preferences.customFontPath)) {
        if (!state_.preferences.customFontPath.empty()) {
            state_.preferences.customFontPath.clear();
            SavePreferences(state_.preferences);
            fontError.clear();
            if (ImGui::GetIO().Fonts != nullptr) {
                ImGui::GetIO().Fonts->Clear();
            }
            if (!type::LoadFonts(assetsDir_, &fontError)) {
                const std::wstring message(fontError.begin(), fontError.end());
                MessageBoxW(nullptr, message.c_str(), L"RocketSwap", MB_ICONERROR | MB_OK);
                return false;
            }
        } else {
            const std::wstring message(fontError.begin(), fontError.end());
            MessageBoxW(nullptr, message.c_str(), L"RocketSwap", MB_ICONERROR | MB_OK);
            return false;
        }
    }

    SyncThemeWithPreferences(/*force=*/true);

    backend_ = std::make_unique<backend::PlaceholderBackend>();
    quickChats_ = std::make_unique<backend::quickchat::Runtime>();
    if (NeedsFirstLaunchGameFolder()) {
        state_.page = PageId::Settings;
        state_.settings.sectionIndex = 1;
        state_.settings.folderSetupOpen = true;
    }
    RestoreAbandonedRankPatch(backend_->hub().game->Status());
    // Recover session-scoped arena/car-colour changes left by an earlier exit.
    // Custom decals persist until the user selects Restore on their page.
    // Swaps are session-scoped too. Recover anything left by a crash before
    // presenting a launch button, so a normal launch can never inherit them.
    RestoreItemSwapsForSession(backend_->hub(), /*scheduleIfRunning=*/false);
    if (!backend_->hub().game->Status().running) {
        const auto restored = backend::RestoreRuntimeSession();
        if (!restored.first) ui::LogError("Session cleanup", restored.second);
    }
    RevertRocketSwapGameMods(backend_->hub(), std::filesystem::u8path(assetsDir_));
    CommitPendingWorkshopsIfReady(backend_->hub());
    ui::LogInfo("Application", "RocketSwap started and backend services are ready.");
    const std::string previousExit = backend_->hub().game->Status().running ? "" : RocketLeagueExitDiagnostic(true);
    if (!previousExit.empty() && previousExit.find("exited normally") == std::string::npos)
        ui::LogError("Previous game session", previousExit);
    const auto& catalogItems = backend_->hub().items->All();
    const size_t imageCount = std::count_if(catalogItems.begin(), catalogItems.end(),
                                            [](const backend::Item& item) { return !item.iconPath.empty(); });
    ui::LogInfo("Catalog", std::to_string(catalogItems.size()) + " items loaded; " +
                              std::to_string(imageCount) + " item images matched.");
    shell_.Initialize(backend_->hub(), &state_, &textures_, &window_, assetsDir_, &renderer_);
    state_.availableUpdateVersion = UpdateService::CachedAvailableVersion();
    updateCheck_ = std::async(std::launch::async, UpdateService::Check);
    // Fetch or refresh the signed game keys in the background. Detached so that
    // closing RocketSwap never waits for the network; launch checks them again.
    std::thread([assets = std::filesystem::u8path(assetsDir_)] { update::EnsureGameKeys(assets); }).detach();
    SpecialTitles::Instance().Start();
    WorkshopOverlay::Instance().SetCatalog(backend_->hub().workshop);

    window_.onCloseRequested = [this]() {
        if (backend_) {
            backend_->hub().game->Refresh();
            if (backend_->hub().game->Status().running) {
                MessageBoxW(window_.handle(), L"Please close Rocket League first.", L"RocketSwap",
                            MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
                return false;
            }
        }
        if (backend::carColorsBusy.load()) {
            ui::PushToast(ui::ToastTone::Info, "Preparing car colors", "Please wait for preparation to finish before closing.");
            return false;
        }
        if (backend::arenaColorsBusy.load()) {
            ui::PushToast(ui::ToastTone::Info, "Preparing arena colors", "Please wait for preparation to finish before closing.");
            return false;
        }
        if (gameExitCleanupTask_.valid() &&
            gameExitCleanupTask_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            ui::PushToast(ui::ToastTone::Info, "Restoring session", "Please wait a moment while RocketSwap finishes restoring game files.");
            return false;
        }
        return true;
    };

    // Painting from the window procedure keeps the surface live while the user
    // drags an edge or the window is being moved between monitors.
    window_.onPaint = [this]() { RenderFrame(); };
    window_.onResize = [this](int width, int height) { renderer_.Resize(width, height); };
    window_.onDpiChanged = [this](float) { SyncThemeWithPreferences(/*force=*/true); };

    window_.Show(SW_SHOW);
    return true;
}

void Application::MonitorGameClose() {
    if (!backend_) return;
    if (state_.launch.closeRequested && !state_.launch.closing && !gameExitCleanupTask_.valid() &&
        !backend::arenaColorsBusy.load() && !backend::carColorsBusy.load() && !backend::launchPreparing.load()) {
        state_.launch.closeRequested = false;
        state_.launch.closing = true;
        closeToast_ = ui::PushProgressToast("Closing Rocket League", "Waiting for the game to save and exit before restoring the session.");
        const auto hub = backend_->hub();
        const auto assets = std::filesystem::u8path(assetsDir_);
        gameCloseTask_ = std::async(std::launch::async, [hub, assets]() -> GameCloseOutcome {
            GameCloseOutcome out;
            auto result = backend::RequestRocketLeagueClose();
            out.restorationAttempted = result.first;
            if (result.first) {
                bool swapsOk = false;
                result = backend::RestoreClosedGameSession([] { return ProcessRunning(L"RocketLeague.exe"); }, {
                    {"Item/title proxy", [hub] {
                        const bool ok = hub.titles->StopPreparedProxy();
                        return std::make_pair(ok, ok ? std::string{} : hub.titles->LastError());
                    }},
                    {"Name proxy", [assets] {
                        bool ok = RunHiddenCleanup(assets / L"tools/name-spoof/RocketSwap.NameSpoofBridge.exe", L"cleanup");
                        DWORD enabled = 0, size = sizeof(enabled);
                        const wchar_t* key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings";
                        const LSTATUS enabledStatus = RegGetValueW(HKEY_CURRENT_USER, key, L"ProxyEnable", RRF_RT_REG_DWORD, nullptr, &enabled, &size);
                        if (enabledStatus != ERROR_SUCCESS && enabledStatus != ERROR_FILE_NOT_FOUND) ok = false;
                        wchar_t server[4096]{}; size = sizeof(server);
                        const LSTATUS serverStatus = RegGetValueW(HKEY_CURRENT_USER, key, L"ProxyServer", RRF_RT_REG_SZ, nullptr, server, &size);
                        if (serverStatus != ERROR_SUCCESS && serverStatus != ERROR_FILE_NOT_FOUND) ok = false;
                        if (serverStatus == ERROR_SUCCESS && enabled &&
                            (wcsstr(server, L"127.0.0.1:8866") || wcsstr(server, L"localhost:8866"))) ok = false;
                        return std::make_pair(ok, ok ? std::string{} : "Proxy settings could not be restored. Retry Close; recovery files were retained.");
                    }},
                    {"Item swaps", [hub, &swapsOk] {
                        swapsOk = hub.swaps->RestoreSessionFiles();
                        return std::make_pair(swapsOk, swapsOk ? std::string{} : hub.swaps->LastError());
                    }},
                    {"Spawned inventory", [] { return backend::RestoreRuntimeSession(); }},
                    {"Game visuals", [hub, assets] {
                        const bool ok = RevertRocketSwapGameMods(hub, assets);
                        return std::make_pair(ok, ok ? std::string{} : "Some visuals could not be restored. Check Console and retry Close; backups were retained.");
                    }},
                    {"Intro branding", [hub] {
                        const bool ok = hub.launch->RestoreIntroBranding();
                        return std::make_pair(ok, ok ? std::string{} : hub.launch->LastError());
                    }},
                    {"Menu advertisement", [hub] {
                        const bool ok = hub.launch->RestoreMenuAdvertisement();
                        return std::make_pair(ok, ok ? std::string{} : hub.launch->LastError());
                    }}
                });
                out.swapsRestored = swapsOk;
            }
            out.ok = result.first;
            out.message = std::move(result.second);
            return out;
        });
    }
    if (!state_.launch.closing || !gameCloseTask_.valid() ||
        gameCloseTask_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    GameCloseOutcome outcome;
    try { outcome = gameCloseTask_.get(); }
    catch (...) { outcome.ok = false; outcome.message = "Windows could not finish closing Rocket League. Retry Close."; }
    if (outcome.restorationAttempted) sessionSwapsRestored_ = outcome.swapsRestored;
    backend_->hub().game->Refresh();
    // This close operation owns restoration, so the normal exit observer must
    // not run a second copy against the same backups in the next frame.
    if (outcome.restorationAttempted && !backend_->hub().game->Status().running) {
        gameStateKnown_ = true;
        gameWasRunning_ = false;
        backend::TickPlaytime(false);
    }
    ui::FinishProgressToast(closeToast_);
    closeToast_ = 0;
    state_.launch.closing = false;
    if (outcome.ok) {
        ui::LogInfo("Close", "Rocket League exited and its local session was restored.");
        ui::PushToast(ui::ToastTone::Success, "Rocket League closed", "Restored local inventory, visuals and proxy settings.");
    } else {
        ui::LogError("Close", outcome.message);
        ui::PushToast(ui::ToastTone::Error, "Close incomplete", outcome.message);
    }
}

void Application::MonitorGameEvents() {
    MonitorGameClose();
    if (gameExitCleanupTask_.valid()) {
        if (gameExitCleanupTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            GameExitCleanupOutcome out;
            try { out = gameExitCleanupTask_.get(); } catch (...) {}
            if (!out.diagnostic.empty()) {
                if (out.diagnostic.find("exited normally") != std::string::npos)
                    ui::LogInfo("Rocket League", out.diagnostic);
                else
                    ui::LogError("Rocket League", out.diagnostic);
            }
            sessionSwapsRestored_ = out.swapsRestored;
            if (!out.swapsRestored && !out.swapsError.empty())
                ui::LogError("Item swaps", out.swapsError);
            if (!out.runtimeRestored.first)
                ui::LogError("Session cleanup", out.runtimeRestored.second);
            if (!out.introOk && !out.introError.empty())
                ui::LogError("Intro branding", out.introError);
        }
        return;
    }
    if (state_.launch.closing) return;
    if (backend::arenaColorsBusy.load()) return;
    if (!backend_ || std::chrono::steady_clock::now() < nextGameCheck_) return;
    // Ordinary background checks stay inexpensive.
    nextGameCheck_ = std::chrono::steady_clock::now() +
        std::chrono::milliseconds(600);
    auto* game = backend_->hub().game;
    game->Refresh();
    const bool running = game->Status().running;
    if (running && state_.inventoryLaunchPromptSeen)
        state_.inventoryGameSeenRunning = true;
    backend::TickPlaytime(running);
    if (!gameStateKnown_) {
        gameStateKnown_ = true; gameWasRunning_ = running;
        if (running) {
            gameLogNotBefore_ = std::filesystem::file_time_type::clock::now() - std::chrono::seconds(5);
            ui::LogInfo("Rocket League", "Game process detected and running.");
        }
        return;
    }
    if (running == gameWasRunning_) return;
    gameWasRunning_ = running;
    if (running) {
        gameLogNotBefore_ = std::filesystem::file_time_type::clock::now() - std::chrono::seconds(5);
        ui::LogInfo("Rocket League", "Game process started. Waiting for the main menu.");
    } else {
        // Run post-exit file/helper restoration off the UI thread so closing
        // Rocket League never freezes the RocketSwap window.
        const auto hub = backend_->hub();
        const auto assets = std::filesystem::u8path(assetsDir_);
        const auto notBefore = gameLogNotBefore_;
        gameExitCleanupTask_ = std::async(std::launch::async, [hub, assets, notBefore]() -> GameExitCleanupOutcome {
            GameExitCleanupOutcome out;
            out.diagnostic = RocketLeagueExitDiagnostic(false, notBefore);
            out.swapsRestored = hub.swaps->RestoreSessionFiles();
            if (!out.swapsRestored) out.swapsError = hub.swaps->LastError();
            out.runtimeRestored = backend::RestoreRuntimeSession();
            // RocketSwap is still open, so keep the selected team-color package
            // active for another launch. It is restored during application shutdown.
            RevertRocketSwapGameMods(hub, assets, /*restoreArenaColors=*/false);
            CommitPendingWorkshopsIfReady(hub);
            out.introOk = hub.launch->RestoreIntroBranding();
            if (!out.introOk) out.introError = hub.launch->LastError();
            hub.launch->RestoreMenuAdvertisement();
            return out;
        });
    }
}

void Application::MonitorUpdateCheck() {
    if (updateCheckHandled_ || !updateCheck_.valid() ||
        updateCheck_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    updateCheckHandled_ = true;
    try {
        const UpdateCheckResult result = updateCheck_.get();
        if (!result.success) {
            ui::LogError("Updates", result.error);
            ui::PushToast(ui::ToastTone::Error, "Update check failed", result.error);
        } else if (result.updateAvailable) {
            state_.availableUpdateVersion = result.manifest.version;
            ui::LogInfo("Updates", "RocketSwap " + result.manifest.version + " is available.");
        } else {
            state_.availableUpdateVersion.clear();
            ui::LogInfo("Updates", std::string("RocketSwap ") +
                                      UpdateService::CurrentVersion() + " is up to date.");
        }
    } catch (const std::exception& error) {
        ui::LogError("Updates", error.what());
        ui::PushToast(ui::ToastTone::Error, "Update check failed", error.what());
    }
}

void Application::SyncThemeWithPreferences(bool force) {
    const float scale = window_.dpiScale() * state_.preferences.ScaleFactor();
    if (!force && state_.preferences.accentId == appliedAccent_ &&
        state_.preferences.surface == appliedSurface_ && scale == appliedScale_) {
        return;
    }
    appliedAccent_ = state_.preferences.accentId;
    appliedSurface_ = state_.preferences.surface;
    appliedScale_ = scale;

    const unsigned int presetAccent = theme::AccentById(state_.preferences.accentId).rgb;
    theme::Active().Rebuild(state_.preferences.surface, presetAccent, scale);
    theme::Active().motion().reduced = state_.preferences.reduceMotion || !window_.animationsEnabled();

    // Fonts are rasterised on demand at the scaled size, so changing the scale
    // needs no atlas rebuild.
    ImGui::GetStyle().FontScaleDpi = scale;
}

void Application::RenderFrame() {
    MonitorGameEvents();
    MonitorUpdateCheck();
    if (rendering_ || !imguiReady_ || !renderer_.valid() || window_.minimized()) {
        return;
    }

    // WM_PAINT and the resize timer can call the paint callback while Present()
    // is dispatching window messages. ImGui is not re-entrant, so never allow a
    // second frame to start until the current frame has completely finished.
    rendering_ = true;
    struct RenderGuard {
        bool& active;
        ~RenderGuard() { active = false; }
    } renderGuard{rendering_};

    theme::Active().motion().reduced = state_.preferences.reduceMotion || !window_.animationsEnabled();
    SyncThemeWithPreferences(/*force=*/false);

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    ui::anim::NewFrame(ImGui::GetIO().DeltaTime);
    const bool arenaBusy = backend::arenaColorsBusy.load();
    static unsigned int arenaProgress = 0;
    if (arenaBusy && !arenaProgress)
        arenaProgress = ui::PushProgressToast("Applying arena colors", "Preparing and verifying your colors.");
    if (!arenaBusy && arenaProgress) { ui::FinishProgressToast(arenaProgress); arenaProgress = 0; }
    const bool approvalPending = backend::certificateApprovalPending.load();
    static unsigned int approvalNotice = 0;
    if (approvalPending && !approvalNotice)
        approvalNotice = ui::PushProgressToast("Windows needs your approval",
            "Choose Yes when Windows asks to trust RocketSwap's certificate. Name Spoofing and Fake Friends need it. The question may be behind another window.");
    if (!approvalPending && approvalNotice) { ui::FinishProgressToast(approvalNotice); approvalNotice = 0; }
    ImGui::BeginDisabled(arenaBusy);
    shell_.Draw();
    ImGui::EndDisabled();

    ImGui::Render();
    renderer_.BeginFrame(theme::ToVec4(theme::C().canvas));
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    renderer_.Present(/*vsync=*/true);
}

int Application::Run() {
    if (!Initialize()) {
        Shutdown();
        return 1;
    }
    backend::InstallDiagnosticContextProviders();
    std::string savedAccent = state_.preferences.accentId;
    std::string savedCustomFont = state_.preferences.customFontPath;
    int savedBackground = state_.preferences.animatedBackground;
    bool savedPresencePreference=state_.preferences.discordRichPresence;
    bool savedCertificatePreference=state_.preferences.automaticCertificateRemoval;
    auto nextBackgroundFrame = std::chrono::steady_clock::time_point{};
    bool launchUninstaller = false;
    while (window_.PumpMessages()) {
        if (state_.settings.uninstallRequested) {
            state_.settings.uninstallRequested = false;
            if (!backend::launchPreparing.load() && window_.onCloseRequested()) {
                launchUninstaller = true;
                break;
            }
        }
        // Error reports read the game folder from this copy, never from the UI state.
        if (backend_ && backend_->hub().game) backend::SetDiagnosticGameRoot(backend_->hub().game->Status().installPath);
        // Presence is a background service, not a drawing feature. Starting
        // minimized or minimizing after toggling it must not skip activation.
        discordPresence_.SetEnabled(state_.preferences.discordRichPresence);
        if (savedCustomFont != state_.preferences.customFontPath) {
            std::string fontErr;
            if (!type::ReloadFonts(assetsDir_, state_.preferences.customFontPath, &fontErr)) {
                if (!savedCustomFont.empty() &&
                    type::ReloadFonts(assetsDir_, savedCustomFont, nullptr)) {
                    state_.preferences.customFontPath = savedCustomFont;
                } else {
                    state_.preferences.customFontPath.clear();
                    type::ReloadFonts(assetsDir_, {}, nullptr);
                }
                ui::PushToast(ui::ToastTone::Error, "Custom font",
                              fontErr.empty() ? "Could not load the selected font." : fontErr.c_str());
            } else if (!state_.preferences.customFontPath.empty()) {
                ui::PushToast(ui::ToastTone::Success, "Custom font", "Font applied.");
            } else {
                ui::PushToast(ui::ToastTone::Success, "Custom font", "Default Inter font restored.");
            }
            SavePreferences(state_.preferences);
            savedCustomFont = state_.preferences.customFontPath;
        }
        if(savedPresencePreference!=state_.preferences.discordRichPresence
            || savedCertificatePreference!=state_.preferences.automaticCertificateRemoval
            || savedAccent != state_.preferences.accentId
            || savedBackground != state_.preferences.animatedBackground) {
            SavePreferences(state_.preferences);
            savedAccent = state_.preferences.accentId;
            savedBackground = state_.preferences.animatedBackground;
            savedPresencePreference=state_.preferences.discordRichPresence;
            savedCertificatePreference=state_.preferences.automaticCertificateRemoval;
        }
        ui::PollHelperErrors();
        GameFpsOverlay::Instance().Tick();
        MonitorGameEvents();
        std::filesystem::path workshopCookedDir;
        bool workshopGameRunning = false;
        if (backend_ && backend_->hub().game) {
            const backend::GameStatus gs = backend_->hub().game->Status();
            workshopGameRunning = gs.running;
            if (!gs.installPath.empty()) {
                workshopCookedDir =
                    std::filesystem::u8path(gs.installPath) / L"TAGame" / L"CookedPCConsole";
            }
        }
        WorkshopOverlay::Instance().Tick(workshopCookedDir, workshopGameRunning);
        if (app::ConsumeWindowAttention()) {
            state_.Navigate(app::PageId::Launch);
            const HWND hwnd = window_.handle();
            if (hwnd != nullptr) {
                if (IsIconic(hwnd)) {
                    ShowWindow(hwnd, SW_RESTORE);
                }
                BringWindowToTop(hwnd);
                if (!SetForegroundWindow(hwnd)) {
                    const HWND fg = GetForegroundWindow();
                    const DWORD fgThread = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
                    const DWORD curThread = GetCurrentThreadId();
                    if (fgThread != 0 && fgThread != curThread &&
                        AttachThreadInput(curThread, fgThread, TRUE)) {
                        BringWindowToTop(hwnd);
                        SetForegroundWindow(hwnd);
                        AttachThreadInput(curThread, fgThread, FALSE);
                    }
                    if (GetForegroundWindow() != hwnd) {
                        FLASHWINFO fi{};
                        fi.cbSize = sizeof(fi);
                        fi.hwnd = hwnd;
                        fi.dwFlags = FLASHW_ALL | FLASHW_TIMERNOFG;
                        fi.uCount = 5;
                        FlashWindowEx(&fi);
                    }
                }
            }
        }
        if (window_.minimized()) {
            // Keep the game-only overlays alive while RocketSwap is minimized.
            const DWORD idleWait =
                WorkshopOverlay::Instance().IsOpen() ? 8 : (workshopGameRunning ? 25 : 100);
            MsgWaitForMultipleObjects(0, nullptr, FALSE, idleWait, QS_ALLINPUT);
            continue;
        }
        const bool focused = GetForegroundWindow() == window_.handle();
        if (!focused) {
            // Throttle D3D11 redraws while unfocused so the animated UI does not
            // compete with Rocket League's GPU/DWM frame pacing.
            const auto interval = gameWasRunning_
                ? std::chrono::milliseconds(250)
                : std::chrono::milliseconds(100);
            const auto now = std::chrono::steady_clock::now();
            if (now < nextBackgroundFrame) {
                const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                    nextBackgroundFrame - now).count();
                const DWORD waitMs = static_cast<DWORD>(std::clamp<long long>(remaining, 1, 100));
                MsgWaitForMultipleObjects(0, nullptr, FALSE, waitMs, QS_ALLINPUT);
                continue;
            }
            nextBackgroundFrame = now + interval;
        } else {
            nextBackgroundFrame = std::chrono::steady_clock::time_point{};
        }
        RenderFrame();
    }
    Shutdown();
    return launchUninstaller ? uninstall::Requested : 0;
}

void Application::Shutdown() {
    backend::certificateApprovalAbandoned.store(true);
    if (gameCloseTask_.valid()) gameCloseTask_.wait();
    if (gameExitCleanupTask_.valid()) gameExitCleanupTask_.wait();
    quickChats_.reset();
    backend::SavePlaytime();
    // Retract the Discord Rich Presence (including the "Join the Discord" button)
    // as soon as RocketSwap starts closing, so the advertisement does not linger
    // on the user's profile after the app is gone.
    discordPresence_.SetEnabled(false);
    SpecialTitles::Instance().Stop();
    {
        std::string rlbotErr;
        backend::RLBotRunner::Instance().StopMatch(rlbotErr);
    }
    WorkshopOverlay::Instance().SetCatalog(nullptr);
    WorkshopOverlay::Instance().Shutdown();
    GameFpsOverlay::Instance().Shutdown();
    SavePreferences(state_.preferences);
    shell_.Shutdown();
    if (imguiReady_) {
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        imguiReady_ = false;
    }
    // Restore the title proxy's hosts-file + certificate changes on close so a
    // later *normal* Rocket League launch (without RocketSwap running) fetches the
    // real title catalog. Previously the managed config.psynet.gg redirect lingered
    // after the app closed and Rocket League kept showing the swapped title until
    // RocketSwap was reopened (whose ctor runs the same cleanup).
    if (backend_) {
        // Revert session-scoped arena/car-colour changes. Custom decals remain
        // applied until the user explicitly restores them in Custom Textures.
        backend_->hub().game->Refresh();
        const bool gameRunning = backend_->hub().game->Status().running;
        RestoreItemSwapsForSession(backend_->hub(), /*scheduleIfRunning=*/gameRunning);
        RevertRocketSwapGameMods(backend_->hub(), std::filesystem::u8path(assetsDir_));
        if (!gameRunning && !backend_->hub().launch->RestoreIntroBranding())
            ui::LogError("Intro branding", backend_->hub().launch->LastError());
        if (!gameRunning) backend_->hub().launch->RestoreMenuAdvertisement();
        backend_->hub().titles->StopPreparedProxy();
        if (!gameRunning) {
            const auto restored = backend::RestoreRuntimeSession();
            if (!restored.first) ui::LogError("Session cleanup", restored.second);
        }
    }
    backend_.reset();
    textures_.Shutdown();
    renderer_.Destroy();
    window_.Destroy();
}

}  // namespace rs::app
