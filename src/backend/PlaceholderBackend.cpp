// Demonstration data for the stage-one UI.
//
// Everything here is static sample content so the interface can be designed,
// reviewed and resized against realistic volumes. No file is read, no process
// is inspected and no network call is made. Each service is a straight
// implementation of its contract in backend/Services.h, so swapping in the
// real system later is a registration change.
#include "backend/Services.h"
#include "backend/PreparedConfigFile.h"
#include "backend/SessionFailure.h"
#include "backend/InventoryArmFailure.h"
#include "backend/SaveHelperVersion.h"
#include "backend/LobbyBackgrounds.h"
#include "backend/MenuCustomization.h"
#include "backend/NativeAvatar.h"
#include "backend/Appearance.h"
#include "backend/AerialTrainer.h"
#include "backend/CustomCars.h"
#include "backend/WheelTrim.h"
#include "backend/NativeUnderglow.h"
#include "backend/NativePing.h"
#include "backend/NativeInventory.h"
#include "backend/TrackerPreference.h"
#include "backend/CatalogPaintability.h"
#include "backend/RankLaunchConfig.h"
#include "backend/MenuTickerRevision.h"
#include "backend/HelperLaunchError.h"
#include "backend/GameInstallPath.h"
#include "backend/EpicGameInstall.h"
#include "app/HolidayEvent.h"
#include "ui/ConsoleLog.h"
#include "ui/PublicError.h"
#include "backend/PreparedIntroCache.h"
#include "backend/InventoryErrors.h"
#include "backend/LaunchSupport.h"
#include "backend/LaunchPreparation.h"
#include "backend/NameHelperStart.h"
#include "backend/LauncherSelection.h"
#include "backend/SaveProfiles.h"
#include "backend/TrackerRuntime.h"
#include "backend/WorkshopNative.h"
#include "backend/WorkshopSlots.h"

#include <algorithm>
#include <atomic>
#include <array>
#include <chrono>
#include <cctype>
#include <cwctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include <nlohmann/json.hpp>

#include <windows.h>
#include <objbase.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <tlhelp32.h>

namespace rs::backend {
namespace {

std::filesystem::path ExecutableFolder() {
    wchar_t path[32768]{};
    GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    return std::filesystem::path(path).parent_path();
}
std::wstring Wide(const std::string& value);
std::string Narrow(const std::wstring& value);
bool ProcessRunning(const wchar_t* executable);
std::wstring QuoteArgument(const std::wstring& value);

std::string RunCapturedTool(const std::filesystem::path& executable,
                            const std::wstring& arguments, DWORD timeout,
                            std::string& error) {
    error.clear();
    // Save-changing commands stop when the installed save helper is from a
    // different release (RS-S05). Read-only listings still run.
    if (executable.filename() == L"RocketSwap.SaveDataBridge.exe" &&
        arguments.find(L"--apply") != std::wstring::npos) {
        if (const auto block = SaveHelperVersionBlock(executable)) { error = *block; return {}; }
    }
    DWORD binaryType = 0;
    if (!GetBinaryTypeW(executable.c_str(), &binaryType)) {
        // Report 33: a security app holding the file open or quarantining it
        // fails here too. A present file with a Windows error is a launch block.
        const DWORD code = GetLastError();
        std::error_code ec;
        if (code != 0 && code != ERROR_BAD_EXE_FORMAT && std::filesystem::is_regular_file(executable, ec)) {
            error = HelperLaunchError(code) + "\nTechnical cause:\nstage=helper_check api=GetBinaryTypeW helper=" +
                    Narrow(executable.stem().wstring()) + " win32=" + std::to_string(code);
            return {};
        }
        error = "The inventory helper is missing or is not a complete 64-bit Windows program. Repair the application files. [RS-I05]\n"
                "Technical cause:\nstage=helper_check api=GetBinaryTypeW win32=" + std::to_string(code);
        return {};
    }
    if (binaryType != SCS_64BIT_BINARY) {
        error = "The inventory helper is missing or is not a complete 64-bit Windows program. Repair the application files. [RS-I05]";
        return {};
    }
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE readPipe = nullptr, writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &security, 0)) {
        error = "The local data reader could not open."; return {};
    }
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW startup{}; startup.cb = sizeof(startup); startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = writePipe; startup.hStdError = writePipe;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION process{};
    std::wstring command = QuoteArgument(executable) + L" " + arguments;
    if(executable.filename()==L"RocketSwap.SaveDataBridge.exe")command+=SaveProfileArguments();
    const BOOL started = CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW, nullptr, executable.parent_path().c_str(),
                                        &startup, &process);
    const DWORD startError = started ? 0 : GetLastError();
    CloseHandle(writePipe);
    if (!started) {
        CloseHandle(readPipe);
        error = HelperLaunchError(startError) + "\nTechnical cause:\nThe local data reader could not start. stage=helper_start api=CreateProcessW helper=" +
                Narrow(executable.stem().wstring()) + " win32=" + std::to_string(startError);
        return {};
    }
    std::string output; char buffer[4096]; DWORD read = 0;
    const ULONGLONG deadline = GetTickCount64() + timeout;
    bool timedOut = false;
    for (;;) {
        DWORD available = 0;
        while (output.size() < 4 * 1024 * 1024 &&
               PeekNamedPipe(readPipe, nullptr, 0, nullptr, &available, nullptr) && available > 0) {
            const DWORD request = std::min<DWORD>(available, sizeof(buffer));
            if (!ReadFile(readPipe, buffer, request, &read, nullptr) || read == 0) break;
            output.append(buffer, read);
        }
        if (WaitForSingleObject(process.hProcess, 25) == WAIT_OBJECT_0) break;
        if (GetTickCount64() >= deadline) {
            timedOut = true; TerminateProcess(process.hProcess, 1);
            WaitForSingleObject(process.hProcess, 2000); break;
        }
    }
    for (;;) {
        DWORD available = 0;
        if (!PeekNamedPipe(readPipe, nullptr, 0, nullptr, &available, nullptr) || available == 0) break;
        const DWORD request = std::min<DWORD>(available, sizeof(buffer));
        if (!ReadFile(readPipe, buffer, request, &read, nullptr) || read == 0) break;
        output.append(buffer, read);
    }
    DWORD exitCode = 1; GetExitCodeProcess(process.hProcess, &exitCode);
    CloseHandle(readPipe); CloseHandle(process.hThread); CloseHandle(process.hProcess);
    if (timedOut) { error = "Reading local data timed out."; return {}; }
    if (exitCode != 0) {
        error = InventoryFailure(output);
        return {};
    }
    return output;
}

// Load the proven C# title-catalog engine into RocketSwap.exe through the
// supported .NET hosting API.  This preserves the old implementation without
// spawning, elevating, or showing a second executable at launch time.
using hostfxr_handle = void*;
using hostfxr_initialize_fn = int(__cdecl*)(const wchar_t*, const void*, hostfxr_handle*);
using hostfxr_initialize_command_fn = int(__cdecl*)(int, const wchar_t**, const void*, hostfxr_handle*);
using hostfxr_get_delegate_fn = int(__cdecl*)(hostfxr_handle, int, void**);
using hostfxr_close_fn = int(__cdecl*)(hostfxr_handle);
using load_assembly_fn = int(__cdecl*)(const wchar_t*, const wchar_t*, const wchar_t*,
                                       const wchar_t*, void*, void**);
using title_bridge_fn = int(__cdecl*)(const wchar_t*);
using live_spawn_bridge_fn = int(__cdecl*)(const wchar_t*, wchar_t*, int);
using title_error_bridge_fn = int(__cdecl*)(wchar_t*, int);
struct hostfxr_init_params { size_t size; const wchar_t* host_path; const wchar_t* dotnet_root; };

struct TitleRuntime {
    HMODULE module{};
    title_bridge_fn start{};
    title_bridge_fn cleanup{};
    live_spawn_bridge_fn spawnLive{};
    live_spawn_bridge_fn repair{};
    title_error_bridge_fn lastError{};
    std::string error;
};

std::string HelperRuntimeDiagnostic(int index);
void LogTitleRuntime(const std::string& message) {
    if (message != "In-process title runtime loaded.")
        rs::ui::LogErrorDetailed("Items and titles",
            "Items and titles could not start. Restart RocketSwap and retry. [RS-H01]", message);
}

TitleRuntime& InProcessTitleRuntime() {
    static TitleRuntime runtime;
    static std::once_flag once;
    std::call_once(once, [&] {
        const auto folder = ExecutableFolder() / L"assets" / L"tools" / L"title-proxy";
        const auto hostfxr = folder / L"hostfxr.dll";
        const auto config = folder / L"RocketSwap.TitleProxyHost.runtimeconfig.json";
        const auto assembly = folder / L"RocketSwap.TitleProxyHost.dll";
        runtime.module = LoadLibraryW(hostfxr.c_str());
        if (!runtime.module) { runtime.error = "The embedded .NET title runtime is missing."; LogTitleRuntime(runtime.error); return; }
        const auto initialize = reinterpret_cast<hostfxr_initialize_fn>(GetProcAddress(runtime.module, "hostfxr_initialize_for_runtime_config"));
        const auto initializeCommand = reinterpret_cast<hostfxr_initialize_command_fn>(GetProcAddress(runtime.module, "hostfxr_initialize_for_dotnet_command_line"));
        const auto getDelegate = reinterpret_cast<hostfxr_get_delegate_fn>(GetProcAddress(runtime.module, "hostfxr_get_runtime_delegate"));
        const auto close = reinterpret_cast<hostfxr_close_fn>(GetProcAddress(runtime.module, "hostfxr_close"));
        if (!initialize || !initializeCommand || !getDelegate || !close) { runtime.error = "The embedded title runtime is incompatible."; LogTitleRuntime(runtime.error); return; }
        hostfxr_handle context{};
        const auto hostPath = ExecutableFolder() / L"RocketSwap.exe";
        const hostfxr_init_params parameters{sizeof(hostfxr_init_params), hostPath.c_str(), folder.c_str()};
        const wchar_t* runtimeArguments[] = {assembly.c_str()};
        const int initializeResult = initializeCommand(1, runtimeArguments, &parameters, &context);
        if (initializeResult != 0 || !context) {
            std::ostringstream detail; detail << "The embedded title runtime could not initialize (0x"
                                              << std::hex << static_cast<unsigned int>(initializeResult) << ").";
            runtime.error = detail.str(); LogTitleRuntime(runtime.error); return;
        }
        void* loader{};
        // hdt_load_assembly_and_get_function_pointer = 5
        if (getDelegate(context, 5, &loader) != 0 || !loader) {
            close(context); runtime.error = "The title bridge loader is unavailable."; LogTitleRuntime(runtime.error); return;
        }
        const auto load = reinterpret_cast<load_assembly_fn>(loader);
        const auto unmanagedOnly = reinterpret_cast<const wchar_t*>(static_cast<intptr_t>(-1));
        void* start{}; void* cleanup{};
        const wchar_t* type = L"RocketSwap.NativeTitleProxyBridge, RocketSwap.TitleProxyHost";
        const int startResult = load(assembly.c_str(), type, L"StartTitleProxy", unmanagedOnly, nullptr, &start);
        const int cleanupResult = load(assembly.c_str(), type, L"CleanupTitleProxy", unmanagedOnly, nullptr, &cleanup);
        void* spawnLive{};
        load(assembly.c_str(), type, L"SpawnLiveItems", unmanagedOnly, nullptr, &spawnLive);
        void* lastError{};
        load(assembly.c_str(), type, L"GetTitleProxyLastError", unmanagedOnly, nullptr, &lastError);
        void* repair{};
        load(assembly.c_str(), type, L"RepairTitleProxy", unmanagedOnly, nullptr, &repair);
        close(context);
        if (startResult != 0 || cleanupResult != 0 || !start || !cleanup) {
            runtime.error = "The in-process title bridge could not be loaded."; LogTitleRuntime(runtime.error); return;
        }
        runtime.start = reinterpret_cast<title_bridge_fn>(start);
        runtime.cleanup = reinterpret_cast<title_bridge_fn>(cleanup);
        runtime.spawnLive = reinterpret_cast<live_spawn_bridge_fn>(spawnLive);
        runtime.lastError = reinterpret_cast<title_error_bridge_fn>(lastError);
        runtime.repair = reinterpret_cast<live_spawn_bridge_fn>(repair);
        rs::ui::SetHelperDetailProvider(&HelperRuntimeDiagnostic);
        LogTitleRuntime("In-process title runtime loaded.");
    });
    return runtime;
}

std::string HelperRuntimeDiagnostic(int index) {
    if (index != 0) return {};
    auto& runtime = InProcessTitleRuntime();
    wchar_t detail[2048]{};
    if (runtime.lastError) runtime.lastError(detail, static_cast<int>(std::size(detail)));
    return detail[0] ? Narrow(detail) : runtime.error;
}

// ---------------------------------------------------------------------------
// Item catalogue
// ---------------------------------------------------------------------------

struct ItemSeed {
    const char* name;
    Rarity rarity;
    const char* series;
    bool hasIcon;
};

// `hasIcon` marks the entries with artwork bundled under assets/images/items.
// The rest fall back to the generated tile, which is exactly what happens in
// production when an icon has not been extracted yet.
constexpr ItemSeed kBodies[] = {
    {"Octane", Rarity::Common, "Base", true},
    {"Fennec", Rarity::Import, "Totally Awesome Crate", true},
    {"Dominus", Rarity::Common, "Supersonic Fury", true},
    {"Breakout", Rarity::Common, "Base", true},
    {"Takumi", Rarity::Common, "Base", true},
    {"Nimbus", Rarity::Import, "Nitro Crate", true},
    {"Insidio", Rarity::Import, "Turbo Crate", true},
    {"Werewolf", Rarity::Import, "Elevation Crate", true},
    {"Ronin", Rarity::Import, "Overdrive Crate", true},
    {"Endo", Rarity::Import, "Champions Series 3", true},
    {"Merc", Rarity::Common, "Base", true},
    {"Road Hog", Rarity::Common, "Base", true},
    {"Venom", Rarity::Common, "Base", true},
    {"Diestro", Rarity::Import, "Impact Series", true},
    {"Aftershock", Rarity::Common, "Supersonic Fury", true},
    {"Cyclone", Rarity::Import, "Velocity Crate", true},
    {"Guardian GXT", Rarity::Import, "Vindicator Series", true},
    {"Mudcat GXT", Rarity::Import, "Player's Choice", true},
    {"Batmobile (2016)", Rarity::Limited, "DC Super Heroes", true},
    {"Batmobile (1989)", Rarity::Limited, "DC Super Heroes", true},
    {"Animus GP", Rarity::Import, "Accelerator Crate", true},
    {"Artemis", Rarity::Import, "Triumph Series", true},
    {"Bone Shaker", Rarity::Limited, "Hot Wheels", true},
    {"JÃ¤ger 619 RS", Rarity::Import, "Impact Series", false},
    {"Marauder", Rarity::Rare, "Revenge of the Battle-Cars", false},
    {"Maverick G1", Rarity::Import, "Turbo Crate", false},
    {"Mantis", Rarity::Import, "Nitro Crate", false},
    {"Centio V17", Rarity::Import, "Velocity Crate", false},
    {"Twinzer", Rarity::Rare, "Champions Series 4", false},
    {"Paladin", Rarity::Rare, "Nitro Crate", false},
    {"Gizmo", Rarity::Common, "Base", false},
    {"Backfire", Rarity::Common, "Base", false},
    {"Hotshot", Rarity::Common, "Base", false},
    {"Scarab", Rarity::Common, "Base", false},
    {"X-Devil Mk2", Rarity::Common, "Base", false},
    {"Samurai", Rarity::Import, "Player's Choice", false},
    {"Tygris", Rarity::Import, "Ferocity Crate", false},
    {"Peregrine TT", Rarity::Import, "Momentum Series", false},
};

constexpr ItemSeed kWheels[] = {
    {"Zomba", Rarity::BlackMarket, "Nitro Crate", true},
    {"Draco", Rarity::BlackMarket, "Champions Series 3", true},
    {"Dieci", Rarity::VeryRare, "Champions Series 1", true},
    {"Chrono", Rarity::VeryRare, "Accelerator Crate", true},
    {"Alchemist", Rarity::VeryRare, "Turbo Crate", true},
    {"Nipper", Rarity::Rare, "Champions Series 2", true},
    {"Stern", Rarity::Rare, "Velocity Crate", true},
    {"Tunica", Rarity::VeryRare, "Elevation Crate", true},
    {"Falco", Rarity::VeryRare, "Vindicator Series", true},
    {"Fireplug", Rarity::Rare, "Nitro Crate", true},
    {"Neptune", Rarity::VeryRare, "Overdrive Crate", true},
    {"Photon", Rarity::VeryRare, "Impact Series", true},
    {"Reactor", Rarity::Rare, "Champions Series 4", true},
    {"Spiralis", Rarity::BlackMarket, "Triumph Series", true},
    {"Voltaic", Rarity::VeryRare, "Ferocity Crate", true},
    {"Yuzo", Rarity::VeryRare, "Player's Choice", true},
    {"Cephalo", Rarity::VeryRare, "Momentum Series", true},
    {"Lowrider", Rarity::Rare, "Base", true},
    {"Cristiano", Rarity::Limited, "Football Collection", true},
    {"Almas", Rarity::Rare, "Turbo Crate", true},
    {"Apex", Rarity::Exotic, "Season Reward", true},
    {"Sun Ray", Rarity::VeryRare, "Velocity Crate", false},
    {"Black Rose", Rarity::VeryRare, "Elevation Crate", false},
    {"Gaiden", Rarity::VeryRare, "Ferocity Crate", false},
    {"Hypnotik", Rarity::VeryRare, "Nitro Crate", false},
    {"Infinium", Rarity::VeryRare, "Champions Series 3", false},
    {"Mountaineer", Rarity::Rare, "Base", false},
    {"OEM", Rarity::Common, "Base", false},
    {"Rat Rod", Rarity::Rare, "Impact Series", false},
    {"Servergeddon", Rarity::VeryRare, "Player's Choice", false},
    {"Shuriken", Rarity::Rare, "Overdrive Crate", false},
    {"Tachyon", Rarity::VeryRare, "Accelerator Crate", false},
    {"Trahere", Rarity::Rare, "Triumph Series", false},
    {"Veloce", Rarity::VeryRare, "Momentum Series", false},
    {"Werewolf", Rarity::VeryRare, "Elevation Crate", false},
};

constexpr ItemSeed kBoosts[] = {
    {"Standard", Rarity::Common, "Base", true},
    {"Nitrous", Rarity::Rare, "Base", true},
    {"Battle-Stars", Rarity::VeryRare, "Champions Series 1", true},
    {"Toon Sketch", Rarity::Import, "Player's Choice", true},
    {"Sacred", Rarity::VeryRare, "Elevation Crate", true},
    {"Cirrus", Rarity::Rare, "Nitro Crate", true},
    {"Flamethrower", Rarity::VeryRare, "Overdrive Crate", true},
    {"Datastream", Rarity::VeryRare, "Champions Series 4", true},
    {"Accelerato", Rarity::Rare, "Accelerator Crate", true},
    {"Aerated", Rarity::Rare, "Turbo Crate", true},
    {"Ambustion", Rarity::VeryRare, "Ferocity Crate", true},
    {"Anispray", Rarity::Rare, "Player's Choice", true},
    {"Artesian", Rarity::Rare, "Triumph Series", true},
    {"Autumn", Rarity::Rare, "Seasonal", true},
    {"Bandwidth", Rarity::VeryRare, "Momentum Series", true},
    {"Bassline", Rarity::VeryRare, "Velocity Crate", true},
    {"Beast Mode", Rarity::VeryRare, "Impact Series", true},
    {"Bee Hive", Rarity::Rare, "Vindicator Series", true},
    {"Bladeblast", Rarity::VeryRare, "Champions Series 2", true},
    {"Hellfire", Rarity::VeryRare, "Turbo Crate", false},
    {"Party Time", Rarity::Rare, "Seasonal", false},
    {"Streamline", Rarity::VeryRare, "Nitro Crate", false},
    {"Nice Shot", Rarity::Rare, "Champions Series 3", false},
    {"Trigon", Rarity::VeryRare, "Elevation Crate", false},
    {"Sub-Zero", Rarity::VeryRare, "Overdrive Crate", false},
    {"Yuzo", Rarity::VeryRare, "Player's Choice", false},
    {"Neuro-Agitator", Rarity::VeryRare, "Ferocity Crate", false},
    {"Wet Paint", Rarity::VeryRare, "Momentum Series", false},
};

constexpr ItemSeed kDecals[] = {
    {"20XX", Rarity::VeryRare, "Champions Series 3", true},
    {"Dissolver", Rarity::VeryRare, "Champions Series 2", true},
    {"Distortion", Rarity::VeryRare, "Turbo Crate", true},
    {"Interstellar", Rarity::BlackMarket, "Accelerator Crate", true},
    {"Labyrinth", Rarity::BlackMarket, "Nitro Crate", true},
    {"Mainframe", Rarity::BlackMarket, "Velocity Crate", true},
    {"Parallax", Rarity::BlackMarket, "Elevation Crate", true},
    {"Slipstream", Rarity::BlackMarket, "Overdrive Crate", true},
    {"Tidal Stream", Rarity::BlackMarket, "Impact Series", true},
    {"Trigon", Rarity::BlackMarket, "Ferocity Crate", true},
    {"Wet Paint", Rarity::BlackMarket, "Champions Series 4", true},
    {"Sun Damaged", Rarity::VeryRare, "Triumph Series", false},
    {"Hearts", Rarity::VeryRare, "Seasonal", false},
    {"Hexed", Rarity::BlackMarket, "Momentum Series", false},
    {"Bubbly", Rarity::BlackMarket, "Player's Choice", false},
    {"Chameleon", Rarity::BlackMarket, "Vindicator Series", false},
    {"Fire God", Rarity::BlackMarket, "Turbo Crate", false},
    {"Glorifier", Rarity::BlackMarket, "Nitro Crate", false},
    {"Heatwave", Rarity::BlackMarket, "Elevation Crate", false},
    {"Roll Cage", Rarity::VeryRare, "Base", false},
    {"Stripes", Rarity::Uncommon, "Base", false},
    {"Flames", Rarity::Uncommon, "Base", false},
};

constexpr ItemSeed kToppers[] = {
    {"1D20", Rarity::Rare, "Player's Choice", true},
    {"Accordion", Rarity::Rare, "Ferocity Crate", true},
    {"Alarm Clock", Rarity::Rare, "Turbo Crate", true},
    {"Alicorn", Rarity::VeryRare, "Elevation Crate", true},
    {"Alpinist", Rarity::Rare, "Momentum Series", true},
    {"Angel Wings", Rarity::VeryRare, "Champions Series 4", true},
    {"Animal Capsule", Rarity::Rare, "Impact Series", true},
    {"Antlers", Rarity::Rare, "Seasonal", true},
    {"Fez", Rarity::Rare, "Base", true},
    {"Halo", Rarity::VeryRare, "Champions Series 1", true},
    {"Party Hat", Rarity::Rare, "Seasonal", true},
    {"Pirate's Hat", Rarity::Rare, "Base", true},
    {"Rhino Horns", Rarity::Rare, "Nitro Crate", true},
    {"Sombrero", Rarity::Rare, "Base", true},
    {"Top Hat", Rarity::Rare, "Base", true},
    {"Traffic Cone", Rarity::Rare, "Base", true},
    {"Ushanka", Rarity::Rare, "Base", false},
    {"Sun Hat", Rarity::Rare, "Seasonal", false},
    {"Chef Hat", Rarity::Rare, "Base", false},
    {"Cowboy Hat", Rarity::Rare, "Base", false},
    {"Crown", Rarity::VeryRare, "Season Reward", false},
    {"Deadmau5", Rarity::Limited, "Collaboration", false},
    {"Biker Cap", Rarity::Rare, "Overdrive Crate", false},
    {"Space Helmet", Rarity::VeryRare, "Velocity Crate", false},
};

constexpr ItemSeed kAntennas[] = {
    {"8-Ball", Rarity::Rare, "Base", true},
    {"A.M.R", Rarity::Rare, "Player's Choice", true},
    {"Aether", Rarity::VeryRare, "Champions Series 2", true},
    {"Afterclapp", Rarity::Rare, "Collaboration", true},
    {"AK", Rarity::Rare, "Collaboration", true},
    {"Albania", Rarity::Common, "Country Flags", true},
    {"Algeria", Rarity::Common, "Country Flags", true},
    {"Alien", Rarity::Rare, "Base", true},
    {"Balloon Dog", Rarity::Rare, "Seasonal", true},
    {"Candy Corn", Rarity::Rare, "Seasonal", false},
    {"Cherry Blossom", Rarity::Rare, "Seasonal", false},
    {"Dice", Rarity::Rare, "Base", false},
    {"Golden Egg", Rarity::VeryRare, "Seasonal", false},
    {"Retro Ball", Rarity::Rare, "Base", false},
    {"Sun", Rarity::Rare, "Base", false},
    {"Rocket League Logo", Rarity::Common, "Base", false},
    {"Nautilus", Rarity::Rare, "Nitro Crate", false},
    {"Paper Crane", Rarity::Rare, "Player's Choice", false},
};

constexpr ItemSeed kTrails[] = {
    {"2.5D", Rarity::VeryRare, "Champions Series 3", true},
    {"Aerated", Rarity::Rare, "Turbo Crate", true},
    {"Bad Bass", Rarity::VeryRare, "Player's Choice", true},
    {"Big Break", Rarity::Rare, "Impact Series", true},
    {"Binary", Rarity::VeryRare, "Champions Series 4", true},
    {"Bladeblast", Rarity::VeryRare, "Ferocity Crate", true},
    {"Blazer", Rarity::Rare, "Nitro Crate", true},
    {"Braided", Rarity::Rare, "Momentum Series", true},
    {"Bubble Gum", Rarity::Rare, "Seasonal", true},
    {"Candy Cane", Rarity::Rare, "Seasonal", true},
    {"Hot Rocks", Rarity::VeryRare, "Velocity Crate", true},
    {"Fire God", Rarity::VeryRare, "Elevation Crate", false},
    {"Snakeskin", Rarity::VeryRare, "Overdrive Crate", false},
    {"Yin Yang", Rarity::VeryRare, "Triumph Series", false},
    {"Interstellar", Rarity::VeryRare, "Accelerator Crate", false},
    {"Ink Squid", Rarity::VeryRare, "Vindicator Series", false},
    {"Neon Wave", Rarity::VeryRare, "Champions Series 2", false},
    {"Wind-Up", Rarity::Rare, "Turbo Crate", false},
};

constexpr ItemSeed kExplosions[] = {
    {"Abracadabra", Rarity::VeryRare, "Player's Choice", true},
    {"Air Strike", Rarity::VeryRare, "Impact Series", true},
    {"Aquarium", Rarity::VeryRare, "Momentum Series", true},
    {"Atlantis", Rarity::VeryRare, "Ferocity Crate", true},
    {"Atomizer", Rarity::VeryRare, "Turbo Crate", true},
    {"Ball-Star", Rarity::Import, "Champions Series 1", true},
    {"Beach Party", Rarity::VeryRare, "Seasonal", true},
    {"Big Bang", Rarity::Import, "Velocity Crate", true},
    {"Dueling Dragons", Rarity::Import, "Elevation Crate", true},
    {"Poly Pop", Rarity::VeryRare, "Champions Series 4", true},
    {"Popcorn", Rarity::Import, "Nitro Crate", true},
    {"Solar Flare", Rarity::Import, "Overdrive Crate", true},
    {"Sub Zero", Rarity::Import, "Accelerator Crate", false},
    {"Nuclear", Rarity::Import, "Triumph Series", false},
    {"Hexed", Rarity::Import, "Vindicator Series", false},
    {"Party Time", Rarity::VeryRare, "Seasonal", false},
    {"Standard", Rarity::Common, "Base", false},
};

constexpr ItemSeed kBanners[] = {
    {"007's Aston Martin DB5", Rarity::Limited, "Collaboration", true},
    {"1. FC Union Berlin", Rarity::Limited, "Football Collection", true},
    {"2021 NFL Fan Pass", Rarity::Limited, "Collaboration", true},
    {"23XI Racing #23", Rarity::Limited, "Collaboration", true},
    {"8th Birthday Crown", Rarity::Limited, "Anniversary", true},
    {"98", Rarity::Rare, "Base", true},
    {"Abstract (Tier 02)", Rarity::Rare, "Rocket Pass", true},
    {"Abstract", Rarity::Rare, "Base", true},
    {"adidas Federation Banners 2024", Rarity::Limited, "Collaboration", true},
    {"Admiral", Rarity::Rare, "Base", true},
    {"Aftershock", Rarity::Rare, "Rocket Pass", false},
    {"Anodized", Rarity::VeryRare, "Rocket Pass", false},
    {"Beach Ball", Rarity::Rare, "Seasonal", false},
    {"Chevron", Rarity::Rare, "Base", false},
    {"Circuit Board", Rarity::VeryRare, "Rocket Pass", false},
    {"Dot Matrix", Rarity::Rare, "Base", false},
};

struct CategorySeed {
    ItemCategory category;
    const ItemSeed* items;
    size_t count;
    bool paintable;
};

const std::array<CategorySeed, 9> kCategories{{
    {ItemCategory::Body, kBodies, std::size(kBodies), true},
    {ItemCategory::Wheels, kWheels, std::size(kWheels), true},
    {ItemCategory::Boost, kBoosts, std::size(kBoosts), true},
    {ItemCategory::Decal, kDecals, std::size(kDecals), true},
    {ItemCategory::Topper, kToppers, std::size(kToppers), true},
    {ItemCategory::Antenna, kAntennas, std::size(kAntennas), true},
    {ItemCategory::Trail, kTrails, std::size(kTrails), false},
    {ItemCategory::Explosion, kExplosions, std::size(kExplosions), false},
    {ItemCategory::Banner, kBanners, std::size(kBanners), false},
}};

// ---------------------------------------------------------------------------
// Services
// ---------------------------------------------------------------------------

class ItemCatalog final : public IItemCatalog {
public:
    ItemCatalog() {
        LoadExperimentalPaintCatalog();
        LoadFullCatalog();
        if (items_.empty()) for (const CategorySeed& seed : kCategories) {
            for (size_t i = 0; i < seed.count; ++i) {
                const ItemSeed& source = seed.items[i];
                Item item;
                item.name = source.name;
                item.category = seed.category;
                item.rarity = source.rarity;
                item.series = source.series;
                item.paintable = false; // Demo entries have no verified ProductID metadata.
                item.licensed = source.rarity == Rarity::Limited;
                item.id = std::string(CategorySlug(seed.category)) + "/" + source.name;
                if (source.hasIcon) {
                    item.iconPath = std::string("images/items/") +
                                    CategorySlug(seed.category) + "/" + source.name + ".png";
                }
                items_.push_back(std::move(item));
            }
        }
        for (size_t i = 0; i < items_.size(); ++i) {
            index_.emplace(items_[i].id, i);
        }

        // Keep the installed ProductPaint identifiers used by the old C# flow.
        // Display slugs such as "titanium-white" are not game paint IDs and made
        // the bridge depend on a fragile label lookup.
        paints_ = {
            {"none", "Unpainted", 0x000000, true},
            {"Red_00", "Crimson", 0xCB0000, false},
            {"Green_01", "Lime", 0xBCFF00, false},
            {"Black_00", "Black", 0x3F3F3F, false},
            {"Blue_00", "Sky Blue", 0x27BCE7, false},
            {"Blue_01", "Cobalt", 0x507CFF, false},
            {"Brown_00", "Burnt Sienna", 0x954B00, false},
            {"Green_00", "Forest Green", 0x00BC00, false},
            {"Purple_00", "Purple", 0x8900BC, false},
            {"Pink_00", "Pink", 0xE77CCB, false},
            {"Orange_00", "Orange", 0xFF9500, false},
            {"Grey_00", "Grey", 0x898989, false},
            {"White_00", "Titanium White", 0xE7E7E7, false},
            {"Yellow_00", "Saffron", 0xE1E100, false},
        };
        for (size_t i = 0; i < paints_.size(); ++i)
            paints_[i].gameId = static_cast<int>(i);
        spawnPaints_ = paints_;
        spawnPaints_.insert(spawnPaints_.end(), experimentalPaints_.begin(), experimentalPaints_.end());
        for (size_t i = 0; i < paints_.size(); ++i) {
            paintIndex_.emplace(paints_[i].id, i);
        }
        for (size_t i = 0; i < spawnPaints_.size(); ++i)
            spawnPaintIndex_.emplace(spawnPaints_[i].id, i);
    }

    const std::vector<Item>& All() const override { return items_; }
    const std::vector<Paint>& Paints() const override { return paints_; }
    const std::vector<Paint>& SpawnPaints() const override { return spawnPaints_; }

    const Item* Find(const std::string& id) const override {
        const auto it = index_.find(id);
        return it == index_.end() ? nullptr : &items_[it->second];
    }

    const Paint* FindPaint(const std::string& id) const override {
        const auto it = paintIndex_.find(id);
        return it == paintIndex_.end() ? nullptr : &paints_[it->second];
    }

    const Paint* FindSpawnPaint(const std::string& id) const override {
        const auto it = spawnPaintIndex_.find(id);
        return it == spawnPaintIndex_.end() ? nullptr : &spawnPaints_[it->second];
    }

    std::vector<int> DetectOwnedProductIds(std::string& error) const override {
        error.clear();
        const auto helper = ExecutableFolder() / L"assets" / L"tools" / L"save-data" /
                            L"RocketSwap.SaveDataBridge.exe";
        if (!std::filesystem::is_regular_file(helper)) {
            error = "The local inventory reader is missing.";
            return {};
        }

        const std::string output = RunCapturedTool(helper, L"--list-owned", 15 * 60 * 1000, error);
        if (output.empty()) return {};
        try {
            const nlohmann::json result = nlohmann::json::parse(output);
            if (!result.value("success", false) || !result.contains("ownedProductIds") ||
                !result["ownedProductIds"].is_array()) {
                throw std::runtime_error("invalid inventory response");
            }
            std::vector<int> ids;
            for (const auto& value : result["ownedProductIds"]) {
                if (value.is_number_integer()) {
                    const int id = value.get<int>();
                    if (id > 0) ids.push_back(id);
                }
            }
            std::sort(ids.begin(), ids.end());
            ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
            if (ids.empty()) error = "No owned catalogue items were found in the local save.";
            return ids;
        } catch (...) {
            error = "The local inventory response could not be read.";
            return {};
        }
    }

private:
    static bool ParseCategory(const std::string& slot, ItemCategory& category) {
        const std::pair<const char*, ItemCategory> values[] = {
            {"Body", ItemCategory::Body}, {"Wheels", ItemCategory::Wheels},
            {"Rocket Boost", ItemCategory::Boost}, {"Decal", ItemCategory::Decal},
            {"Topper", ItemCategory::Topper}, {"Antenna", ItemCategory::Antenna},
            {"Trail", ItemCategory::Trail}, {"Goal Explosion", ItemCategory::Explosion},
            {"Player Banner", ItemCategory::Banner}, {"Player Anthem", ItemCategory::PlayerAnthem},
            {"Engine Audio", ItemCategory::EngineAudio}, {"Avatar Border", ItemCategory::AvatarBorder},
            {"Other", ItemCategory::Other}, {"Paint Finish", ItemCategory::PaintFinish},
            {"Crate", ItemCategory::Crate}, {"Blueprint", ItemCategory::Blueprint},
            {"Boost Audio", ItemCategory::BoostAudio}, {"Player Title", ItemCategory::PlayerTitle},
            {"Currency", ItemCategory::Currency},
        };
        for (const auto& value : values) if (slot == value.first) { category = value.second; return true; }
        return false;
    }

    static Rarity ParseRarity(const std::string& quality) {
        if (quality == "Common") return Rarity::Common;
        if (quality == "Uncommon") return Rarity::Uncommon;
        if (quality == "Rare") return Rarity::Rare;
        if (quality == "VeryRare" || quality == "Very Rare") return Rarity::VeryRare;
        if (quality == "Import") return Rarity::Import;
        if (quality == "Exotic") return Rarity::Exotic;
        if (quality == "BlackMarket" || quality == "Black Market") return Rarity::BlackMarket;
        return Rarity::Limited;
    }

    static const char* IconFolder(ItemCategory category) {
        switch (category) {
            case ItemCategory::Antenna: return "antennas";
            case ItemCategory::AvatarBorder: return "avatar_borders";
            case ItemCategory::Banner: return "banners";
            case ItemCategory::Body: return "bodies";
            case ItemCategory::Boost: return "boosts";
            case ItemCategory::Decal: return "decals";
            case ItemCategory::Explosion: return "explosions";
            case ItemCategory::EngineAudio: return "engine_audio";
            case ItemCategory::BoostAudio: return "boost_audio";
            case ItemCategory::PlayerAnthem: return "player_anthem";
            case ItemCategory::PaintFinish: return "paints";
            case ItemCategory::Topper: return "toppers";
            case ItemCategory::Trail: return "trails";
            case ItemCategory::Wheels: return "wheels";
            default: return "";
        }
    }

    static std::string NormalizeIconName(const std::string& value) {
        std::string result;
        result.reserve(value.size());
        for (const unsigned char ch : value) {
            if (std::isalnum(ch)) result.push_back(static_cast<char>(std::tolower(ch)));
        }
        return result;
    }

    static std::string PathUtf8(const std::filesystem::path& value) {
        const std::u8string encoded = value.u8string();
        return std::string(reinterpret_cast<const char*>(encoded.data()), encoded.size());
    }

    void LoadExperimentalPaintCatalog() {
        try {
            const auto path = ExecutableFolder() / L"assets" / L"catalog" /
                L"spawn-paint-support.json";
            std::ifstream input(path, std::ios::binary);
            nlohmann::json data; input >> data;
            if (data.at("paintCount").get<int>() != 30 ||
                !data.at("paints").is_array() || data.at("paints").size() != 5)
                return;
            std::vector<Paint> paints;
            for (const auto& entry : data.at("paints")) {
                const int gameId = entry.at("id").get<int>();
                const std::string key = entry.at("key").get<std::string>();
                const std::string name = entry.at("name").get<std::string>();
                const std::string color = entry.at("rgb").get<std::string>();
                if (gameId != 14 + static_cast<int>(paints.size()) || key.empty() ||
                    name.empty() || color.size() != 7 || color[0] != '#') return;
                std::size_t consumed = 0;
                const auto rgb = std::stoul(color.substr(1), &consumed, 16);
                if (consumed != 6) return;
                paints.push_back({key, name, static_cast<unsigned int>(rgb), false,
                                  gameId, true});
            }
            std::unordered_map<int, std::uint32_t> masks;
            for (const auto& [key, allowed] : data.at("products").items()) {
                std::size_t consumed = 0;
                const int productId = std::stoi(key, &consumed);
                if (consumed != key.size() || productId <= 0 || !allowed.is_array()) return;
                std::uint32_t mask = 0;
                for (const auto& id : allowed) {
                    if (!id.is_number_integer()) return;
                    const int gameId = id.get<int>();
                    if (gameId < 14 || gameId > 18) return;
                    mask |= 1u << gameId;
                }
                masks.emplace(productId, mask);
            }
            experimentalPaints_ = std::move(paints);
            experimentalMasks_ = std::move(masks);
        } catch (...) { experimentalPaints_.clear(); experimentalMasks_.clear(); }
    }

    void LoadFullCatalog() {
        const auto assets = ExecutableFolder() / L"assets";
        const auto catalog = assets / L"catalog" / L"items.tsv";
        const auto paintableProducts = LoadPaintableProducts(assets / L"catalog" / L"paintability.json");
        const auto iconRoot = assets / L"catalog-icons";
        std::unordered_map<std::string, std::string> categoryIcons;
        std::error_code iconError;
        for (const auto& folder : std::filesystem::directory_iterator(iconRoot, iconError)) {
            if (!folder.is_directory()) continue;
            const std::string folderName = PathUtf8(folder.path().filename());
            std::error_code folderError;
            for (const auto& file : std::filesystem::directory_iterator(folder.path(), folderError)) {
                if (!file.is_regular_file() || file.path().extension() != L".png") continue;
                const std::string key = folderName + "/" + NormalizeIconName(PathUtf8(file.path().stem()));
                categoryIcons.try_emplace(key, folderName + "/" + PathUtf8(file.path().filename()));
            }
        }
        std::ifstream input(catalog, std::ios::binary);
        std::string line;
        std::unordered_map<std::string, size_t> decalNameCounts;
        while (std::getline(input, line)) {
            const auto a = line.find('\t');
            const auto b = a == std::string::npos ? a : line.find('\t', a + 1);
            const auto e = b == std::string::npos ? b : line.find('\t', b + 1);
            if (e == std::string::npos || line.substr(a + 1, b - a - 1) != "Decal") continue;
            auto name = line.substr(b + 1, e - b - 1);
            const auto colon = name.find(": ");
            if (colon != std::string::npos) name = name.substr(colon + 2);
            ++decalNameCounts[NormalizeIconName(name)];
        }
        input.clear(); input.seekg(0);
        while (std::getline(input, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::vector<std::string> fields; size_t start = 0;
            while (true) {
                const size_t tab = line.find('\t', start);
                fields.push_back(line.substr(start, tab == std::string::npos ? tab : tab - start));
                if (tab == std::string::npos) break; start = tab + 1;
            }
            if (fields.size() < 6 || fields[2].empty()) continue;
            ItemCategory category;
            if (!ParseCategory(fields[1], category)) continue;
            Item item;
            item.id = std::string(CategorySlug(category)) + "/" + fields[0];
            try { item.productId = std::stoi(fields[0]); } catch (...) { item.productId = 0; }
            item.name = fields[2]; item.category = category; item.rarity = ParseRarity(fields[3]);
            item.series = fields[4]; item.licensed = fields[3] == "Premium";
            item.paintable = paintableProducts.contains(item.productId);
            if (const auto found = experimentalMasks_.find(item.productId);
                found != experimentalMasks_.end() && item.paintable)
                item.experimentalPaintMask = found->second;
            const char* iconFolder = IconFolder(category);
            if (fields.size() >= 7 && !fields[6].empty()) {
                const std::filesystem::path supplied(fields[6]);
                const auto icon = iconRoot / supplied;
                if ((supplied.has_parent_path() && supplied.parent_path().filename().string() == iconFolder) &&
                    std::filesystem::is_regular_file(icon))
                    item.iconPath = "catalog-icons/" + fields[6];
            }
            if (item.iconPath.empty() && *iconFolder != '\0') {
                const auto found = categoryIcons.find(std::string(iconFolder) + "/" + NormalizeIconName(fields[2]));
                if (found != categoryIcons.end()) item.iconPath = "catalog-icons/" + found->second;
            }
            if (item.iconPath.empty() && category == ItemCategory::Decal) {
                const auto colon = item.name.find(": ");
                if (colon != std::string::npos) {
                    const auto body = item.name.substr(0, colon);
                    const auto decal = item.name.substr(colon + 2);
                    auto found = categoryIcons.find("decals/" + NormalizeIconName(decal + " " + body));
                    if (found == categoryIcons.end() && decalNameCounts[NormalizeIconName(decal)] == 1)
                        found = categoryIcons.find("decals/" + NormalizeIconName(decal));
                    if (found != categoryIcons.end()) item.iconPath = "catalog-icons/" + found->second;
                }
            }
            items_.push_back(std::move(item));
        }
    }

    std::vector<Item> items_;
    std::vector<Paint> paints_;
    std::vector<Paint> spawnPaints_;
    std::vector<Paint> experimentalPaints_;
    std::unordered_map<int, std::uint32_t> experimentalMasks_;
    std::unordered_map<std::string, size_t> index_;
    std::unordered_map<std::string, size_t> paintIndex_;
    std::unordered_map<std::string, size_t> spawnPaintIndex_;
};

class LoadoutService final : public ILoadoutService {
public:
    LoadoutService() {
        Loadout primary;
        primary.id = "primary";
        primary.name = "Blue Loadout";
        primary.active = true;
        primary.slots = {
            {ItemCategory::Body, "bodies/Fennec", "White_00"},
            {ItemCategory::Wheels, "wheels/Draco", "Blue_01"},
            {ItemCategory::Boost, "boosts/Battle-Stars", "Blue_00"},
            {ItemCategory::Decal, "decals/Mainframe", "White_00"},
            {ItemCategory::Topper, "toppers/Halo", ""},
            {ItemCategory::Antenna, "", ""},
            {ItemCategory::Trail, "trails/Hot Rocks", ""},
            {ItemCategory::Explosion, "explosions/Dueling Dragons", ""},
            {ItemCategory::Banner, "banners/Abstract", ""},
        };

        Loadout secondary;
        secondary.id = "orange";
        secondary.name = "Orange Loadout";
        secondary.slots = {
            {ItemCategory::Body, "bodies/Octane", "Brown_00"},
            {ItemCategory::Wheels, "wheels/Zomba", "Yellow_00"},
            {ItemCategory::Boost, "boosts/Standard", ""},
            {ItemCategory::Decal, "decals/Wet Paint", "Orange_00"},
            {ItemCategory::Topper, "", ""},
            {ItemCategory::Antenna, "antennas/8-Ball", ""},
            {ItemCategory::Trail, "", ""},
            {ItemCategory::Explosion, "explosions/Popcorn", ""},
            {ItemCategory::Banner, "", ""},
        };

        loadouts_ = {std::move(primary), std::move(secondary)};
        Load();
        // Rebuild the owner-only rules from the complete spawned-item
        // registry on every app start. This also upgrades configurations
        // written by older builds that retained only one item per slot.
        SyncPrivateMatchLoadout(false);
        lastError_.clear();
    }

    const std::vector<Loadout>& Loadouts() const override { return loadouts_; }

    const Loadout* Active() const override {
        for (const Loadout& loadout : loadouts_) {
            if (loadout.active) {
                return &loadout;
            }
        }
        return loadouts_.empty() ? nullptr : &loadouts_.front();
    }

    void SetActive(const std::string& loadoutId) override {
        for (Loadout& loadout : loadouts_) {
            loadout.active = loadout.id == loadoutId;
        }
        Save();
    }

    void Equip(const std::string& loadoutId, ItemCategory category, const std::string& itemId,
               const std::string& paintId) override {
        if (EquippedSlot* slot = FindSlot(loadoutId, category)) {
            slot->itemId = itemId;
            slot->paintId = paintId;
            Save();
        }
    }

    void Clear(const std::string& loadoutId, ItemCategory category) override {
        if (EquippedSlot* slot = FindSlot(loadoutId, category)) {
            slot->itemId.clear();
            slot->paintId.clear();
            Save();
        }
    }
    bool SetCosmeticCredits(int amount) override {
        lastError_.clear();
        if(amount < -1 || amount > 2000000000){lastError_="Invalid credit amount.";return false;}
        auto& runtime=InProcessTitleRuntime();
        if(!runtime.spawnLive){lastError_="Restart RocketSwap with the updated live helper.";return false;}
        wchar_t response[4096]{};
        const auto request=nlohmann::json{{"operation","cosmeticCredits"},{"amount",amount}};
        const int code=runtime.spawnLive(Wide(request.dump()).c_str(),response,static_cast<int>(std::size(response)));
        try {
            const auto result=nlohmann::json::parse(Narrow(response));
            if(code!=0||!result.value("success",false)){lastError_=result.value("error",std::string("Live credits update failed."));return false;}
            return true;
        } catch(...) {lastError_="The live helper returned an unreadable reply.";return false;}
    }
    bool SpawnLocal(const Item& item, const Paint* paint) override {
        lastError_.clear();
        if (item.productId <= 0) { lastError_ = "This catalog item has no usable ProductID."; return false; }
        const auto helper = ExecutableFolder() / L"assets" / L"tools" / L"save-data" / L"RocketSwap.SaveDataBridge.exe";
        if (!ProcessRunning(L"RocketLeague.exe") && !std::filesystem::is_regular_file(helper)) { lastError_ = "The local inventory helper is missing."; return false; }

        int paintId = 0;
        if (paint && !paint->none) {
            if (!SupportsSpawnPaint(item, *paint)) {
                lastError_ = "This paint is not supported for the selected item.";
                return false;
            }
            if (paint->gameId < 1 || paint->gameId > 18) {
                lastError_ = "The selected paint has no Rocket League PaintID.";
                return false;
            }
            paintId = paint->gameId;
        }

        std::wstring command = L"--product-id " + std::to_wstring(item.productId) +
            L" --paint " + std::to_wstring(paintId) + L" --apply --register-only";
        if (ProcessRunning(L"RocketLeague.exe")) {
            std::size_t added = 0, skipped = 0;
            if (!ArmPrivateMatchLoadout(item, InventoryArmStage::BeforeLiveDelivery)) return false;
            if (!SpawnLiveVariants(nlohmann::json::array({{{"productId", item.productId}, {"paintId", paintId}}}), added, skipped)) return false;
            return true;
        }
        RunCapturedTool(helper, command, 180000, lastError_);
        if (!lastError_.empty()) return false;
        if (!ArmPrivateMatchLoadout(item, InventoryArmStage::AfterRegistration)) return false;
        return true;
    }
    bool SpawnAllLocal(const std::vector<Item>& items, const std::vector<Paint>& paints,
                       std::size_t& added, std::size_t& skipped) override {
        lastError_.clear(); added = 0; skipped = 0;
        nlohmann::json variants = nlohmann::json::array();
        std::unordered_set<unsigned long long> seen;
        auto append = [&](int productId, int paintId) {
            const auto key = (static_cast<unsigned long long>(static_cast<unsigned int>(productId)) << 8) |
                             static_cast<unsigned int>(paintId);
            if (productId > 0 && seen.insert(key).second)
                variants.push_back({{"productId", productId}, {"paintId", paintId}});
        };
        bool hasDecals = false, hasExplosions = false;
        // Queue decals and goal explosions first. Live delivery is batched, so
        // these visuals should be in the earliest acknowledged batches.
        for (int pass = 0; pass < 2; ++pass) {
            for (const Item& item : items) {
                // Titles require a TitleId attribute and have their own bulk
                // action. A bare 3036 aborts the entire live item request.
                if (item.productId <= 0 || item.category == ItemCategory::PlayerTitle) continue;
                const bool visual = item.category == ItemCategory::Decal ||
                                    item.category == ItemCategory::Explosion;
                if (visual != (pass == 0)) continue;
                hasDecals |= item.category == ItemCategory::Decal;
                hasExplosions |= item.category == ItemCategory::Explosion;
                append(item.productId, 0);
                if (!item.paintable) continue;
                for (const Paint& paint : paints) {
                    if (paint.none) continue;
                    if (SupportsSpawnPaint(item, paint) && paint.gameId >= 1 &&
                        paint.gameId <= 18) append(item.productId, paint.gameId);
                }
            }
        }
        if (!hasDecals || !hasExplosions) {
            lastError_ = "The item catalogue is incomplete. Reinstall the complete RocketSwap release before spawning all.";
            return false;
        }
        const auto first = std::find_if(items.begin(), items.end(),
            [](const Item& item) { return item.productId > 0 && item.category != ItemCategory::PlayerTitle; });
        if (variants.empty() || first == items.end()) {
            lastError_ = "The item catalogue has no usable ProductIDs."; return false;
        }
        return ApplyVariants(variants, *first, added, skipped);
    }
    bool SpawnItemVariants(const std::vector<std::pair<Item, int>>& requested,
                           std::size_t& added, std::size_t& skipped) override {
        lastError_.clear(); added = 0; skipped = 0;
        nlohmann::json variants = nlohmann::json::array();
        std::unordered_set<unsigned long long> seen;
        const Item* first = nullptr;
        for (const auto& [item, paintId] : requested) {
            if (item.productId <= 0 || paintId < 0 || paintId > 18 ||
                (paintId > 0 && !item.paintable) ||
                !SupportsSpawnPaintId(item, paintId)) {
                lastError_ = "The preset contains an invalid item or paint."; return false;
            }
            if (!first) first = &item;
            const auto key = (static_cast<unsigned long long>(static_cast<unsigned int>(item.productId)) << 8) |
                             static_cast<unsigned int>(paintId);
            const bool stackableDrop = item.productId >= 5298 && item.productId <= 5303 && paintId == 0;
            if (stackableDrop || seen.insert(key).second)
                variants.push_back({{"productId", item.productId}, {"paintId", paintId}});
        }
        if (!first) { lastError_ = "The preset has no items."; return false; }
        return ApplyVariants(variants, *first, added, skipped);
    }
    bool RefreshSpawnedItems() override {
        InvalidateSpawnedCache();
        return SyncPrivateMatchLoadout();
    }
    std::vector<SpawnedLocalItem> SpawnedItems() const override {
        std::lock_guard<std::mutex> lock(spawnedCacheMutex_);
        auto path = LocalStateFolder() / L"spawned-local-products.json";
        try {
            if (!std::filesystem::is_regular_file(path) && std::filesystem::is_regular_file(path.wstring() + L".bak"))
                path += L".bak";
            std::error_code ec;
            if (!std::filesystem::is_regular_file(path)) {
                spawnedCache_.clear(); spawnedCacheReady_ = true;
                return spawnedCache_;
            }
            const auto written = std::filesystem::last_write_time(path, ec);
            if (spawnedCacheReady_ && !ec && written == spawnedCacheWrite_)
                return spawnedCache_;
            nlohmann::json root;
            try {
                std::ifstream input(path, std::ios::binary); input >> root;
                if (!root.is_array()) throw std::runtime_error("Invalid local inventory.");
            } catch (...) {
                std::ifstream recovery(path.wstring() + L".bak", std::ios::binary); recovery >> root;
                if (!root.is_array()) throw std::runtime_error("Invalid inventory recovery copy.");
            }
            std::vector<SpawnedLocalItem> result;
            result.reserve(root.size());
            for (const auto& value : root) {
                if (!value.is_object()) continue;
                SpawnedLocalItem item;
                item.productId = value.value("ProductID", 0);
                item.instanceId = value.value("InstanceID", std::string{});
                if (const auto attributes = value.find("Attributes"); attributes != value.end() && attributes->is_array()) {
                    for (const auto& attribute : *attributes) {
                        if (!attribute.is_object()) continue;
                        if (attribute.value("Key", std::string{}) == "TitleId") {
                            const auto title = attribute.find("Value");
                            if (title != attribute.end() && title->is_string()) item.titleId = title->get<std::string>();
                        }
                        if (attribute.value("Key", std::string{}) != "Painted") continue;
                        if (const auto paint = attribute.find("Value"); paint != attribute.end() && paint->is_number_integer())
                            item.paintId = paint->get<int>();
                    }
                }
                if (item.productId > 0 && !item.instanceId.empty()) result.push_back(std::move(item));
            }
            spawnedCache_ = std::move(result);
            spawnedCacheWrite_ = written;
            spawnedCacheReady_ = true;
        } catch (...) {
            // Keep the last readable list while an interrupted write is recovered.
            spawnedCacheReady_ = false;
        }
        return spawnedCache_;
    }
    bool RemoveSpawned(const SpawnedLocalItem& item) override {
        lastError_.clear();
        if (item.instanceId.empty()) { lastError_ = "The selected local item has no instance ID."; return false; }
        const auto helper = ExecutableFolder() / L"assets" / L"tools" / L"save-data" / L"RocketSwap.SaveDataBridge.exe";
        if (!std::filesystem::is_regular_file(helper)) { lastError_ = "The local inventory helper is missing."; return false; }
        std::string toolError;
        const std::string output = RunCapturedTool(
            helper, L"--remove-instance " + QuoteArgument(Wide(item.instanceId)) + L" --apply",
            10 * 60 * 1000, toolError);
        if (output.empty()) {
            lastError_ = toolError.empty() ? "The local item could not be removed." : toolError;
            return false;
        }
        InvalidateSpawnedCache();
        if (!SyncPrivateMatchLoadout()) return false;
        return true;
    }
    bool RemoveAllSpawned(std::size_t& removed) override {
        return RemoveSpawnedGroup(false, removed);
    }
    bool RemoveAllSpawnedTitles(std::size_t& removed) override {
        return RemoveSpawnedGroup(true, removed);
    }
    bool RemoveSpawnedGroup(bool titles, std::size_t& removed) {
        lastError_.clear(); removed = 0;
        auto products = SpawnedItems();
        std::erase_if(products, [titles](const SpawnedLocalItem& item) {
            return (item.productId == 3036) != titles;
        });
        if (products.empty()) return true;
        const auto helper = ExecutableFolder() / L"assets" / L"tools" / L"save-data" /
                            L"RocketSwap.SaveDataBridge.exe";
        if (!std::filesystem::is_regular_file(helper)) {
            lastError_ = "The local inventory helper is missing."; return false;
        }
        const auto folder = LocalStateFolder();
        if (folder.empty()) { lastError_ = "Local AppData is unavailable."; return false; }
        const auto request = folder / L"bulk-remove-instances.json";
        const auto staged = folder / L"bulk-remove-instances.stage";
        try {
            nlohmann::json instances = nlohmann::json::array();
            for (const SpawnedLocalItem& product : products)
                if (!product.instanceId.empty()) instances.push_back(product.instanceId);
            std::ofstream output(staged, std::ios::binary | std::ios::trunc);
            output << instances.dump(); output.close();
            if (!output || !MoveFileExW(staged.c_str(), request.c_str(),
                                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                std::error_code ignored; std::filesystem::remove(staged, ignored);
                lastError_ = "The bulk removal request could not be saved."; return false;
            }
        } catch (...) {
            lastError_ = "The bulk removal request could not be saved."; return false;
        }
        std::string toolError;
        const std::string output = RunCapturedTool(
            helper, L"--remove-instances-file " + QuoteArgument(request.wstring()) + L" --apply",
            15 * 60 * 1000, toolError);
        std::error_code ignored; std::filesystem::remove(request, ignored);
        if (output.empty()) {
            lastError_ = toolError.empty() ?
                (titles ? "The spawned titles could not be reverted." : "The spawned items could not be reverted.")
                : toolError;
            return false;
        }
        try {
            const nlohmann::json result = nlohmann::json::parse(output);
            if (!result.value("success", false)) throw std::runtime_error("invalid response");
            removed = result.value("removed", std::size_t{0});
        } catch (...) {
            lastError_ = "The bulk removal helper returned an unreadable result."; return false;
        }
        InvalidateSpawnedCache();
        if (!SyncPrivateMatchLoadout()) return false;
        return true;
    }
    const std::string& LastError() const override { return lastError_; }

private:
    bool ApplyVariants(const nlohmann::json& variants, const Item& first,
                       std::size_t& added, std::size_t& skipped) {
        const auto helper = ExecutableFolder() / L"assets" / L"tools" / L"save-data" /
                            L"RocketSwap.SaveDataBridge.exe";
        const bool gameRunning = ProcessRunning(L"RocketLeague.exe");
        if (!gameRunning && !std::filesystem::is_regular_file(helper)) {
            lastError_ = "The local inventory helper is missing."; return false;
        }
        if (gameRunning) {
            if (!ArmPrivateMatchLoadout(first, InventoryArmStage::BeforeLiveDelivery)) return false;
            if (!SpawnLiveVariants(variants, added, skipped)) return false;
            return SyncPrivateMatchLoadout();
        }
        const auto folder = LocalStateFolder();
        if (folder.empty()) { lastError_ = "Local AppData is unavailable."; return false; }
        std::error_code ec; std::filesystem::create_directories(folder, ec);
        if (ec) { lastError_ = "The bulk inventory request could not be created."; return false; }
        const auto request = folder / L"bulk-spawn-variants.json";
        const auto staged = folder / L"bulk-spawn-variants.stage";
        try {
            std::ofstream output(staged, std::ios::binary | std::ios::trunc);
            output << variants.dump(); output.close();
            if (!output || !MoveFileExW(staged.c_str(), request.c_str(),
                                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                std::filesystem::remove(staged, ec);
                lastError_ = "The bulk inventory request could not be saved."; return false;
            }
        } catch (...) {
            std::filesystem::remove(staged, ec);
            lastError_ = "The bulk inventory request could not be saved."; return false;
        }
        std::string toolError;
        const std::string output = RunCapturedTool(
            helper, L"--product-ids-file " + QuoteArgument(request.wstring()) + L" --apply --register-only",
            10 * 60 * 1000, toolError);
        std::filesystem::remove(request, ec);
        if (output.empty()) {
            lastError_ = toolError.empty() ? "The bulk inventory helper failed." : toolError;
            return false;
        }
        try {
            const nlohmann::json result = nlohmann::json::parse(output);
            if (!result.value("success", false)) throw std::runtime_error("invalid response");
            added = result.value("added", std::size_t{0});
            skipped = result.value("skipped", std::size_t{0});
        } catch (...) {
            lastError_ = "The bulk inventory helper returned an unreadable result."; return false;
        }
        InvalidateSpawnedCache();
        return SyncPrivateMatchLoadout();
    }
    bool SpawnLiveVariants(const nlohmann::json& variants, std::size_t& added, std::size_t& skipped) {
        auto& runtime = InProcessTitleRuntime();
        if (!runtime.spawnLive) {
            lastError_ = "The live inventory helper needs updating. Restart RocketSwap with the updated build.";
            return false;
        }
        wchar_t response[4096]{};
        const int code = runtime.spawnLive(Wide(variants.dump()).c_str(), response, static_cast<int>(std::size(response)));
        InvalidateSpawnedCache();
        try {
            const auto result = nlohmann::json::parse(Narrow(response));
            if (code != 0 || !result.value("success", false)) {
                lastError_ = result.value("error", std::string("Live item delivery failed."));
                return false;
            }
            added = result.value("added", std::size_t{0});
            skipped = result.value("skipped", std::size_t{0});
            return true;
        } catch (...) { lastError_ = "The live inventory helper returned an unreadable reply."; return false; }
    }

    static std::filesystem::path LocalStateFolder() {
        wchar_t local[MAX_PATH]{};
        return GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)
            ? std::filesystem::path(local) / L"RocketSwapRS"
            : std::filesystem::path{};
    }
    static std::unordered_map<int, std::string> LoadProductSlots() {
        std::unordered_map<int, std::string> slots;
        std::ifstream input(ExecutableFolder() / L"assets" / L"catalog" / L"items.tsv", std::ios::binary);
        std::string line;
        while (std::getline(input, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const size_t first = line.find('\t');
            if (first == std::string::npos) continue;
            const size_t second = line.find('\t', first + 1);
            if (second == std::string::npos) continue;
            try {
                const int id = std::stoi(line.substr(0, first));
                slots[id] = line.substr(first + 1, second - first - 1);
            } catch (...) {
            }
        }
        return slots;
    }

    bool ArmPrivateMatchLoadout(const Item& item, InventoryArmStage stage) {
        const int productId = item.productId;
        wchar_t local[MAX_PATH]{};
        if (GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH) == 0) {
            lastError_ = InventoryArmFailure(stage, InventoryArmStep::SettingsPath, "LOCALAPPDATA is unavailable");
            return false;
        }
        const auto path = std::filesystem::path(local) / L"RocketSwapRS" / L"title-swaps.json";
        try {
            nlohmann::json root = nlohmann::json::object();
            if (std::filesystem::is_regular_file(path)) {
                std::ifstream input(path, std::ios::binary);
                nlohmann::json existing; input >> existing;
                if (existing.is_object()) root = std::move(existing);
                else if (existing.is_array()) root["Titles"] = std::move(existing);
            }
            auto& loadoutOverride = root["LocalLoadoutOverride"];
            if (!loadoutOverride.is_object()) loadoutOverride = nlohmann::json::object();
            loadoutOverride["Enabled"] = true;
            auto& ids = loadoutOverride["ProductIds"];
            if (!ids.is_array()) ids = nlohmann::json::array();

            // These IDs are owner-only restoration rules, not a forced
            // playlist loadout. Keep every spawned product armed so painted
            // variants remain eligible even when several items share a slot.
            std::vector<int> selected;
            for (const auto& value : ids) {
                if (!value.is_number_integer()) continue;
                const int id = value.get<int>();
                if (id > 0 && std::find(selected.begin(), selected.end(), id) == selected.end())
                    selected.push_back(id);
            }
            if (std::find(selected.begin(), selected.end(), productId) == selected.end())
                selected.push_back(productId);

            ids = nlohmann::json::array();
            for (const int id : selected) ids.push_back(id);
            const auto slots = LoadProductSlots();
            loadoutOverride["PaintFinishIds"] = nlohmann::json::array();
            for (const int id : selected) {
                const auto found = slots.find(id);
                if (found != slots.end() && found->second == "Paint Finish")
                    loadoutOverride["PaintFinishIds"].push_back(id);
            }

            if (const auto failure = ReplaceInventorySettingsFile(path, root.dump(2)); !failure.empty()) {
                lastError_ = InventoryArmFailure(stage, InventoryArmStep::SettingsWrite, failure);
                return false;
            }
            // The shared title runtime reports its own load/start/reload error;
            // keep it with the stage instead of discarding it (RS-I02).
            auto& runtime = InProcessTitleRuntime();
            if (!runtime.start) {
                lastError_ = InventoryArmFailure(stage, InventoryArmStep::TitleRuntimeLoad,
                    runtime.error.empty() ? std::string("title runtime unavailable") : runtime.error);
                return false;
            }
            if (const int code = runtime.start(path.c_str()); code != 0) {
                wchar_t detail[2048]{};
                if (runtime.lastError) runtime.lastError(detail, static_cast<int>(std::size(detail)));
                lastError_ = InventoryArmFailure(stage, InventoryArmStep::TitleRuntimeStart,
                    "result=" + std::to_string(code) + " " + (detail[0] ? Narrow(detail) : std::string("runtime detail unreported")));
                return false;
            }
            return true;
        } catch (const std::exception& ex) {
            lastError_ = InventoryArmFailure(stage, InventoryArmStep::SettingsParse, ex.what());
            return false;
        }
    }
    bool SyncPrivateMatchLoadout(bool startRuntime = true) {
        const auto folder = LocalStateFolder();
        if (folder.empty()) { lastError_ = "Inventory settings could not be saved: Local AppData is unavailable."; return false; }
        const auto path = folder / L"title-swaps.json";
        try {
            nlohmann::json root = nlohmann::json::object();
            if (std::filesystem::is_regular_file(path)) {
                std::ifstream input(path, std::ios::binary);
                nlohmann::json existing; input >> existing;
                if (existing.is_object()) root = std::move(existing);
                else if (existing.is_array()) root["Titles"] = std::move(existing);
            }

            std::vector<int> selected;
            std::unordered_set<int> selectedSet;
            for (const SpawnedLocalItem& product : SpawnedItems()) {
                if (product.productId > 0 && selectedSet.insert(product.productId).second)
                    selected.push_back(product.productId);
            }

            auto& loadoutOverride = root["LocalLoadoutOverride"];
            if (!loadoutOverride.is_object()) loadoutOverride = nlohmann::json::object();
            loadoutOverride["Enabled"] = !selected.empty();
            loadoutOverride["ProductIds"] = nlohmann::json::array();
            for (const int id : selected) loadoutOverride["ProductIds"].push_back(id);
            const auto slots = LoadProductSlots();
            loadoutOverride["PaintFinishIds"] = nlohmann::json::array();
            for (const int id : selected) {
                const auto found = slots.find(id);
                if (found != slots.end() && found->second == "Paint Finish")
                    loadoutOverride["PaintFinishIds"].push_back(id);
            }

            std::error_code ec; std::filesystem::create_directories(path.parent_path(), ec);
            auto temporary = path; temporary += L".tmp";
            std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
            output << root.dump(2); output.close();
            if (!output || !MoveFileExW(temporary.c_str(), path.c_str(),
                                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                std::filesystem::remove(temporary, ec);
                lastError_ = "Item removed, but inventory settings could not be refreshed.";
                return false;
            }
            if (startRuntime && !selected.empty()) {
                auto& runtime = InProcessTitleRuntime();
                if (!runtime.start || runtime.start(path.c_str()) != 0) {
                    lastError_ = "Item removed, but the inventory connection could not refresh.";
                    return false;
                }
            }
            return true;
        } catch (const std::exception& ex) {
            lastError_ = std::string("The item was removed, but persistence refresh failed: ") + ex.what();
            return false;
        }
    }
    static std::filesystem::path ConfigPath(){wchar_t local[MAX_PATH]{};return GetEnvironmentVariableW(L"LOCALAPPDATA",local,MAX_PATH)?std::filesystem::path(local)/L"RocketSwapRS"/L"loadouts.tsv":std::filesystem::path();}
    void Save() const{const auto path=ConfigPath();if(path.empty())return;std::error_code ec;std::filesystem::create_directories(path.parent_path(),ec);std::ofstream out(path,std::ios::binary|std::ios::trunc);for(const auto&l:loadouts_)for(const auto&s:l.slots)out<<l.id<<'\t'<<(l.active?1:0)<<'\t'<<static_cast<int>(s.category)<<'\t'<<s.itemId<<'\t'<<s.paintId<<'\n';}
    void Load(){std::ifstream in(ConfigPath(),std::ios::binary);std::string line;while(std::getline(in,line)){std::vector<std::string>f;size_t p=0;while(true){size_t t=line.find('\t',p);f.push_back(line.substr(p,t==std::string::npos?t:t-p));if(t==std::string::npos)break;p=t+1;}if(f.size()<5)continue;try{int category=std::stoi(f[2]);if(category<0||category>=static_cast<int>(ItemCategory::COUNT_))continue;for(auto&l:loadouts_)if(l.id==f[0]){l.active=f[1]=="1";if(auto*slot=FindSlot(l.id,static_cast<ItemCategory>(category))){slot->itemId=f[3];slot->paintId=f[4];}break;}}catch(...){}}}
    EquippedSlot* FindSlot(const std::string& loadoutId, ItemCategory category) {
        for (Loadout& loadout : loadouts_) {
            if (loadout.id != loadoutId) {
                continue;
            }
            for (EquippedSlot& slot : loadout.slots) {
                if (slot.category == category) {
                    return &slot;
                }
            }
        }
        return nullptr;
    }

    void InvalidateSpawnedCache() const {
        std::lock_guard<std::mutex> lock(spawnedCacheMutex_);
        spawnedCacheReady_ = false;
    }

    std::vector<Loadout> loadouts_;
    std::string lastError_;
    mutable std::mutex spawnedCacheMutex_;
    mutable std::vector<SpawnedLocalItem> spawnedCache_;
    mutable std::filesystem::file_time_type spawnedCacheWrite_{};
    mutable bool spawnedCacheReady_ = false;
};

class TitleCatalog final : public ITitleCatalog {
public:
    TitleCatalog() {
        // The native app owns stale title cleanup too; no helper process is
        // needed even after an interrupted previous launch.
        auto& titleRuntime = InProcessTitleRuntime();
        if (titleRuntime.cleanup && !ProcessRunning(L"RocketLeague.exe")) titleRuntime.cleanup(nullptr);
        wchar_t local[MAX_PATH]{};
        if (GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH) != 0)
            swapFile_ = std::filesystem::path(local) / L"RocketSwapRS" / L"title-swaps.json";
        colors_ = {
            {"default", "Default", 0xE9EDF0}, {"crimson", "Crimson", 0xC5333B},
            {"orange", "Orange", 0xE1701A},   {"saffron", "Saffron", 0xE9C842},
            {"lime", "Lime", 0x90D62B},       {"forest", "Forest Green", 0x2E9A5C},
            {"sky", "Sky Blue", 0x63C4E8},    {"cobalt", "Cobalt", 0x4A7BE0},
            {"purple", "Purple", 0x9B5FE0},   {"pink", "Pink", 0xF08FBD},
            {"white", "Titanium White", 0xF3F3F3}, {"grey", "Grey", 0x8A949C},
        };
        for (size_t i = 0; i < colors_.size(); ++i) {
            colorIndex_.emplace(colors_[i].id, i);
        }

        struct Seed {
            const char* text;
            const char* source;
            const char* color;
            const char* glow;
        };
        constexpr Seed seeds[] = {
            {"Grand Champion", "Season Reward", "cobalt", "sky"},
            {"Supersonic Legend", "Season Reward", "purple", "pink"},
            {"Champion", "Season Reward", "sky", "default"},
            {"Diamond", "Season Reward", "sky", "default"},
            {"Platinum", "Season Reward", "forest", "default"},
            {"Gold", "Season Reward", "saffron", "default"},
            {"Tournament Winner", "Tournament", "saffron", "orange"},
            {"Season Finalist", "Tournament", "crimson", "orange"},
            {"RLCS Champion", "Esports", "saffron", "crimson"},
            {"Rocket Pass Veteran", "Rocket Pass", "purple", "default"},
            {"Founder", "Legacy", "saffron", "saffron"},
            {"Beta Tester", "Legacy", "lime", "default"},
            {"Aerial Artist", "Achievement", "sky", "default"},
            {"Backboard Baller", "Achievement", "orange", "default"},
            {"Ceiling Shot Specialist", "Achievement", "pink", "default"},
            {"Demolition Expert", "Achievement", "crimson", "default"},
            {"Freestyler", "Achievement", "lime", "default"},
            {"Goalkeeper", "Achievement", "forest", "default"},
            {"Hat Trick Hero", "Achievement", "saffron", "default"},
            {"Musty Flicker", "Achievement", "purple", "default"},
            {"Nutmeg Master", "Achievement", "orange", "default"},
            {"Pinch Perfect", "Achievement", "crimson", "default"},
            {"Ranked Regular", "Achievement", "grey", "default"},
            {"Rumble Royalty", "Playlist", "purple", "pink"},
            {"Snow Day Sniper", "Playlist", "white", "sky"},
            {"Hoops Hotshot", "Playlist", "orange", "saffron"},
            {"Dropshot Demolisher", "Playlist", "crimson", "orange"},
            {"Workshop Wizard", "Community", "lime", "forest"},
            {"Custom Trainer", "Community", "sky", "default"},
            {"Speedrunner", "Community", "saffron", "lime"},
        };
        for (const Seed& seed : seeds) {
            titles_.push_back(Title{std::string("title/") + seed.text, seed.text, seed.source,
                                    seed.color, seed.glow, false});
        }
        LoadFullCatalog();
        titles_.push_back(Title{"custom-1", "RocketSwap", "Custom", "default", "cobalt", true});
        LoadPrepared();
        RefreshCustomTitles();
        SavePrepared();
        // Keep the signed catalog proxy armed while RocketSwap is open, even
        // when Rocket League is launched from Epic instead of this app's button.
        if (!ProcessRunning(L"RocketLeague.exe")) StartPreparedProxy();
    }

    const std::vector<Title>& All() const override { return titles_; }
    const std::vector<TitleColor>& Colors() const override { return colors_; }

    const TitleColor* FindColor(const std::string& id) const override {
        const auto it = colorIndex_.find(id);
        return it == colorIndex_.end() ? &colors_.front() : &colors_[it->second];
    }

    std::string EquippedTitleId() const override { return equipped_; }
    std::vector<std::string> DetectOwnedTitleIds(std::string& error) const override {
        error.clear();
        const auto helper = ExecutableFolder() / L"assets" / L"tools" / L"save-data" /
                            L"RocketSwap.SaveDataBridge.exe";
        if (!std::filesystem::is_regular_file(helper)) {
            error = "The local title reader is missing."; return {};
        }
        const std::string output = RunCapturedTool(helper, L"--list-owned-titles", 30000, error);
        if (output.empty()) return {};
        try {
            const nlohmann::json result = nlohmann::json::parse(output);
            if (!result.value("success", false) || !result.contains("ownedTitleIds") ||
                !result["ownedTitleIds"].is_array()) throw std::runtime_error("invalid response");
            std::vector<std::string> ids;
            for (const auto& value : result["ownedTitleIds"]) {
                if (value.is_string() && !value.get_ref<const std::string&>().empty())
                    ids.push_back(value.get<std::string>());
            }
            std::sort(ids.begin(), ids.end()); ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
            if (ids.empty()) error = "No owned player titles were found in the local save.";
            return ids;
        } catch (...) {
            error = "The local title inventory response could not be read."; return {};
        }
    }
    std::string SpawnCustomTitle(const std::string& text, const std::string& color, const std::string& glow) override {
        std::lock_guard lock(catalogOperationMutex_);
        if (ProcessRunning(L"RocketLeague.exe"))
            return "Close Rocket League before creating a custom title, then launch it through RocketSwap.";
        // Count UTF-16 characters exactly as the game's catalog does, rejecting
        // malformed UTF-8 and embedded controls before persisting a definition.
        const int length = text.size() <= 128 ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
            text.data(), static_cast<int>(text.size()), nullptr, 0) : 0;
        std::wstring wideText(static_cast<std::size_t>(std::max(0, length)), L'\0');
        if (length > 0) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                          static_cast<int>(text.size()), wideText.data(), length);
        if (wideText.empty() || wideText.size() > 32 ||
            std::all_of(wideText.begin(), wideText.end(), [](wchar_t ch) { return std::iswspace(ch); }) ||
            std::any_of(wideText.begin(), wideText.end(), [](wchar_t ch) { return ch < 32 || (ch >= 127 && ch <= 159); }))
            return "Enter a custom title of 1 to 32 characters, without control characters.";
        auto normalize = [](std::string value) {
            if (value.size() != 7 || value[0] != '#' ||
                !std::all_of(value.begin()+1, value.end(), [](unsigned char ch) { return std::isxdigit(ch); })) return std::string{};
            for (char& ch : value) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            return value;
        };
        const auto foreground = normalize(color), halo = normalize(glow);
        if (foreground.empty() || halo.empty()) return "Choose valid text and glow colors.";
        std::string id;
        for (const auto& definition : customTitles_)
            if (definition.visualText == text && definition.visualColor == foreground && definition.visualGlow == halo)
                id = definition.sourceId;
        if (id.empty()) {
            GUID guid{};
            if (FAILED(CoCreateGuid(&guid))) return "The custom title ID could not be created.";
            char value[64]{};
            std::snprintf(value, sizeof(value), "RS_Custom_%08lx%04x%04x%02x%02x%02x%02x%02x%02x%02x%02x",
                guid.Data1, guid.Data2, guid.Data3, guid.Data4[0], guid.Data4[1], guid.Data4[2], guid.Data4[3],
                guid.Data4[4], guid.Data4[5], guid.Data4[6], guid.Data4[7]);
            id = value;
            customTitles_.push_back({id, text, "custom-spawn", text, "", foreground, halo});
            if (!SavePrepared()) { customTitles_.pop_back(); return lastError_; }
        }
        return DeliverTitle(id, true);
    }
    void RefreshCustomTitles() override {
        std::lock_guard lock(catalogOperationMutex_);
        titles_.erase(std::remove_if(titles_.begin(), titles_.end(), [](const Title& title) {
            return title.id.rfind("RS_Custom_", 0) == 0;
        }), titles_.end());
        auto colorId = [&](std::string hex) {
            if (!hex.empty() && hex[0] == '#') hex.erase(0,1);
            const std::string id = "hex-" + hex;
            if (!colorIndex_.contains(id)) {
                unsigned int rgb=0;std::stringstream input;input<<std::hex<<hex;input>>rgb;
                colorIndex_[id]=colors_.size();colors_.push_back({id,"#"+hex,rgb});
            }
            return id;
        };
        for (const auto& definition : customTitles_)
            titles_.push_back({definition.sourceId, definition.visualText, "Custom", colorId(definition.visualColor),
                               colorId(definition.visualGlow), false});
    }
    std::string SpawnTitle(const std::string& titleId) override {
        std::lock_guard lock(catalogOperationMutex_);
        if (titleId.rfind("RS_Custom_", 0) == 0 && ProcessRunning(L"RocketLeague.exe"))
            return "Close Rocket League before spawning custom titles, then launch through RocketSwap.";
        if (std::none_of(titles_.begin(), titles_.end(), [&](const Title& title) { return title.id == titleId && !title.custom; }))
            return "Select a catalogue title.";
        return DeliverTitle(titleId, titleId.rfind("RS_Custom_", 0) == 0);
    }
    std::string DeliverTitle(const std::string& titleId, bool requireClosedGame = false) {
        if (requireClosedGame && ProcessRunning(L"RocketLeague.exe"))
            return "Close Rocket League before spawning custom titles, then launch through RocketSwap.";
        if (!ProcessRunning(L"RocketLeague.exe")) {
            // Save a genuine TitleId attribute before the next game launch.
            // The shared proxy also needs to be ready so the client can keep
            // that local instance when its scoreboard loadout is validated.
            if (!StartPreparedProxy()) return lastError_.empty() ?
                "RocketSwap could not prepare local titles for the next game launch." : lastError_;
            const auto helper = ExecutableFolder() / L"assets" / L"tools" / L"save-data" /
                                L"RocketSwap.SaveDataBridge.exe";
            if (!std::filesystem::is_regular_file(helper))
                return "The local title inventory helper is missing.";
            if (requireClosedGame && ProcessRunning(L"RocketLeague.exe"))
                return "Close Rocket League before spawning custom titles, then launch through RocketSwap.";
            std::string error;
            const std::wstring arguments = L"--product-id 3036 --title-id " +
                QuoteArgument(Wide(titleId)) + L" --apply --register-only";
            const std::string output = RunCapturedTool(helper, arguments, 180000, error);
            if (output.empty()) return error.empty() ?
                "The title could not be saved to local inventory." : error;
            return {};
        }
        auto& runtime = InProcessTitleRuntime();
        if (!runtime.spawnLive) return "Restart RocketSwap with the updated live inventory helper.";
        const auto request = nlohmann::json::array({{{"productId", 3036}, {"paintId", 0}, {"titleId", titleId}}});
        wchar_t response[4096]{};
        const int code = runtime.spawnLive(Wide(request.dump()).c_str(), response, static_cast<int>(std::size(response)));
        try {
            const auto result = nlohmann::json::parse(Narrow(response));
            if (code != 0 || !result.value("success", false))
                return result.value("error", std::string("Live title delivery failed."));
            return {};
        } catch (...) { return "The live inventory helper returned an unreadable reply."; }
    }
    std::string SpawnAllTitles(std::size_t& added, std::size_t& skipped) override {
        added = skipped = 0;
        if (!ProcessRunning(L"RocketLeague.exe"))
            return "Launch Rocket League through RocketSwap before spawning titles.";
        auto& runtime = InProcessTitleRuntime();
        if (!runtime.spawnLive)
            return "Restart RocketSwap with the updated live inventory helper.";
        nlohmann::json request = nlohmann::json::array();
        for (const Title& title : All()) {
            if (!title.custom && !title.id.empty())
                request.push_back({{"productId", 3036}, {"paintId", 0}, {"titleId", title.id}});
        }
        if (request.empty()) return "No catalogue titles are available to spawn.";
        wchar_t response[4096]{};
        const int code = runtime.spawnLive(Wide(request.dump()).c_str(), response,
                                           static_cast<int>(std::size(response)));
        try {
            const auto result = nlohmann::json::parse(Narrow(response));
            if (code != 0 || !result.value("success", false))
                return result.value("error", std::string("Live title delivery failed."));
            added = result.value("added", std::size_t{0});
            skipped = result.value("skipped", std::size_t{0});
            return {};
        } catch (...) { return "The live inventory helper returned an unreadable reply."; }
    }
    void SetEquippedTitle(const std::string& titleId) override { equipped_ = titleId; }
    const std::vector<PreparedTitleSwap>& PreparedSwaps() const override { return prepared_; }
    bool RevertPreparedSwap(const std::string& sourceId) override {
        std::lock_guard lock(catalogOperationMutex_);
        const auto oldSize = prepared_.size();
        prepared_.erase(std::remove_if(prepared_.begin(), prepared_.end(),
            [&](const PreparedTitleSwap& swap) { return swap.sourceId == sourceId; }), prepared_.end());
        if (prepared_.size() == oldSize) return false;
        return SavePrepared();
    }
    bool RevertAllPreparedSwaps() override {
        std::lock_guard lock(catalogOperationMutex_);
        if (prepared_.empty()) return true;
        auto previous = std::move(prepared_);
        prepared_.clear();
        if (SavePrepared()) return true;
        prepared_ = std::move(previous);
        return false;
    }

    bool PrepareSwap(const Title& target, const Title& visual, const std::string& visualText,
                     const std::string& colorId, const std::string& glowId) override {
        std::lock_guard lock(catalogOperationMutex_);
        lastError_.clear();
        auto resolveHex = [&](const std::string& value, const char* fallback) {
            if (value.size() == 7 && value[0] == '#' && std::all_of(value.begin() + 1, value.end(),
                    [](unsigned char ch) { return std::isxdigit(ch) != 0; })) return value.substr(1);
            const TitleColor* color = FindColor(value); char hex[8];
            std::snprintf(hex, sizeof(hex), "%06X", color ? color->rgb : 0u);
            return std::string(color ? hex : fallback);
        };
        if (swapFile_.empty()) {
            lastError_ = "The local application-data folder could not be found."; return false;
        }
        std::error_code ec; std::filesystem::create_directories(swapFile_.parent_path(), ec);
        const std::string colorHex = resolveHex(colorId, "FFFFFF");
        const std::string glowHex = resolveHex(glowId, "000000");
        PreparedTitleSwap next{target.id, target.text, visual.id, visualText, visual.source,
                               "#" + colorHex, "#" + glowHex};
        auto existing = std::find_if(prepared_.begin(), prepared_.end(),
            [&](const PreparedTitleSwap& swap) { return swap.sourceId == target.id; });
        if (existing == prepared_.end()) prepared_.push_back(std::move(next));
        else *existing = std::move(next);
        equipped_ = visual.id; return SavePrepared();
    }

    const ArenaThemeConfig& ArenaTheme() const override { return arenaTheme_; }
    const PlaylistReskinConfig& PlaylistReskin() const override { return playlistReskin_; }
    const ExtendedCameraConfig& ExtendedCamera() const override { return extendedCamera_; }
    const MainMenuBackgroundConfig& MainMenuBackground() const override { return mainMenuBackground_; }
    bool SetArenaTheme(const ArenaThemeConfig& config) override {
        std::lock_guard lock(catalogOperationMutex_);
        arenaTheme_ = config;
        if (!SavePrepared()) return false;
        // Arena preparation requires a closed game. Save independently of
        // proxy startup; the launch path starts/reloads the saved configuration.
        return true;
    }
    void MarkArenaThemeReverted() override {
        std::lock_guard lock(catalogOperationMutex_);
        if (!arenaTheme_.enabled) return;
        arenaTheme_.enabled = false;
        SavePrepared();
    }
    bool SetPlaylistReskin(const PlaylistReskinConfig& config) override {
        std::lock_guard lock(catalogOperationMutex_);
        playlistReskin_ = config;
        if (!SavePrepared()) return false;
        return StartPreparedProxy();
    }
    bool SetExtendedCamera(const ExtendedCameraConfig& config) override {
        std::lock_guard lock(catalogOperationMutex_);
        extendedCamera_ = config;
        if (!SavePrepared()) return false;
        return StartPreparedProxy();
    }
    bool SetMainMenuBackground(const MainMenuBackgroundConfig& config) override {
        std::lock_guard lock(catalogOperationMutex_);
        if (const auto season = rs::app::HolidayEvent::LobbySeason()) {
            lastError_ = std::string("Lobby is locked while ") +
                (*season == rs::app::BrandingSeason::NewYear ? "New Year" : "Christmas") +
                " Branding (Intro + Lobby) is active. Switch to Intro only or Off first.";
            return false;
        }
        if (config.enabled && !SupportedLobbyBackground(config.id, config.extra && ExtraLobbyReady())) {
            lastError_ = "This arena has no working lobby loading path in this Rocket League version.";
            return false;
        }
        const auto previous = mainMenuBackground_;
        mainMenuBackground_ = config;
        if (SavePrepared()) {
            // Preserve explicit default requests even when the catalog is empty.
            const nlohmann::json live{{"Enabled", config.enabled}, {"ID", config.id}};
            std::error_code folderError;
            std::filesystem::create_directories(swapFile_.parent_path() / L"Profiles", folderError);
            if (WritePreparedConfig(swapFile_.parent_path() / L"Profiles/lobby.json", live.dump()))
                return true;
            mainMenuBackground_ = previous;
            SavePrepared();
            lastError_ = "The live lobby choice could not be saved.";
            return false;
        }
        mainMenuBackground_ = previous;
        return false;
    }

    bool StartPreparedProxy() override {
        std::lock_guard lock(catalogOperationMutex_);
        if (!EnsureSessionRecovery(lastError_)) return false;
        if (mainMenuBackground_.extra && !ExtraLobbyReady()) {
            mainMenuBackground_.extra = false;
            if (!SupportedLobbyBackground(mainMenuBackground_.id)) mainMenuBackground_.enabled = false;
            SavePrepared();
        }
        lastError_.clear();
        if (!HasPreparedCatalogChanges()) return true;
        if (swapFile_.empty() || !std::filesystem::is_regular_file(swapFile_)) {
            lastError_ = "The live catalog configuration file is missing."; return false;
        }
        auto& runtime = InProcessTitleRuntime();
        if (!runtime.start) { lastError_ = runtime.error; return false; }
        if (runtime.start(swapFile_.c_str()) != 0) {
            wchar_t detail[2048]{};
            if (runtime.lastError) runtime.lastError(detail, static_cast<int>(std::size(detail)));
            const auto cause = detail[0] ? Narrow(detail) : std::string{};
            if (cause.starts_with("Close Rocket League,")) {
                lastError_ = cause;
                return false;
            }
            const auto publicMessage = cause.find("\nTechnical cause:\n") != std::string::npos
                ? rs::ui::PublicError(cause)
                : "Items and titles could not be prepared. Restart RocketSwap and retry. [RS-H01]";
            rs::ui::LogErrorDetailed("Items and titles", publicMessage,
                detail[0] ? Narrow(detail) : "Title proxy startup returned a failure without detail.");
            lastError_ = publicMessage;
            return false;
        }
        if (!StartCleanupWatchdog()) {
            const DWORD watcherError = GetLastError();
            if (runtime.cleanup) runtime.cleanup(nullptr);
            lastError_ = HelperLaunchError(watcherError);
            rs::ui::LogErrorDetailed("Items and titles",
                lastError_,
                "Watcher executable was missing or Windows CreateProcess failed (error " +
                    std::to_string(watcherError) + ").");
            return false;
        }
        return true;
    }
    std::pair<bool, std::string> FixItemsAndTitles() override {
        std::lock_guard lock(catalogOperationMutex_);
        if (ProcessRunning(L"RocketLeague.exe"))
            return {false,"Close Rocket League before fixing items and titles."};
        const auto files = RepairTitleRuntimeFiles();
        if (!files.first) return files;
        // Loaded runtime files cannot safely be hot-swapped. A new app process
        // must pick up replacements, including failures cached by hostfxr.
        if (!files.second.starts_with("All helper files passed verification"))
            return {false,"Required files were restored. Restart RocketSwap, then try Fix items and titles again."};
        if (!SavePrepared())
            return {false,"The saved item and title settings could not be prepared. Check folder permissions and retry."};
        auto& runtime = InProcessTitleRuntime();
        if (!runtime.repair)
            return {false,"Restart RocketSwap to reload the repaired files, then try Fix items and titles again. [RS-H01]"};
        wchar_t output[32768]{};
        if (runtime.repair(swapFile_.c_str(), output, static_cast<int>(std::size(output))) != 0)
            return {false,"The recovery result could not be read. Restart RocketSwap and retry. [RS-H01]"};
        try {
            const auto result = nlohmann::json::parse(Narrow(output));
            const bool ready = result.value("success", false);
            const std::string message = result.value("message", "Items and titles could not be checked. [RS-H01]");
            if (!ready) {
                rs::ui::LogErrorDetailed("Items and titles", message, result.value("technicalReason", ""));
                return {false, message};
            }
            if (!StartCleanupWatchdog()) {
                const DWORD watcherError = GetLastError();
                if (runtime.cleanup) runtime.cleanup(nullptr);
                lastError_ = HelperLaunchError(watcherError);
                rs::ui::LogErrorDetailed("Items and titles", lastError_,
                    "Recovery watchdog CreateProcess failed: " + std::to_string(watcherError));
                return {false,lastError_};
            }
            lastError_.clear();
            return {true, message};
        } catch (...) {
            return {false,"The recovery result could not be read. Restart RocketSwap and retry. [RS-H01]"};
        }
    }
    bool StopPreparedProxy() override {
        std::lock_guard lock(catalogOperationMutex_);
        auto& runtime = InProcessTitleRuntime();
        if (!runtime.cleanup || runtime.cleanup(nullptr) != 0) {
            lastError_ = "The item/title proxy could not finish cleanup. Retry Close; recovery state was retained.";
            return false;
        }
        return true;
    }
    const std::string& LastError() const override { return lastError_; }

private:
    std::recursive_mutex catalogOperationMutex_;
    bool StartCleanupWatchdog() {
        if (cleanupWatchdogStarted_) return true;
        const auto helper = ExecutableFolder() / L"assets" / L"tools" / L"title-proxy" /
                            L"RocketSwap.TitleProxyHost.exe";
        if (!std::filesystem::is_regular_file(helper)) {
            SetLastError(ERROR_FILE_NOT_FOUND);
            return false;
        }
        std::wstring command = L"\"" + helper.wstring() + L"\" watch " +
                               std::to_wstring(GetCurrentProcessId());
        STARTUPINFOW startup{sizeof(startup)};
        startup.dwFlags = STARTF_USESHOWWINDOW;
        startup.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(helper.c_str(), command.data(), nullptr, nullptr, FALSE,
                            CREATE_NO_WINDOW, nullptr, helper.parent_path().c_str(),
                            &startup, &process)) return false;
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        cleanupWatchdogStarted_ = true;
        return true;
    }

    bool HasPreparedCatalogChanges() const {
        return true;  // Keep the shared live inventory connection available.
    }

    void LoadPrepared() {
        if (!std::filesystem::is_regular_file(swapFile_)) return;
        try {
            std::ifstream input(swapFile_, std::ios::binary);
            nlohmann::json root; input >> root;
            // Backward compatibility with the previous titles-only array.
            const nlohmann::json* titles = root.is_array() ? &root :
                (root.contains("Titles") && root["Titles"].is_array() ? &root["Titles"] : nullptr);
            if (titles) for (const auto& item : *titles) {
                PreparedTitleSwap swap{
                    item.value("SourceId", ""), item.value("SourceText", ""),
                    item.value("VisualId", ""), item.value("VisualText", ""),
                    item.value("VisualCategory", ""), item.value("VisualColor", ""),
                    item.value("VisualGlow", "")};
                if (!swap.sourceId.empty() && !swap.visualId.empty()) prepared_.push_back(std::move(swap));
            }
            if (root.is_object() && root.contains("CustomTitles") && root["CustomTitles"].is_array()) {
                for (const auto& item : root["CustomTitles"]) {
                    const std::string id=item.value("SourceId", ""), text=item.value("VisualText", "");
                    if (id.rfind("RS_Custom_",0)!=0 || text.empty()) continue;
                    customTitles_.push_back({id,text,"custom-spawn",text,"",item.value("VisualColor","#FFFFFF"),item.value("VisualGlow","#000000")});
                }
            }
            if (root.is_object() && root.contains("ArenaTheme")) {
                const auto& item = root["ArenaTheme"];
                arenaTheme_.enabled = item.value("Enabled", false);
                arenaTheme_.name = item.value("Name", arenaTheme_.name);
                arenaTheme_.blueColor = item.value("BlueColor", arenaTheme_.blueColor);
                arenaTheme_.orangeColor = item.value("OrangeColor", arenaTheme_.orangeColor);
            }
            // Playlist Reskin was removed. Never reactivate a value persisted by
            // an older RocketSwap build.
            playlistReskin_.enabled = false;
            if (root.is_object() && root.contains("ExtendedCamera")) {
                extendedCamera_.enabled = root["ExtendedCamera"].value("Enabled", false);
            }
            if (root.is_object() && root.contains("MainMenuBackground")) {
                const auto& item = root["MainMenuBackground"];
                mainMenuBackground_.enabled = item.value("Enabled", false);
                mainMenuBackground_.id = item.value("ID", mainMenuBackground_.id);
                mainMenuBackground_.extra = item.value("Extra", false) && ExtraLobbyReady();
                if (!SupportedLobbyBackground(mainMenuBackground_.id, mainMenuBackground_.extra)) mainMenuBackground_.enabled = false;
            }
            if (!prepared_.empty()) equipped_ = prepared_.back().visualId;
        } catch (...) {
            // Leave defaults active; the next successful edit replaces the bad file atomically.
        }
    }

    bool SavePrepared() {
        std::lock_guard lock(catalogOperationMutex_);
        std::error_code ec; std::filesystem::create_directories(swapFile_.parent_path(), ec);
        if (!HasPreparedCatalogChanges()) { std::filesystem::remove(swapFile_, ec); equipped_.clear(); return true; }
        nlohmann::json root = nlohmann::json::object();
        if (std::filesystem::is_regular_file(swapFile_)) {
            try {
                std::ifstream existingInput(swapFile_, std::ios::binary);
                nlohmann::json existing; existingInput >> existing;
                if (existing.is_object()) root = std::move(existing);
                else if (existing.is_array()) root["Titles"] = std::move(existing);
            } catch (...) { root = nlohmann::json::object(); }
        }
        root["DiscoveryCapture"] = false;
        root["LiveInventoryEnabled"] = true;
        root["Titles"] = nlohmann::json::array();
        for (const auto& s : prepared_) root["Titles"].push_back({
            {"SourceId", s.sourceId}, {"SourceText", s.sourceText}, {"VisualId", s.visualId},
            {"VisualText", s.visualText}, {"VisualCategory", s.visualCategory},
            {"VisualColor", s.visualColor}, {"VisualGlow", s.visualGlow}, {"VisualSortPriority", 0}});
        root["CustomTitles"] = nlohmann::json::array();
        for (const auto& definition : customTitles_) root["CustomTitles"].push_back({
            {"SourceId",definition.sourceId},{"SourceText",definition.visualText},{"VisualId","custom-spawn"},
            {"VisualText",definition.visualText},{"VisualColor",definition.visualColor},{"VisualGlow",definition.visualGlow}});
        root["ArenaTheme"] = {{"Enabled", arenaTheme_.enabled}, {"Name", arenaTheme_.name},
            {"BlueColor", arenaTheme_.blueColor}, {"OrangeColor", arenaTheme_.orangeColor}};
        root["PlaylistReskin"] = {{"Enabled", false},
            {"PlaylistId", playlistReskin_.playlistId}, {"Name", playlistReskin_.name},
            {"Description", playlistReskin_.description}};
        root["ExtendedCamera"] = {{"Enabled", extendedCamera_.enabled}};
        root["MainMenuBackground"] = {{"Enabled", mainMenuBackground_.enabled},
                                       {"Extra", mainMenuBackground_.extra},
                                       {"ID", mainMenuBackground_.id}};
        if (!WritePreparedConfig(swapFile_, root.dump(2))) {
            lastError_ = "The saved item and title settings are busy or could not be written. Retry after cloud sync or other file operations finish.";
            return false;
        }
        equipped_ = prepared_.empty() ? std::string{} : prepared_.back().visualId;
        return true;
    }
    void LoadFullCatalog() {
        std::ifstream input(ExecutableFolder() / L"assets" / L"catalog" / L"titles.tsv", std::ios::binary);
        std::vector<Title> loaded; std::string line;
        auto colorId = [&](std::string hex) { if (!hex.empty() && hex[0] == '#') hex.erase(0, 1);
            if (hex.size() != 6) return std::string("default"); const std::string id = "hex-" + hex;
            if (colorIndex_.find(id) == colorIndex_.end()) { unsigned int rgb = 0; std::stringstream ss; ss << std::hex << hex; ss >> rgb;
                colorIndex_[id] = colors_.size(); colors_.push_back({id, "#" + hex, rgb}); } return id; };
        while (std::getline(input, line)) { if (!line.empty() && line.back() == '\r') line.pop_back();
            std::vector<std::string> f; size_t p = 0; while (true) { size_t t=line.find('\t',p); f.push_back(line.substr(p,t==std::string::npos?t:t-p)); if(t==std::string::npos)break;p=t+1; }
            if (f.size() >= 5) loaded.push_back({f[0], f[1], f[2].empty()?"Player Title":f[2], colorId(f[3]), colorId(f[4]), false}); }
        if (!loaded.empty()) titles_ = std::move(loaded);
    }
    std::vector<Title> titles_;
    std::vector<TitleColor> colors_;
    std::unordered_map<std::string, size_t> colorIndex_;
    std::string equipped_;
    std::vector<PreparedTitleSwap> prepared_;
    std::vector<PreparedTitleSwap> customTitles_;
    ArenaThemeConfig arenaTheme_;
    PlaylistReskinConfig playlistReskin_;
    ExtendedCameraConfig extendedCamera_;
    MainMenuBackgroundConfig mainMenuBackground_;
    std::filesystem::path swapFile_;
    std::string lastError_;
    bool cleanupWatchdogStarted_ = false;
};

class WorkshopCatalog final : public IWorkshopCatalog {
public:
    WorkshopCatalog() {
        struct Seed {
            const char* name;
            const char* author;
            const char* category;
            const char* description;
            float sizeMb;
            int subscribers;
            const char* updated;
            bool installed;
        };
        constexpr Seed seeds[] = {
            {"Dribbling Challenge 2", "Mmob", "Training",
             "Twenty progressively harder dribble and flick scenarios with reset triggers.",
             84.2f, 412000, "Updated 3 weeks ago", true},
            {"Rings Map â€” Speed Edition", "Lethamyr", "Obstacle Course",
             "The classic aerial ring course rebuilt with wider gates and faster respawns.",
             162.5f, 1280000, "Updated 6 days ago", true},
            {"Aim Trainer", "Poquito", "Training",
             "Randomised shot generator with adjustable ball speed and spawn distance.",
             48.9f, 233500, "Updated 2 months ago", false},
            {"Wall Dash Course", "SpaceDust", "Obstacle Course",
             "Fifty checkpoints focused on wall driving and controlled recoveries.",
             71.3f, 96400, "Updated 5 weeks ago", false},
            {"Freeplay Arena â€” Neon", "Kaydop", "Freeplay",
             "Minimal training pitch with adjustable lighting and no crowd geometry.",
             39.7f, 187900, "Updated 8 days ago", true},
            {"Musty Flick Trainer", "Amustycow", "Training",
             "Isolated setup drills for the flick, with slow-motion replay markers.",
             55.1f, 664200, "Updated 4 months ago", false},
            {"Basketball Court", "Jhzer", "Game Mode",
             "Full hoops court with adjustable rim height and a shot clock.",
             112.8f, 74300, "Updated 11 months ago", false},
            {"Parkour Gauntlet", "Lethamyr", "Obstacle Course",
             "Long-form parkour run mixing wall transitions with narrow ledges.",
             208.4f, 502100, "Updated 2 weeks ago", false},
            {"Ceiling Shot Lab", "Fluump", "Training",
             "Ceiling pinch and reset practice with configurable ball restitution.",
             62.0f, 145600, "Updated 7 weeks ago", false},
            {"Dropshot Practice", "Sizz", "Game Mode",
             "Damage-tile arena for solo dropshot practice against a static wall.",
             97.6f, 51800, "Updated 1 year ago", false},
            {"Speed Jump Rings", "Mmob", "Obstacle Course",
             "Boost-limited ring run that rewards efficient wave dashes.",
             88.3f, 318700, "Updated 3 days ago", false},
            {"Goalie Training Pack", "Squishy", "Training",
             "Shot repetition map with three difficulty presets and save counters.",
             43.5f, 129400, "Updated 5 months ago", false},
            {"Neon Heights", "Nachoo", "Freeplay",
             "Elevated night-time pitch with reflective flooring and soft ambient light.",
             134.9f, 88100, "Updated 6 weeks ago", false},
            {"Backboard Bounce", "Flakes", "Training",
             "Repeating backboard feeds for reading bounce angles off the wall.",
             51.2f, 62300, "Updated 9 months ago", false},
            {"Pillar Practice", "Ronaldo7", "Training",
             "Corner and pillar clearance drills with automatic ball resets.",
             46.8f, 40200, "Updated 2 months ago", false},
            {"Underwater Arena", "Lethamyr", "Game Mode",
             "Low-gravity underwater pitch with modified ball drag.",
             176.2f, 720400, "Updated 4 weeks ago", false},
        };
        int id = 0;
        for (const Seed& seed : seeds) {
            WorkshopMap map;
            map.id = "map/" + std::to_string(id++);
            map.name = seed.name;
            map.author = seed.author;
            map.category = seed.category;
            map.description = seed.description;
            map.sizeMb = seed.sizeMb;
            map.subscribers = seed.subscribers;
            map.updated = seed.updated;
            map.installed = seed.installed;
            maps_.push_back(std::move(map));
        }
        LoadRealCatalog();
    }

    const std::vector<WorkshopMap>& All() const override { return maps_; }

    void SetInstalled(const std::string& mapId, bool installed) override {
        for (WorkshopMap& map : maps_) {
            if (map.id == mapId) {
                map.installed = installed;
                return;
            }
        }
    }

    void SyncInstalled(const std::string& cooked) override {
        const auto slots = workshop::LoadInstalledSlots(Wide(cooked));
        for (WorkshopMap& map : maps_) {
            map.installed = std::any_of(slots.begin(), slots.end(), [&](const InstalledWorkshopSlot& s) {
                return s.mapId == map.id;
            });
        }
    }
    std::vector<InstalledWorkshopSlot> InstalledSlots(const std::string& cooked) override {
        auto slots = workshop::LoadInstalledSlots(Wide(cooked));
        for (WorkshopMap& map : maps_) {
            map.installed = std::any_of(slots.begin(), slots.end(), [&](const InstalledWorkshopSlot& s) {
                return s.mapId == map.id;
            });
        }
        return slots;
    }
    std::vector<PendingWorkshopInstall> PendingInstalls(const std::string& cooked) override {
        return workshop::LoadPendingInstalls(Wide(cooked));
    }
    std::vector<std::string> Arenas(const std::string& cooked) override {
        return workshop::DiscoverArenas(Wide(cooked), lastError_);
    }
    bool Install(const std::string& mapId, const std::string& cooked, const std::string& arena) override {
        { std::scoped_lock lock(statusMutex_); operationStatus_="Checking map page..."; }
        bool ok=false;
        workshop::InstalledMapReceipt receipt;
        try {
            ok=workshop::InstallMap(mapId,Wide(cooked),arena,lastError_,[this](const std::string& status){std::scoped_lock lock(statusMutex_);operationStatus_=status;}, {}, &receipt);
        } catch (const std::exception& ex) {
            lastError_=std::string("Workshop installation stopped safely: ")+ex.what();
        } catch (...) {
            lastError_="Workshop installation stopped safely because the downloader failed unexpectedly.";
        }
        if (ok) {
            InstalledWorkshopSlot slot = BuildSlotMetadata(mapId, arena);
            slot.installedSha256 = std::move(receipt.installedSha256);
            slot.dependencies = std::move(receipt.addedDependencies);
            RecordInstalledSlot(Wide(cooked), slot);
            std::string ignored;
            workshop::RemovePendingInstall(Wide(cooked), mapId, ignored);
            std::error_code ec;
            std::filesystem::remove_all(workshop::DefaultWorkshopStateRoot() / L"staged" / workshop::PathFromUtf8(mapId), ec);
            SyncInstalled(cooked);
        }
        { std::scoped_lock lock(statusMutex_); operationStatus_.clear(); }
        return ok;
    }
    bool QueueDownload(const std::string& mapId, const std::string& cooked,
                       const std::string& preferredArena = {},
                       PendingWorkshopInstall* outQueued = nullptr) override {
        if (outQueued) *outQueued = PendingWorkshopInstall{};
        lastError_.clear();
        const std::filesystem::path cookedPath = Wide(cooked);
        std::vector<std::string> arenas = workshop::DiscoverArenas(cookedPath, lastError_);
        if (arenas.empty()) {
            if (lastError_.empty()) {
                lastError_ = "Could not find Labs replacement arenas in CookedPCConsole.";
            }
            return false;
        }
        workshop::SortArenasForWorkshop(arenas);
        const auto slots = workshop::LoadInstalledSlots(cookedPath);
        const auto existingPending = workshop::LoadPendingInstalls(cookedPath);
        const std::string targetArena =
            workshop::PickNextAvailableArena(arenas, slots, existingPending, preferredArena);

        workshop::StagedMapPackage staged;
        if (!StageForCatalog(mapId, cookedPath, staged)) return false;

        const PendingWorkshopInstall pending = BuildPendingMetadata(mapId, targetArena, staged);
        if (!workshop::SavePendingInstall(cookedPath, pending, lastError_)) {
            return false;
        }
        if (outQueued) *outQueued = pending;
        return true;
    }
    WorkshopInstallOutcome DownloadAndInstall(const std::string& mapId, const std::string& cooked,
                                              const std::string& preferredArena = {}) override {
        WorkshopInstallOutcome outcome;
        lastError_.clear();
        std::string unusedAuthor, unusedCat, unusedThumb;
        FillCatalogMetadata(mapId, outcome.mapName, unusedAuthor, unusedCat, unusedThumb);

        const std::filesystem::path cookedPath = Wide(cooked);
        std::vector<std::string> arenas = workshop::DiscoverArenas(cookedPath, lastError_);
        if (arenas.empty()) {
            outcome.error = lastError_.empty()
                                ? "Could not find Labs replacement arenas in CookedPCConsole."
                                : lastError_;
            lastError_ = outcome.error;
            return outcome;
        }
        workshop::SortArenasForWorkshop(arenas);
        const auto slots = workshop::LoadInstalledSlots(cookedPath);
        const auto existingPending = workshop::LoadPendingInstalls(cookedPath);
        const std::string preferred =
            workshop::PickNextAvailableArena(arenas, slots, existingPending, preferredArena);

        workshop::StagedMapPackage staged;
        if (!StageForCatalog(mapId, cookedPath, staged)) {
            outcome.error = lastError_;
            return outcome;
        }

        auto isOccupied = [&](const std::string& arena) {
            return std::any_of(slots.begin(), slots.end(), [&](const InstalledWorkshopSlot& s) {
                       return _stricmp(s.arenaFile.c_str(), arena.c_str()) == 0;
                   }) ||
                   std::any_of(existingPending.begin(), existingPending.end(),
                               [&](const PendingWorkshopInstall& p) {
                                   return _stricmp(p.arenaFile.c_str(), arena.c_str()) == 0;
                               });
        };

        std::vector<std::string> candidates;
        auto pushCandidate = [&](const std::string& arena) {
            if (!workshop::FreeplaySupportedArena(arena)) return;
            if (std::any_of(candidates.begin(), candidates.end(), [&](const std::string& existing) {
                    return _stricmp(existing.c_str(), arena.c_str()) == 0;
                })) {
                return;
            }
            candidates.push_back(arena);
        };
        pushCandidate(preferred);
        for (const std::string& arena : arenas) {
            if (!isOccupied(arena)) pushCandidate(arena);
        }
        for (const std::string& arena : arenas) {
            pushCandidate(arena);
        }
        if (candidates.empty()) candidates.push_back(preferred);

        std::string commitErr;
        for (const std::string& candidate : candidates) {
            const std::string label = workshop::ArenaDisplayLabel(candidate);
            {
                std::scoped_lock lock(statusMutex_);
                operationStatus_ = "Installing into " + label + "...";
            }
            workshop::InstalledMapReceipt receipt;
            if (workshop::CommitStagedMap(
                    staged.mapFile, staged.dependencies, cookedPath, candidate, commitErr,
                    [this](const std::string& status) {
                        std::scoped_lock lock(statusMutex_);
                        operationStatus_ = status;
                    },
                    {}, &receipt, /*allowWhileGameRunning=*/true)) {
                InstalledWorkshopSlot slot = BuildSlotMetadata(mapId, candidate);
                slot.installedSha256 = std::move(receipt.installedSha256);
                slot.dependencies = std::move(receipt.addedDependencies);
                RecordInstalledSlot(cookedPath, slot);
                std::string ignored;
                workshop::RemovePendingInstall(cookedPath, mapId, ignored);
                std::error_code ec;
                std::filesystem::remove_all(staged.stageDir, ec);
                SyncInstalled(cooked);
                { std::scoped_lock lock(statusMutex_); operationStatus_.clear(); }

                outcome.ok = true;
                outcome.installedLive = true;
                outcome.arenaFile = candidate;
                outcome.arenaLabel = label;
                outcome.mapName = slot.mapName;
                return outcome;
            }
        }
        { std::scoped_lock lock(statusMutex_); operationStatus_.clear(); }

        if (workshop::IsGameRunning()) {
            const PendingWorkshopInstall pending = BuildPendingMetadata(mapId, preferred, staged);
            std::string queueErr;
            if (workshop::SavePendingInstall(cookedPath, pending, queueErr)) {
                outcome.ok = true;
                outcome.queuedForExit = true;
                outcome.arenaFile = pending.arenaFile;
                outcome.arenaLabel = pending.arenaLabel;
                return outcome;
            }
            outcome.error = queueErr.empty() ? commitErr : queueErr;
        } else {
            outcome.error = commitErr;
        }
        lastError_ = outcome.error;
        return outcome;
    }
    bool InstallPending(const std::string& cooked, int* installedCount = nullptr) override {
        if (installedCount) *installedCount = 0;
        lastError_.clear();
        const std::filesystem::path cookedPath = Wide(cooked);
        if (cookedPath.empty()) return true;
        const auto pending = workshop::LoadPendingInstalls(cookedPath);
        if (pending.empty()) return true;
        if (workshop::IsGameRunning()) {
            lastError_ = "Close Rocket League before installing queued Workshop maps.";
            return false;
        }

        int committed = 0;
        bool allOk = true;
        std::string firstError;
        for (const PendingWorkshopInstall& item : pending) {
            const std::filesystem::path stageDir = workshop::PathFromUtf8(item.stageDir);
            const std::filesystem::path stagedMap = stageDir / workshop::PathFromUtf8(item.stagedMapFile);
            std::vector<std::filesystem::path> depPaths;
            depPaths.reserve(item.dependencies.size());
            for (const std::string& dep : item.dependencies) {
                depPaths.push_back(stageDir / L"deps" / workshop::PathFromUtf8(dep));
            }
            { std::scoped_lock lock(statusMutex_); operationStatus_ = "Installing " + item.mapName + "..."; }
            workshop::InstalledMapReceipt receipt;
            std::string itemError;
            if (!workshop::CommitStagedMap(
                    stagedMap, depPaths, cookedPath, item.arenaFile, itemError,
                    [this](const std::string& status) {
                        std::scoped_lock lock(statusMutex_);
                        operationStatus_ = status;
                    },
                    {}, &receipt)) {
                allOk = false;
                if (firstError.empty()) firstError = itemError;
                rs::ui::LogWarning("Workshop", "Pending install failed for " + item.mapName + ": " + itemError);
                continue;
            }
            InstalledWorkshopSlot slot;
            slot.arenaFile = item.arenaFile;
            slot.arenaLabel = item.arenaLabel;
            slot.mapId = item.mapId;
            slot.mapName = item.mapName;
            slot.author = item.author;
            slot.category = item.category;
            slot.thumbnailPath = item.thumbnailPath;
            slot.installedSha256 = std::move(receipt.installedSha256);
            slot.dependencies = std::move(receipt.addedDependencies);
            RecordInstalledSlot(cookedPath, slot);
            std::string ignored;
            workshop::RemovePendingInstall(cookedPath, item.mapId, ignored);
            std::error_code ec;
            std::filesystem::remove_all(stageDir, ec);
            ++committed;
        }
        { std::scoped_lock lock(statusMutex_); operationStatus_.clear(); }
        if (committed > 0) SyncInstalled(cooked);
        if (!firstError.empty()) lastError_ = firstError;
        if (installedCount) *installedCount = committed;
        return allOk;
    }
    bool Restore(const std::string& cooked, const std::string& arena) override {
        if (!workshop::RestoreArena(Wide(cooked), arena, lastError_)) return false;
        std::vector<std::string> unusedDeps;
        std::string slotError;
        if (workshop::RemoveInstalledSlot(Wide(cooked), arena, unusedDeps, slotError)) {
            workshop::RemoveUnusedDependencies(Wide(cooked), unusedDeps);
        }
        SyncInstalled(cooked);
        return true;
    }
    bool RestoreAll(const std::string& cooked) override {
        const auto slots = workshop::LoadInstalledSlots(Wide(cooked));
        if (slots.empty()) {
            lastError_ = "No pre-installed Workshop slots were found to restore.";
            return false;
        }
        for (const InstalledWorkshopSlot& slot : slots) {
            if (!Restore(cooked, slot.arenaFile)) return false;
        }
        return true;
    }
    bool RestoreArenaVisuals(const std::string& cooked) override {
        { std::scoped_lock lock(statusMutex_); operationStatus_="Restoring original arenas..."; }
        const bool ok=workshop::RestoreArenaAliases(Wide(cooked),lastError_,
            [this](const std::string& status){std::scoped_lock lock(statusMutex_);operationStatus_=status;});
        { std::scoped_lock lock(statusMutex_); operationStatus_.clear(); }
        return ok;
    }
    bool ArenaVisualActive(const std::string& cooked) const override {
        return workshop::ArenaAliasActive(Wide(cooked));
    }
    std::vector<ArenaVisualOption> MenuBackgrounds(const std::string& cooked) override {
        return workshop::DiscoverMenuBackgrounds(Wide(cooked), lastError_);
    }
    bool ApplyMenuBackground(const std::string& cooked, const std::string& backgroundFile) override {
        { std::scoped_lock lock(statusMutex_); operationStatus_="Preparing menu background backup..."; }
        const bool ok=workshop::ApplyMenuBackgroundAlias(Wide(cooked),backgroundFile,lastError_);
        { std::scoped_lock lock(statusMutex_); operationStatus_.clear(); }
        return ok;
    }
    bool RestoreMenuBackground(const std::string& cooked) override {
        const bool ok=workshop::RestoreMenuBackgroundAlias(Wide(cooked),lastError_);
        return ok;
    }
    bool MenuBackgroundActive(const std::string& cooked) const override {
        return workshop::MenuBackgroundAliasActive(Wide(cooked));
    }
    bool OpenFolder(const std::string& cooked) override {
        lastError_.clear(); if(!std::filesystem::is_directory(Wide(cooked))){lastError_="Rocket League's CookedPCConsole folder was not found.";return false;}
        return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr,L"open",Wide(cooked).c_str(),nullptr,nullptr,SW_SHOWNORMAL))>32;
    }
    const std::string& LastError() const override { return lastError_; }
    std::string OperationStatus() const override { std::scoped_lock lock(statusMutex_);return operationStatus_; }

private:
    void FillCatalogMetadata(const std::string& mapId, std::string& mapName, std::string& author,
                             std::string& category, std::string& thumbnailPath) const {
        for (const WorkshopMap& map : maps_) {
            if (map.id == mapId) {
                mapName = map.name;
                author = map.author;
                category = map.category;
                thumbnailPath = map.thumbnailPath;
                break;
            }
        }
        if (mapName.empty()) mapName = "Map #" + mapId;
    }

    InstalledWorkshopSlot BuildSlotMetadata(const std::string& mapId, const std::string& arena) const {
        InstalledWorkshopSlot slot;
        slot.arenaFile = arena;
        slot.arenaLabel = workshop::ArenaDisplayLabel(arena);
        slot.mapId = mapId;
        FillCatalogMetadata(mapId, slot.mapName, slot.author, slot.category, slot.thumbnailPath);
        return slot;
    }

    void RecordInstalledSlot(const std::filesystem::path& cookedPath,
                             const InstalledWorkshopSlot& slot) const {
        std::string slotError;
        if (!workshop::SaveInstalledSlot(cookedPath, slot, slotError) && !slotError.empty()) {
            rs::ui::LogWarning("Workshop", slotError);
        }
    }

    PendingWorkshopInstall BuildPendingMetadata(const std::string& mapId,
                                                const std::string& arena,
                                                const workshop::StagedMapPackage& staged) const {
        PendingWorkshopInstall pending;
        pending.arenaFile = arena;
        pending.arenaLabel = workshop::ArenaDisplayLabel(arena);
        pending.mapId = mapId;
        FillCatalogMetadata(mapId, pending.mapName, pending.author, pending.category, pending.thumbnailPath);
        pending.stageDir = workshop::PathToUtf8(staged.stageDir);
        pending.stagedMapFile = workshop::PathToUtf8(staged.mapFile.filename());
        for (const auto& dep : staged.dependencies) {
            std::string name = workshop::PathToUtf8(dep.filename());
            if (!name.empty()) pending.dependencies.push_back(std::move(name));
        }
        return pending;
    }

    bool StageForCatalog(const std::string& mapId, const std::filesystem::path& cookedPath,
                         workshop::StagedMapPackage& staged) {
        const std::filesystem::path stageRoot = workshop::DefaultWorkshopStateRoot();
        if (stageRoot.empty()) {
            lastError_ = "Windows local app-data folder is unavailable.";
            return false;
        }
        const std::filesystem::path stageDir = stageRoot / L"staged" / workshop::PathFromUtf8(mapId);

        { std::scoped_lock lock(statusMutex_); operationStatus_ = "Checking map page..."; }
        bool ok = false;
        try {
            ok = workshop::StageMapPackage(
                mapId, cookedPath, stageDir, staged, lastError_,
                [this](const std::string& status) {
                    std::scoped_lock lock(statusMutex_);
                    operationStatus_ = status;
                });
        } catch (const std::exception& ex) {
            lastError_ = std::string("Workshop download stopped safely: ") + ex.what();
        } catch (...) {
            lastError_ = "Workshop download stopped safely because the downloader failed unexpectedly.";
        }
        { std::scoped_lock lock(statusMutex_); operationStatus_.clear(); }
        return ok;
    }

    void LoadRealCatalog() {
        std::ifstream input(ExecutableFolder()/L"assets"/L"catalog"/L"workshop.tsv",std::ios::binary);
        std::vector<WorkshopMap> loaded; std::string line;
        // id, name, author, description, thumbnail[, downloads, rating, rating count,
        // size MB, updated YYYY-MM-DD] (tools/workshop-catalog/refresh_workshop_catalog.py)
        const auto toInt=[](const std::string& v){try{return v.empty()?0:std::stoi(v);}catch(...){return 0;}};
        const auto toFloat=[](const std::string& v){try{return v.empty()?0.0f:std::stof(v);}catch(...){return 0.0f;}};
        while(std::getline(input,line)){
            if(!line.empty()&&line.back()=='\r')line.pop_back();
            if(line.size()>=3&&static_cast<unsigned char>(line[0])==0xEF&&static_cast<unsigned char>(line[1])==0xBB&&static_cast<unsigned char>(line[2])==0xBF)line.erase(0,3);
            std::vector<std::string> f;size_t p=0;
            while(true){size_t t=line.find('\t',p);f.push_back(line.substr(p,t==std::string::npos?t:t-p));if(t==std::string::npos)break;p=t+1;}
            if(f.size()<4)continue;
            f.resize(std::max<size_t>(f.size(),10));
            WorkshopMap m;m.id=f[0];m.name=f[1];m.author=f[2];m.description=f[3];m.category="Community";
            m.subscribers=toInt(f[5]);m.rating=toFloat(f[6]);m.ratingCount=toInt(f[7]);m.sizeMb=toFloat(f[8]);m.updated=f[9];
            const std::string jpg="workshop-thumbnails/"+m.id+".jpg",png="workshop-thumbnails/"+m.id+".png";
            m.thumbnailPath=std::filesystem::is_regular_file(ExecutableFolder()/L"assets"/Wide(jpg))?jpg:png;
            loaded.push_back(std::move(m));
        }
        if(!loaded.empty())maps_=std::move(loaded);
    }
    std::vector<WorkshopMap> maps_;
    std::string lastError_;
    mutable std::mutex statusMutex_;
    std::string operationStatus_;
};

class TrackerService final : public ITrackerService {
public:
    TrackerService() {
        enabled_ = TrackerOptedIn(StatePath().parent_path());
        runtime_ = std::make_unique<tracker::Runtime>(enabled_);
        Refresh();
    }

    bool Enabled() const override { return enabled_; }
    void SetEnabled(bool enabled) override {
        if (enabled_ == enabled) return;
        if (enabled) {
            PersistEnabled(true);
            runtime_->SetTrackingEnabled(true);
        } else {
            runtime_->SetTrackingEnabled(false);
            PersistEnabled(false);
            live_ = {};
        }
        enabled_ = enabled;
        lastRead_ = {};
        Refresh();
    }
    const std::vector<PlaylistRank>& Playlists() const override { Refresh(); return playlists_; }
    const std::vector<MatchRecord>& RecentMatches() const override { Refresh(); return recent_; }
    const SessionSummary& Session() const override { Refresh(); return session_; }
    const LiveTrackerMatch& Live() const override { Refresh(); return live_; }
    bool IsPlaceholder() const override { return false; }

private:
    static std::filesystem::path StatePath() {
        wchar_t local[32768]{}; const DWORD n=GetEnvironmentVariableW(L"LOCALAPPDATA",local,static_cast<DWORD>(std::size(local)));
        return n>0 ? std::filesystem::path(local)/L"RocketSwapRS"/L"tracker.tsv" : std::filesystem::path();
    }
    static std::filesystem::path DisabledPath() {
        const auto state = StatePath();
        return state.empty() ? std::filesystem::path() : state.parent_path()/L"tracker-disabled.flag";
    }
    static std::filesystem::path EnabledPath() {
        const auto state = StatePath();
        return state.empty() ? std::filesystem::path() : state.parent_path()/L"tracker-enabled.flag";
    }
    static void PersistEnabled(bool enabled) {
        const auto path = DisabledPath();
        if (path.empty()) return;
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) return;
        if (enabled) {
            std::ofstream output(EnabledPath(), std::ios::binary | std::ios::trunc);
            output << "Tracker enabled by user.\n";
            output.close();
            if (output) std::filesystem::remove(path, ec);
        } else {
            std::filesystem::remove(EnabledPath(), ec);
            std::ofstream output(path, std::ios::binary | std::ios::trunc);
            output << "Tracker disabled by user.\n";
        }
    }

    void Refresh() const {
        if (!enabled_) { live_ = {}; return; }
        const auto now=std::chrono::steady_clock::now();if(lastRead_.time_since_epoch().count()!=0&&now-lastRead_<std::chrono::milliseconds(750))return;lastRead_=now;
        std::ifstream input(StatePath(),std::ios::binary);if(!input)return;
        std::vector<MatchRecord> matches;SessionSummary next{};LiveTrackerMatch live;std::string line;
        while(std::getline(input,line)){if(!line.empty()&&line.back()=='\r')line.pop_back();std::vector<std::string> f;size_t p=0;while(true){size_t t=line.find('\t',p);f.push_back(line.substr(p,t==std::string::npos?t:t-p));if(t==std::string::npos)break;p=t+1;}
            try{if(f.size()>=9&&f[0]=="S"){next.wins=std::stoi(f[1]);next.losses=std::stoi(f[2]);next.goals=std::stoi(f[3]);next.assists=std::stoi(f[4]);next.saves=std::stoi(f[5]);next.shots=std::stoi(f[6]);int seconds=std::stoi(f[7]);next.duration=std::to_string(seconds/3600)+"h "+std::to_string((seconds%3600)/60)+"m";}
                else if(f.size()>=10&&f[0]=="L"){live.active=std::stoi(f[1])!=0;live.playlist=f[2];live.blueScore=std::stoi(f[3]);live.orangeScore=std::stoi(f[4]);live.secondsRemaining=std::stoi(f[5]);live.overtime=std::stoi(f[6])!=0;live.ballSpeed=std::stof(f[7]);live.playerName=f[8];live.playerTeam=std::stoi(f[9]);}
                else if(f.size()>=11&&f[0]=="P"){LiveTrackerPlayer p;p.name=f[1];p.team=std::stoi(f[2]);p.score=std::stoi(f[3]);p.goals=std::stoi(f[4]);p.assists=std::stoi(f[5]);p.saves=std::stoi(f[6]);p.shots=std::stoi(f[7]);p.touches=std::stoi(f[8]);p.demos=std::stoi(f[9]);p.local=std::stoi(f[10])!=0;if(f.size()>=12)p.primaryId=f[11];live.players.push_back(std::move(p));}
                else if(f.size()>=9&&f[0]=="M"){MatchRecord m;m.playlist=f[1];m.result=f[2]=="win"?MatchResult::Win:f[2]=="loss"?MatchResult::Loss:MatchResult::Draw;m.score=f[3];m.goals=std::stoi(f[4]);m.assists=std::stoi(f[5]);m.saves=std::stoi(f[6]);m.shots=std::stoi(f[7]);m.when=f[8].substr(0,10);matches.push_back(std::move(m));}}
            catch(...){} }
        session_=std::move(next);recent_=std::move(matches);live_=std::move(live);
    }
    mutable std::vector<PlaylistRank> playlists_;
    mutable std::vector<MatchRecord> recent_;
    mutable SessionSummary session_;
    mutable LiveTrackerMatch live_;
    mutable std::chrono::steady_clock::time_point lastRead_{};
    // Keep match collection and all overlay windows inside RocketSwap so they
    // start and stop with the app instead of leaving a detached helper behind.
    bool enabled_ = false;
    std::unique_ptr<tracker::Runtime> runtime_;
};

class OverlayService final : public IOverlayService {
public:
    OverlayService() {
        overlays_ = {
            {OverlayKind::Mmr, "MMR Tracker", "Current playlist rank, MMR, session change, wins and losses",
             "A compact session card inspired by classic Rocket League overlays. Shows your "
             "current playlist rank PNG and MMR, session MMR change, wins, losses and streak. "
             "Totals are separate for each ranked playlist; ratings refresh after completed matches.",
             false, 0.92f, 1.0f, 0.03f, 0.12f},
            {OverlayKind::BallSpeed, "Ball Speed", "Live ball speed in km/h",
             "Displays the live ball speed in km/h, read straight from Rocket League's local match "
             "stats. Handy for tracking your hardest shots and clears.",
             false, 0.9f, 1.0f, 0.5f, 0.03f},
            {OverlayKind::MagicRank, "Magic Rank", "Ranks beside the native Tab scoreboard",
             "Shows every available player rank at Rocket League's scoreboard rows. Placement is "
             "calibrated and locked; size and opacity remain adjustable. Last-known ranks stay visible while ratings refresh or the provider is unavailable.",
             false, 0.94f, 1.0f, 0.17f, 0.30f},
            {OverlayKind::PeakMmr, "Scoreboard MMR", "Current and highest seen MMR beside player names",
             "Shows ratings beside Rocket League's scoreboard names without changing the names. Peak is the highest recorded rating for that player. LAST marks saved MMR while fresh ratings are unavailable.",
             false, 0.94f, 1.0f, 0.44f, 0.30f},
            {OverlayKind::PlayerPlatforms, "Player Platforms", "PC, PlayStation, Xbox and Nintendo Switch beside Magic Rank",
             "Shows each player's platform to the left of Magic Rank while the scoreboard is open. Uses the platform reported by Rocket League; unknown platforms and bots are hidden.",
             false, 0.94f, 1.0f, 0.13f, 0.30f},
        };
        Load();   // persisted user changes override the defaults above
        Save();   // guarantee overlays.tsv exists for the bridge to read
    }

    std::vector<OverlayConfig>& Overlays() override { Save(); return overlays_; }
    const std::vector<OverlayConfig>& Overlays() const override { return overlays_; }

private:
    // The native Overlays page owns overlays.tsv; RocketSwap.TrackerBridge reads
    // it (OverlayContext) to drive the in-game overlay windows. One row per
    // overlay: name \t enabled \t opacity \t scale \t posX(0-1) \t posY(0-1).
    static std::filesystem::path TsvPath() {
        wchar_t local[MAX_PATH]{};
        if (GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH) == 0) return {};
        return std::filesystem::path(local) / L"RocketSwapRS" / L"overlays.tsv";
    }
    std::string Serialize() const {
        std::string out;
        char line[256];
        for (const OverlayConfig& o : overlays_) {
            std::snprintf(line, sizeof(line), "%s\t%d\t%.2f\t%.2f\t%.4f\t%.4f\t%d\t%d\n", o.name.c_str(),
                          o.enabled ? 1 : 0, o.opacity, o.scale, o.posX, o.posY,
                          o.nameplateMode, o.nameplatePeakScope);
            out += line;
        }
        return out;
    }
    // Dirty-checked: the Overlays() accessor (and the Dashboard's overlay count)
    // call this every frame, so only write when the content actually changed.
    void Save() {
        const std::string data = Serialize();
        if (data == lastWritten_) return;
        const std::filesystem::path path = TsvPath();
        if (path.empty()) return;
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out) return;
        out << data;
        lastWritten_ = data;
    }
    void Load() {
        const std::filesystem::path path = TsvPath();
        if (path.empty()) return;
        std::ifstream in(path, std::ios::binary);
        if (!in) return;   // no file yet -> keep defaults; Save() will create it
        std::string disk;
        std::string line;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            disk += line;
            disk += '\n';
            std::vector<std::string> f;
            std::string cell;
            std::istringstream ss(line);
            while (std::getline(ss, cell, '\t')) f.push_back(cell);
            if (f.size() < 6) continue;
            for (OverlayConfig& o : overlays_) {
                const bool legacyPeakMmr = o.kind == OverlayKind::PeakMmr && f[0] == "Peak MMR";
                if (o.name != f[0] && !legacyPeakMmr) continue;
                o.enabled = f[1] == "1";
                o.opacity = std::clamp(ParseF(f[2], o.opacity), 0.2f, 1.0f);
                o.scale = std::clamp(ParseF(f[3], o.scale), 0.6f, 1.8f);
                o.posX = std::clamp(ParseF(f[4], o.posX), 0.0f, 1.0f);
                o.posY = std::clamp(ParseF(f[5], o.posY), 0.0f, 1.0f);
                if (f.size() >= 7) o.nameplateMode = std::clamp(ParseI(f[6], 2), 0, 2);
                if (f.size() >= 8) o.nameplatePeakScope = std::clamp(ParseI(f[7], 0), 0, 1);
                break;
            }
        }
        // Mirror what's actually on disk (not Serialize()): if the current overlay
        // set differs â€” e.g. rows were added/removed/renamed since this file was
        // written â€” Save() must rewrite it rather than assume it's already in sync.
        lastWritten_ = disk;
    }
    static float ParseF(const std::string& s, float def) {
        try { return std::stof(s); } catch (...) { return def; }
    }
    static int ParseI(const std::string& s, int def) {
        try { return std::stoi(s); } catch (...) { return def; }
    }
    std::vector<OverlayConfig> overlays_;
    std::string lastWritten_;
};

std::string Narrow(const std::wstring& value) {
    if (value.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, value.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.c_str(), -1, result.data(), size, nullptr, nullptr);
    result.pop_back();
    return result;
}

std::wstring ReadRegistryString(HKEY root, const wchar_t* key, const wchar_t* name) {
    wchar_t value[2048]{};
    DWORD bytes = sizeof(value);
    if (RegGetValueW(root, key, name, RRF_RT_REG_SZ, nullptr, value, &bytes) == ERROR_SUCCESS) {
        return value;
    }
    return {};
}

std::wstring SteamInstallPath();

std::wstring Wide(const std::string& value) {
    if (value.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, value.c_str(), -1, nullptr, 0);
    std::wstring result(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, value.c_str(), -1, result.data(), size);
    result.pop_back();
    return result;
}

std::wstring FileVersion(const std::filesystem::path& file) {
    DWORD ignored = 0;
    const DWORD bytes = GetFileVersionInfoSizeW(file.c_str(), &ignored);
    if (bytes == 0) return {};
    std::vector<unsigned char> data(bytes);
    if (!GetFileVersionInfoW(file.c_str(), 0, bytes, data.data())) return {};
    VS_FIXEDFILEINFO* info = nullptr;
    UINT length = 0;
    if (!VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info), &length) ||
        info == nullptr) return {};
    wchar_t version[64]{};
    swprintf_s(version, L"%u.%u.%u.%u", HIWORD(info->dwFileVersionMS),
               LOWORD(info->dwFileVersionMS), HIWORD(info->dwFileVersionLS),
               LOWORD(info->dwFileVersionLS));
    return version;
}

std::filesystem::path RocketLeagueExecutable(const std::filesystem::path& root) {
    const auto game = NormalizeGameInstallRoot(root);
    return game.empty() ? std::filesystem::path{} : game / L"Binaries/Win64/RocketLeague.exe";
}

std::filesystem::path EpicRocketLeagueRoot() {
    wchar_t programData[32768]{};
    const DWORD length = GetEnvironmentVariableW(L"PROGRAMDATA", programData, 32768);
    return length && length < 32768 ? FindEpicRocketLeagueRoot(programData) : std::filesystem::path{};
}

std::filesystem::path SteamRocketLeagueRoot() {
    const std::filesystem::path steam(SteamInstallPath());
    if (steam.empty()) return {};
    std::vector<std::filesystem::path> libraries{steam};
    const std::filesystem::path libraryFile = steam / L"steamapps" / L"libraryfolders.vdf";
    const HANDLE file = CreateFileW(libraryFile.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        const DWORD size = GetFileSize(file, nullptr);
        std::string text(size, '\0'); DWORD read = 0;
        ReadFile(file, text.data(), size, &read, nullptr); CloseHandle(file);
        size_t pos = 0;
        while ((pos = text.find("\"path\"", pos)) != std::string::npos) {
            pos = text.find('"', pos + 6); if (pos == std::string::npos) break;
            const size_t end = text.find('"', ++pos); if (end == std::string::npos) break;
            std::string path = text.substr(pos, end - pos);
            for (size_t slash = 0; (slash = path.find("\\\\", slash)) != std::string::npos;)
                path.replace(slash, 2, "\\");
            libraries.emplace_back(Wide(path)); pos = end + 1;
        }
    }
    for (const auto& library : libraries) {
        const auto root = NormalizeGameInstallRoot(library / L"steamapps" / L"common" / L"rocketleague");
        if (!root.empty()) return root;
    }
    return {};
}

std::atomic<LaunchPlatform> selectedGamePlatform{LaunchPlatform::Epic};
std::filesystem::path ManualRocketLeagueRoot() {
    wchar_t local[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) return {};
    std::ifstream input(std::filesystem::path(local) / L"RocketSwapRS/game-path.txt", std::ios::binary);
    std::string selected; std::getline(input, selected);
    return selected.empty() ? std::filesystem::path{} : NormalizeGameInstallRoot(std::filesystem::u8path(selected));
}
std::filesystem::path RocketLeagueRootForPlatform(LaunchPlatform platform) {
    return SelectGameInstallRoot(platform, ManualRocketLeagueRoot(), EpicRocketLeagueRoot(), SteamRocketLeagueRoot());
}

bool ProcessRunning(const wchar_t* executable) {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W process{sizeof(process)};
    bool found = false;
    if (Process32FirstW(snapshot, &process)) {
        do {
            if (_wcsicmp(process.szExeFile, executable) == 0) { found = true; break; }
        } while (Process32NextW(snapshot, &process));
    }
    CloseHandle(snapshot);
    return found;
}

std::string Sha256File(const std::filesystem::path& path) {
    BCRYPT_ALG_HANDLE algorithm{};
    BCRYPT_HASH_HANDLE hash{};
    DWORD objectSize = 0, hashSize = 0, bytes = 0;
    std::vector<unsigned char> object;
    std::vector<unsigned char> digest;
    std::ifstream input(path, std::ios::binary);
    if (!input || BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return {};
    const auto close = [&] {
        if (hash) BCryptDestroyHash(hash);
        if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    };
    if (BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH,
                          reinterpret_cast<PUCHAR>(&objectSize), sizeof(objectSize), &bytes, 0) < 0 ||
        BCryptGetProperty(algorithm, BCRYPT_HASH_LENGTH,
                          reinterpret_cast<PUCHAR>(&hashSize), sizeof(hashSize), &bytes, 0) < 0) {
        close(); return {};
    }
    object.resize(objectSize); digest.resize(hashSize);
    if (BCryptCreateHash(algorithm, &hash, object.data(), objectSize, nullptr, 0, 0) < 0) {
        close(); return {};
    }
    // Launch runs on a worker with the standard 1 MiB Windows stack. Keep the
    // hashing buffer on the heap so checking a package cannot exhaust it.
    std::vector<char> buffer(64 * 1024);
    while (input) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const auto count = input.gcount();
        if (count > 0 && BCryptHashData(hash, reinterpret_cast<PUCHAR>(buffer.data()),
                                        static_cast<ULONG>(count), 0) < 0) {
            close(); return {};
        }
    }
    if (BCryptFinishHash(hash, digest.data(), hashSize, 0) < 0) { close(); return {}; }
    close();
    static constexpr char hex[] = "0123456789abcdef";
    std::string result(hashSize * 2, '0');
    for (size_t i = 0; i < digest.size(); ++i) {
        result[i * 2] = hex[digest[i] >> 4];
        result[i * 2 + 1] = hex[digest[i] & 0x0f];
    }
    return result;
}

void LogMenuTicker(const std::string& message, MenuTickerFailure failure = MenuTickerFailure::Unknown) {
    if(failure != MenuTickerFailure::Unknown || message.find("Skipped")!=std::string::npos || message.find("failed")!=std::string::npos)
        rs::ui::LogWarningDetailed("Menu appearance",
            MenuTickerFailureMessage(failure), message);
}

bool RestoreMenuAdvertisementFile(const std::filesystem::path& gameRoot, std::string& error) {
    if (gameRoot.empty()) return true;
    const auto cooked = gameRoot / L"TAGame" / L"CookedPCConsole";
    if (!std::filesystem::is_regular_file(cooked / L"GFxShell_SF.upk")) return true;
    const auto liveHash = Sha256File(cooked / L"GFxShell_SF.upk");
    const auto revision = FindMenuTickerRevision(liveHash);
    if (!revision || liveHash == revision->original) return true;
    const auto helper = ExecutableFolder() / L"assets" / L"tools" / L"title-proxy" / L"RocketSwap.TitleProxyHost.exe";
    const auto output = RunCapturedTool(helper, L"restore-menu " + QuoteArgument(cooked.wstring()), 15000, error);
    if (!error.empty()) return false;
    try {
        const auto result = nlohmann::json::parse(output);
        if (result.value("success", false)) return true;
        error = result.value("error", "The original menu could not be restored.");
    } catch (...) { error = "The menu restoration result could not be read."; }
    return false;
}

bool StartMenuTickerWatchdog(const std::filesystem::path& cooked) {
    const auto helper = ExecutableFolder() / L"assets" / L"tools" / L"title-proxy" / L"RocketSwap.TitleProxyHost.exe";
    const auto eventName = L"Local\\RocketSwapRS.MenuTickerReady." + std::to_wstring(GetCurrentProcessId()) +
                           L"." + std::to_wstring(GetTickCount64());
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, eventName.c_str());
    if (!ready) return false;
    std::wstring command = QuoteArgument(helper.wstring()) + L" watch-menu " + std::to_wstring(GetCurrentProcessId()) +
                           L" " + QuoteArgument(cooked.wstring()) + L" " + QuoteArgument(eventName);
    STARTUPINFOW startup{sizeof(startup)}; startup.dwFlags = STARTF_USESHOWWINDOW; startup.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(helper.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, helper.parent_path().c_str(), &startup, &process)) { CloseHandle(ready); return false; }
    HANDLE handles[] = {ready, process.hProcess};
    const bool armed = WaitForMultipleObjects(2, handles, FALSE, 5000) == WAIT_OBJECT_0;
    if (!armed && WaitForSingleObject(process.hProcess, 0) != WAIT_OBJECT_0) {
        TerminateProcess(process.hProcess, ERROR_TIMEOUT); WaitForSingleObject(process.hProcess, 1000);
    }
    CloseHandle(process.hThread); CloseHandle(process.hProcess); CloseHandle(ready);
    return armed;
}

void InstallMenuTicker(LaunchPlatform platform) {
    static constexpr char legacyOriginalShellHash[] =
        "7586ff859040eb3e9008351a825bc72381fd07f8a79cc68370c59b68c7684118";
    static constexpr char legacySafeShellHash[] =
        "298886c1ad79cfcf3d8abf4c78a80dae419dffd15c1aa76c7a0b82f7b8990bb9";
    static constexpr char currentOriginalShellHash[] =
        "10f4abf4fdecddbee84a8076727932bbcf0b9b626baba04947c62fa67c14c95c";
    static constexpr char currentSafeShellHash[] =
        "9cdb6ae3e740e0a7e7b9073c9deb7b029cb19e4c0b7f8b8c7d8e9feb50b0cfb5";
    static constexpr char previousCurrentSafeShellHash[] =
        "7de7c515033d57f65cfe2775d69080079c8e281dbce412957e97c6472c59f4e4";
    static constexpr char priorAdvertisementShellHash[] =
        "f95dc21f33387e1c1b611243494958c289f85b962f562e2121ff216dfb996141";
    static constexpr char relativeFileNameplateShellHash[] =
        "76047060464da7170c194aeea239c5999b9c70fcc9d80a032d4115ce935307a7";
    static constexpr char developmentNameplateShellHash[] =
        "1c620b3bf131031f3b87041dc21f7ee9b643f05f2b545395192df76e8581fb30";
    static constexpr char earlierNameplateShellHash[] =
        "c6a4770edd2b09db360d480c3e47606587d0444546a166edd106e419ec647b8f";
    static constexpr char unsafeRepackedNameplateShellHash[] =
        "811e56c74f0446f6dbdb5b8ae7171944afcd8de1574b93f620af1166ab5ece1c";
    static constexpr char preNameplateSafeShellHash[] =
        "2016674d939d77386415b340d468a52c3109735583cc076960c6917884f0a28d";
    static constexpr char previousSafeShellHash[] =
        "6c83280a90027dc581bc765830012df98f7fe85b75055d12640f64d899b392c2";
    static constexpr char earlierSafeShellHash[] =
        "115df67c3ac894223076294c9fe5e31a77c3e64a8e3bc4a60d8d267381eb4a3e";
    static constexpr char olderSafeShellHash[] =
        "76e3403b67a2d8a6bccb18ea5569ede7793c2c6415a80cb5b7466cd2c6a4d331";
    static constexpr char legacyCompactShellHash[] =
        "2d0cf3dd986a348f504f9a50200bafaa3b289fbd769075a41b0e9911ebb23a38";
    static constexpr char legacyBlueSmallShellHash[] =
        "5d17a841d4030b282d80b16118cf88662dbd5816b09dbb2e3e8cfe2eb647edc8";
    static constexpr char legacyShellHash[] =
        "91543e7ee819f76ba7b649a984fbf84128365fe3499d2ac806dcf40b2f91e319";
    static constexpr char legacyNativeColorShellHash[] =
        "3285211b59d322ce71f02e6d14aab26314b47e5142955f717fd1d05de9928998";
    static constexpr char legacyStyledShellHash[] =
        "cf9611ef3c60b4664c69cc77b456867352526e5aaf0a2a1c0670c2dbb5c61964";
    static constexpr char originalMainMenuHash[] =
        "a979898852489205704c230c2a1526411c1333561afdf8e018b5a7b8271c1128";
    static constexpr char legacyMainMenuHashV1[] =
        "9b5f0bacff35c2fe193aa1ad3b2d266ad0375fec3c0bb59b28121f9441e66665";
    static constexpr char legacyMainMenuHashV2[] =
        "cf40e01240b4277e14fb1e05483a64f9a1fcc53b7a7e5e7b5670af786de008ae";
    const auto root = RocketLeagueRootForPlatform(platform);
    const auto packageFolder = root / L"TAGame" / L"CookedPCConsole";
    const auto live = packageFolder / L"GFxShell_SF.upk";
    const auto detectedShellHash = Sha256File(live);
    if (!std::filesystem::is_regular_file(live)) {
        LogMenuTicker("Skipped: the game menu package is missing.", MenuTickerFailure::MissingGame);
        return;
    }
    const auto revision = FindMenuTickerRevision(detectedShellHash);
    if (!revision) {
        LogMenuTicker("Skipped: Rocket League updated the shell package; a new compatible patch is required. Detected=" + detectedShellHash,
                      MenuTickerFailure::Unsupported);
        return;
    }
    const char* originalShellHash = revision->original.data();
    const char* safeShellHash = revision->patched.data();
    const auto replacement = ExecutableFolder() / L"assets" / L"tools" / L"menu-ticker" /
                             revision->asset;
    if (!std::filesystem::is_regular_file(replacement)) {
        LogMenuTicker("Skipped: the safe ticker package is missing.", MenuTickerFailure::MissingAsset);
        return;
    }
    if (Sha256File(replacement) != safeShellHash) {
        LogMenuTicker("Skipped: the safe ticker package failed its integrity check.", MenuTickerFailure::Integrity);
        return;
    }

    wchar_t localData[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", localData, MAX_PATH)) return;
    const auto backupFolder = std::filesystem::path(localData) / L"RocketSwapRS" /
                              L"MenuTicker" / L"Backups";
    std::error_code error;
    std::filesystem::create_directories(backupFolder, error);

    // Builds prior to the shell-package fix patched a duplicate class in the
    // main-menu movie. Restore that verified backup before installing the real
    // global taskbar patch.
    const auto oldMainMenu = packageFolder / L"GFX_MainMenu_SF.upk";
    const auto oldMainMenuBackup = backupFolder / L"GFX_MainMenu_SF.a9798988.orig.upk";
    if (std::filesystem::is_regular_file(oldMainMenu)) {
        const std::string oldHash = Sha256File(oldMainMenu);
        if (oldHash == legacyMainMenuHashV1 || oldHash == legacyMainMenuHashV2) {
            if (!std::filesystem::is_regular_file(oldMainMenuBackup) ||
                Sha256File(oldMainMenuBackup) != originalMainMenuHash) {
                LogMenuTicker("Skipped: the verified original main-menu backup is unavailable.", MenuTickerFailure::Backup);
                return;
            }
            const auto oldTemporary = packageFolder / L"GFX_MainMenu_SF.rocketswap-restore.tmp";
            error.clear();
            std::filesystem::copy_file(oldMainMenuBackup, oldTemporary,
                                       std::filesystem::copy_options::overwrite_existing, error);
            if (error || !MoveFileExW(oldTemporary.c_str(), oldMainMenu.c_str(),
                                      MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) ||
                Sha256File(oldMainMenu) != originalMainMenuHash) {
                std::filesystem::remove(oldTemporary, error);
                LogMenuTicker("Skipped: Windows could not restore the original main-menu package.", MenuTickerFailure::Write);
                return;
            }
        }
    }

    const std::string liveHash = Sha256File(live);
    if (liveHash == safeShellHash) {
        if (!StartMenuTickerWatchdog(packageFolder)) {
            std::string ignored; RestoreMenuAdvertisementFile(root, ignored);
            LogMenuTicker("Skipped: the menu cleanup watcher could not start.", MenuTickerFailure::Watcher);
        }
        return;
    }
    // Never put this revision's shell over an older/newer game package.
    if (liveHash != originalShellHash) {
        LogMenuTicker("Skipped: an earlier owned menu patch must be restored before installing this revision.", MenuTickerFailure::Backup);
        return;
    }

    const auto backup = backupFolder / (L"GFxShell_SF." + Wide(std::string(originalShellHash).substr(0, 8)) + L".orig.upk");
    if (!std::filesystem::is_regular_file(backup)) {
        std::filesystem::copy_file(live, backup, std::filesystem::copy_options::none, error);
    }
    if (error || !std::filesystem::is_regular_file(backup) ||
        Sha256File(backup) != originalShellHash) {
        LogMenuTicker("Skipped: the verified original shell backup is unavailable.", MenuTickerFailure::Backup);
        return;
    }

    // Installing an advertisement requires independently verified cleanup,
    // including when this app crashes or closes before Rocket League does.
    if (!StartMenuTickerWatchdog(packageFolder)) {
        LogMenuTicker("Skipped: the menu cleanup watcher could not start.", MenuTickerFailure::Watcher);
        return;
    }

    const auto temporary = live.parent_path() / L"GFxShell_SF.rocketswap.tmp";
    error.clear();
    std::filesystem::copy_file(replacement, temporary,
                               std::filesystem::copy_options::overwrite_existing, error);
    if (error || Sha256File(temporary) != safeShellHash) {
        std::filesystem::remove(temporary, error);
        LogMenuTicker("Skipped: staging the safe ticker package failed.", MenuTickerFailure::Write);
        return;
    }
    if (!MoveFileExW(temporary.c_str(), live.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::filesystem::remove(temporary, error);
        LogMenuTicker("Skipped: Windows could not install the safe ticker package.", MenuTickerFailure::Write);
        return;
    }
    if (Sha256File(live) != safeShellHash) {
        std::filesystem::copy_file(backup, live,
                                   std::filesystem::copy_options::overwrite_existing, error);
        LogMenuTicker("Ticker verification failed; original-shell restoration was attempted.", MenuTickerFailure::Verify);
        return;
    }
    LogMenuTicker("Installed the verified RocketSwap native UI package.");
}

void RestoreUnsafeMenuTicker(LaunchPlatform platform) {
    static constexpr char originalHash[] =
        "7b3dc30e361d459d018ae51657e8add59afc5720ba0ed8ccc89b10d41bf430a8";
    static constexpr char patchedHash[] =
        "cf9611ef3c60b4664c69cc77b456867352526e5aaf0a2a1c0670c2dbb5c61964";
    const auto root = RocketLeagueRootForPlatform(platform);
    const auto live = root / L"TAGame" / L"CookedPCConsole" / L"GFxShell_SF.upk";
    if (!std::filesystem::is_regular_file(live) || Sha256File(live) != patchedHash) return;
    wchar_t local[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) return;
    const auto backup = std::filesystem::path(local) / L"RocketSwapRS" / L"MenuTicker" /
                        L"Backups" / L"GFxShell_SF.7b3dc30e.orig.upk";
    if (!std::filesystem::is_regular_file(backup) || Sha256File(backup) != originalHash) return;
    std::error_code error;
    std::filesystem::copy_file(backup, live, std::filesystem::copy_options::overwrite_existing, error);
    LogMenuTicker(!error && Sha256File(live) == originalHash
        ? "Restored the original shell package; the blue ticker now uses the safe window overlay."
        : "Could not restore the original shell package before launch.");
}

void StopProcesses(const wchar_t* executable) {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W entry{sizeof(entry)};
    if (Process32FirstW(snapshot, &entry)) do {
        if (_wcsicmp(entry.szExeFile, executable) != 0) continue;
        const HANDLE process = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE,
                                           entry.th32ProcessID);
        if (process) { TerminateProcess(process, 0); WaitForSingleObject(process, 3000); CloseHandle(process); }
    } while (Process32NextW(snapshot, &entry));
    CloseHandle(snapshot);
}

std::vector<DWORD> ProcessIds(const wchar_t* executable) {
    std::vector<DWORD> ids;
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return ids;
    PROCESSENTRY32W entry{sizeof(entry)};
    if (Process32FirstW(snapshot, &entry)) do {
        if (_wcsicmp(entry.szExeFile, executable) == 0) ids.push_back(entry.th32ProcessID);
    } while (Process32NextW(snapshot, &entry));
    CloseHandle(snapshot);
    return ids;
}

std::filesystem::path RunningProcessExecutable(const wchar_t* executable) {
    for (const DWORD id : ProcessIds(executable)) {
        const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id);
        if (!process) continue;
        std::wstring path(32768, L'\0');
        DWORD length = static_cast<DWORD>(path.size());
        const bool read = QueryFullProcessImageNameW(process, 0, path.data(), &length) != FALSE;
        CloseHandle(process);
        if (!read) continue;
        path.resize(length);
        std::error_code error;
        if (std::filesystem::is_regular_file(path, error)) return path;
    }
    return {};
}

std::filesystem::path ExistingJoyToKeyExecutable(const std::filesystem::path& candidate) {
    if (candidate.empty()) return {};
    std::error_code error;
    std::filesystem::path executable = candidate;
    if (std::filesystem::is_directory(executable, error)) executable /= L"JoyToKey.exe";
    error.clear();
    if (!std::filesystem::is_regular_file(executable, error) ||
        _wcsicmp(executable.filename().c_str(), L"JoyToKey.exe") != 0) return {};
    return executable;
}

std::filesystem::path RegistryJoyToKeyExecutable(HKEY root, const wchar_t* key) {
    for (const wchar_t* valueName : {static_cast<const wchar_t*>(nullptr),
                                     L"InstallLocation", L"DisplayIcon"}) {
        std::wstring value = ReadRegistryString(root, key, valueName);
        if (value.empty()) continue;

        wchar_t expanded[32768]{};
        const DWORD expandedLength = ExpandEnvironmentStringsW(
            value.c_str(), expanded, static_cast<DWORD>(std::size(expanded)));
        if (expandedLength > 0 && expandedLength < std::size(expanded)) value = expanded;
        if (value.size() >= 2 && value.front() == L'"') {
            const size_t closingQuote = value.find(L'"', 1);
            if (closingQuote != std::wstring::npos) value = value.substr(1, closingQuote - 1);
        } else {
            const size_t iconIndex = value.rfind(L',');
            if (iconIndex != std::wstring::npos) value.resize(iconIndex);
        }
        if (auto executable = ExistingJoyToKeyExecutable(value); !executable.empty())
            return executable;
    }
    return {};
}

std::filesystem::path JoyToKeyFromUninstallRegistry(HKEY root, const wchar_t* parent) {
    HKEY key{};
    if (RegOpenKeyExW(root, parent, 0, KEY_READ, &key) != ERROR_SUCCESS) return {};
    for (DWORD index = 0;; ++index) {
        wchar_t child[512]{};
        DWORD childLength = static_cast<DWORD>(std::size(child));
        const LONG result = RegEnumKeyExW(key, index, child, &childLength, nullptr, nullptr, nullptr, nullptr);
        if (result == ERROR_NO_MORE_ITEMS) break;
        if (result != ERROR_SUCCESS) continue;
        const std::wstring path = std::wstring(parent) + L"\\" + child;
        std::wstring displayName = ReadRegistryString(root, path.c_str(), L"DisplayName");
        std::transform(displayName.begin(), displayName.end(), displayName.begin(),
                       [](wchar_t ch) { return static_cast<wchar_t>(towlower(ch)); });
        if (displayName.find(L"joytokey") == std::wstring::npos) continue;
        if (auto executable = RegistryJoyToKeyExecutable(root, path.c_str()); !executable.empty()) {
            RegCloseKey(key);
            return executable;
        }
    }
    RegCloseKey(key);
    return {};
}

std::filesystem::path FindJoyToKeyExecutable() {
    if (auto running = RunningProcessExecutable(L"JoyToKey.exe"); !running.empty()) return running;

    const wchar_t* appPathKeys[] = {
        L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\JoyToKey.exe",
        L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\App Paths\\JoyToKey.exe",
    };
    for (const HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
        for (const wchar_t* key : appPathKeys) {
            if (auto executable = RegistryJoyToKeyExecutable(root, key); !executable.empty())
                return executable;
        }
    }

    const wchar_t* uninstallKeys[] = {
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
        L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
    };
    for (const HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
        for (const wchar_t* key : uninstallKeys) {
            if (auto executable = JoyToKeyFromUninstallRegistry(root, key); !executable.empty())
                return executable;
        }
    }

    struct EnvironmentCandidate { const wchar_t* variable; const wchar_t* relative; };
    const EnvironmentCandidate locations[] = {
        {L"ProgramFiles", L"JoyToKey\\JoyToKey.exe"},
        {L"ProgramFiles(x86)", L"JoyToKey\\JoyToKey.exe"},
        {L"LOCALAPPDATA", L"Programs\\JoyToKey\\JoyToKey.exe"},
        {L"LOCALAPPDATA", L"JoyToKey\\JoyToKey.exe"},
        {L"APPDATA", L"JoyToKey\\JoyToKey.exe"},
    };
    for (const auto& location : locations) {
        wchar_t root[32768]{};
        const DWORD length = GetEnvironmentVariableW(
            location.variable, root, static_cast<DWORD>(std::size(root)));
        if (length == 0 || length >= std::size(root)) continue;
        if (auto executable = ExistingJoyToKeyExecutable(
                std::filesystem::path(root) / location.relative); !executable.empty()) return executable;
    }

    wchar_t searched[32768]{};
    const DWORD length = SearchPathW(nullptr, L"JoyToKey.exe", nullptr,
                                     static_cast<DWORD>(std::size(searched)), searched, nullptr);
    return length > 0 && length < std::size(searched)
        ? ExistingJoyToKeyExecutable(searched) : std::filesystem::path{};
}

std::filesystem::path JoyToKeyPreferencePath() {
    wchar_t local[32768]{};
    const DWORD length = GetEnvironmentVariableW(
        L"LOCALAPPDATA", local, static_cast<DWORD>(std::size(local)));
    return length > 0 && length < std::size(local)
        ? std::filesystem::path(local) / L"RocketSwapRS" / L"launch-with-joytokey.flag"
        : std::filesystem::path{};
}

struct CloseJoyToKeyWindowsContext {
    const std::vector<DWORD>* ids{};
};

BOOL CALLBACK CloseJoyToKeyWindow(HWND window, LPARAM parameter) {
    DWORD processId = 0;
    GetWindowThreadProcessId(window, &processId);
    const auto* context = reinterpret_cast<const CloseJoyToKeyWindowsContext*>(parameter);
    if (context && context->ids &&
        std::find(context->ids->begin(), context->ids->end(), processId) != context->ids->end()) {
        PostMessageW(window, WM_CLOSE, 0, 0);
    }
    return TRUE;
}

bool CloseJoyToKeyProcesses(std::string& error) {
    const std::vector<DWORD> ids = ProcessIds(L"JoyToKey.exe");
    if (ids.empty()) return true;

    const CloseJoyToKeyWindowsContext context{&ids};
    EnumWindows(CloseJoyToKeyWindow, reinterpret_cast<LPARAM>(&context));
    const ULONGLONG deadline = GetTickCount64() + 2500;
    while (ProcessRunning(L"JoyToKey.exe") && GetTickCount64() < deadline) Sleep(50);

    for (const DWORD id : ids) {
        const HANDLE process = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, id);
        if (!process) continue;
        if (WaitForSingleObject(process, 0) == WAIT_TIMEOUT) {
            TerminateProcess(process, 0);
            WaitForSingleObject(process, 3000);
        }
        CloseHandle(process);
    }
    if (ProcessRunning(L"JoyToKey.exe")) {
        error = "JoyToKey is already running and could not be restarted. Close it manually, then try again.";
        return false;
    }
    return true;
}

// The error type and code the name helper left when it stopped, for reports.
std::string NameHelperRecordedFailure(const std::filesystem::path& statusFile) {
    std::ifstream input(statusFile, std::ios::binary);
    const auto status = nlohmann::json::parse(input, nullptr, false);
    if (!status.is_object()) return {};
    std::string evidence;
    for (const auto& [field, key] : {std::pair{"failure", "failure="}, std::pair{"failureCode", " hresult="}})
        if (const auto value = status.find(field); value != status.end() && value->is_string())
            evidence += key + value->get<std::string>();
    return evidence;
}

void RunHelperCleanup(const std::filesystem::path& helper) {
    std::wstring command = QuoteArgument(helper.wstring()) + L" cleanup";
    STARTUPINFOW startup{sizeof(startup)}; startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE; PROCESS_INFORMATION process{};
    if (CreateProcessW(helper.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                       nullptr, helper.parent_path().c_str(), &startup, &process)) {
        WaitForSingleObject(process.hProcess, 15000);
        CloseHandle(process.hThread); CloseHandle(process.hProcess);
    }
}

bool EpicLauncherRegistered() {
    const auto command = ReadRegistryString(HKEY_CLASSES_ROOT,
        L"com.epicgames.launcher\\shell\\open\\command", nullptr);
    if (command.empty()) return false;
    int count = 0;
    wchar_t** arguments = CommandLineToArgvW(command.c_str(), &count);
    if (!arguments) return false;
    std::error_code error;
    const bool installed = count > 0 && std::filesystem::is_regular_file(arguments[0], error);
    LocalFree(arguments);
    return installed;
}

std::wstring SteamInstallPath() {
    std::wstring path = ReadRegistryString(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath");
    if (path.empty()) path = ReadRegistryString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath");
    return path;
}

std::wstring ExtractExeFromCommand(const std::wstring& command) {
    size_t i = 0;
    while (i < command.size() && (command[i] == L' ' || command[i] == L'\t')) ++i;
    if (i >= command.size()) return {};
    if (command[i] == L'"') {
        const size_t end = command.find(L'"', i + 1);
        return end == std::wstring::npos ? std::wstring{} : command.substr(i + 1, end - i - 1);
    }
    const size_t end = command.find_first_of(L" \t", i);
    return end == std::wstring::npos ? command.substr(i) : command.substr(i, end - i);
}

std::wstring HeroicInstallPath() {
    auto existsFile = [](const std::filesystem::path& p) -> bool {
        std::error_code ec;
        return !p.empty() && std::filesystem::is_regular_file(p, ec);
    };
    wchar_t buf[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH) > 0) {
        const std::filesystem::path p = std::filesystem::path(buf) / L"Programs" / L"heroic" / L"Heroic.exe";
        if (existsFile(p)) return p.wstring();
    }
    for (const wchar_t* envVar : {L"ProgramFiles", L"ProgramFiles(x86)"}) {
        if (GetEnvironmentVariableW(envVar, buf, MAX_PATH) > 0) {
            const std::filesystem::path p = std::filesystem::path(buf) / L"Heroic" / L"Heroic.exe";
            if (existsFile(p)) return p.wstring();
        }
    }
    // Fall back to the registered heroic:// URL protocol handler (covers custom install folders).
    const std::pair<HKEY, const wchar_t*> protocolKeys[] = {
        {HKEY_CURRENT_USER, L"Software\\Classes\\heroic\\shell\\open\\command"},
        {HKEY_LOCAL_MACHINE, L"Software\\Classes\\heroic\\shell\\open\\command"},
        {HKEY_CLASSES_ROOT, L"heroic\\shell\\open\\command"},
    };
    for (const auto& [rootKey, subKey] : protocolKeys) {
        const std::wstring cmd = ReadRegistryString(rootKey, subKey, L"");
        if (cmd.empty()) continue;
        const std::wstring exe = ExtractExeFromCommand(cmd);
        if (existsFile(exe)) return exe;
    }
    return {};
}

std::filesystem::path IntroLogoRoot() {
    wchar_t local[MAX_PATH]{};
    return GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)
        ? std::filesystem::path(local) / L"RocketSwapRS" / L"IntroLogo"
        : std::filesystem::path();
}

void LogIntroLogo(const std::string&) {
    rs::ui::LogWarning("Launch", "The custom start screen was skipped. The game can still launch. [RS-L02]");
}

std::filesystem::path RocketLeagueWebCache() {
    std::vector<std::filesystem::path> documents;
    wchar_t profile[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH))
        documents.emplace_back(std::filesystem::path(profile) / L"Documents");
    for (const wchar_t* variable : {L"OneDrive", L"OneDriveConsumer", L"OneDriveCommercial"}) {
        wchar_t root[MAX_PATH]{};
        if (GetEnvironmentVariableW(variable, root, MAX_PATH))
            documents.emplace_back(std::filesystem::path(root) / L"Documents");
    }
    std::filesystem::path best;
    std::filesystem::file_time_type newest{};
    for (const auto& document : documents) {
        const auto candidate = document / L"My Games" / L"Rocket League" / L"TAGame" /
                               L"Cache" / L"WebCache";
        std::error_code ec;
        if (!std::filesystem::is_directory(candidate, ec)) continue;
        const auto changed = std::filesystem::last_write_time(candidate, ec);
        if (best.empty() || (!ec && changed > newest)) { best = candidate; newest = changed; }
    }
    return best;
}

bool RunIntroLogoPatcher(const std::vector<std::wstring>& args, std::string& error) {
    const auto executable = ExecutableFolder() / L"assets" / L"tools" / L"intro-logo" /
                            L"intro_logo_patcher.exe";
    if (!std::filesystem::is_regular_file(executable)) {
        error = "The bundled intro-branding engine is missing.";
        return false;
    }
    std::wstring command = QuoteArgument(executable.wstring());
    for (const auto& arg : args) command += L" " + QuoteArgument(arg);
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    HANDLE readPipe{}, writePipe{};
    if (!CreatePipe(&readPipe, &writePipe, &security, 0)) {
        error = "Windows could not create the intro-branding output channel."; return false;
    }
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW startup{sizeof(startup)};
    startup.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
    startup.wShowWindow = SW_HIDE; startup.hStdOutput = writePipe; startup.hStdError = writePipe;
    PROCESS_INFORMATION process{};
    const BOOL started = CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW, nullptr, executable.parent_path().c_str(), &startup, &process);
    CloseHandle(writePipe);
    if (!started) { CloseHandle(readPipe); error = "The intro-branding engine could not start."; return false; }
    std::string output; char buffer[4096]; DWORD read{}; bool timedOut = false;
    const ULONGLONG deadline = GetTickCount64() + 30000;
    for (;;) {
        DWORD available{};
        while (PeekNamedPipe(readPipe, nullptr, 0, nullptr, &available, nullptr) && available) {
            if (!ReadFile(readPipe, buffer, std::min<DWORD>(available, sizeof(buffer)), &read, nullptr) || !read) break;
            output.append(buffer, read);
        }
        if (WaitForSingleObject(process.hProcess, 25) == WAIT_OBJECT_0) break;
        if (GetTickCount64() >= deadline) { timedOut = true; TerminateProcess(process.hProcess, 1); break; }
    }
    WaitForSingleObject(process.hProcess, 2000);
    DWORD exitCode = 1; GetExitCodeProcess(process.hProcess, &exitCode);
    CloseHandle(readPipe); CloseHandle(process.hThread); CloseHandle(process.hProcess);
    while (!output.empty() && (output.back() == '\r' || output.back() == '\n')) output.pop_back();
    if (timedOut) error = "Intro branding took longer than 30 seconds and was rolled back.";
    else if (exitCode != 0) error = output.empty() ? "Intro branding could not be prepared." : output;
    return !timedOut && exitCode == 0;
}

bool RestoreIntroLogoFiles(std::string& error) {
    const auto root = IntroLogoRoot();
    const auto marker = root / L"installed.json";
    if (root.empty() || !std::filesystem::is_regular_file(marker)) return true;
    try {
        nlohmann::json journal; std::ifstream(marker, std::ios::binary) >> journal;
        const auto webCache = std::filesystem::u8path(journal.at("webCache").get<std::string>());
        for (const auto& file : journal.at("files")) {
            const std::string name = file.at("name").get<std::string>();
            if (name.empty() || name.find('/') != std::string::npos || name.find('\\') != std::string::npos)
                throw std::runtime_error("The intro-branding recovery journal contains an unsafe name.");
            const auto live = webCache / std::filesystem::u8path(name);
            const auto backup = root / L"TransactionOriginal" / std::filesystem::u8path(name);
            const std::string originalHash = file.at("originalSha256").get<std::string>();
            const std::string installedHash = file.at("installedSha256").get<std::string>();
            const auto recovery = ChooseIntroCacheRecovery(live, backup, originalHash, installedHash, Sha256File);
            if (recovery == IntroCacheRecovery::Keep) continue;
            if (recovery == IntroCacheRecovery::Blocked)
                throw std::runtime_error("A Rocket League start-screen file or its backup could not be read; recovery was preserved.");
            const auto stage = std::filesystem::path(live.wstring() + L".rocketswap-intro-restore");
            std::filesystem::copy_file(backup, stage, std::filesystem::copy_options::overwrite_existing);
            if (Sha256File(stage) != originalHash || !MoveFileExW(stage.c_str(), live.c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
                throw std::runtime_error("The original Rocket League start-screen file could not be restored.");
        }
        std::error_code ec; std::filesystem::remove(marker, ec);
        std::filesystem::remove_all(root / L"TransactionOriginal", ec);
        return true;
    } catch (const std::exception& ex) { error = ex.what(); return false; }
}

bool InstallIntroLogoFiles(LaunchPlatform platform, const std::filesystem::path& gameRoot,
                           std::string& error) {
    if (ProcessRunning(L"RocketLeague.exe")) { error = "Close Rocket League before preparing intro branding."; return false; }
    if (!RestoreIntroLogoFiles(error)) return false;
    const auto root = IntroLogoRoot(), webCache = RocketLeagueWebCache();
    const auto cooked = gameRoot / L"TAGame" / L"CookedPCConsole";
    const auto imagesDir = ExecutableFolder() / L"assets" / L"images";
    const auto seasonalIntro = rs::app::HolidayEvent::AppBranding().intro;
    std::error_code imgEc;
    const auto image = seasonalIntro && std::filesystem::is_regular_file(imagesDir / seasonalIntro, imgEc)
        ? imagesDir / seasonalIntro
        : imagesDir / L"rocket-league-intro-logo.png";
    if (root.empty() || !std::filesystem::is_directory(webCache) || !std::filesystem::is_directory(cooked)) {
        error = "Rocket League's start-screen cache is not initialized. Launch the game once normally, then close it.";
        return false;
    }
    const auto original = root / L"Original", modded = root / L"Modded", work = root / L"Work";
    std::error_code ec;
    const std::wstring platformName = platform == LaunchPlatform::Steam ? L"steam" : L"epic";
    const auto patcher=ExecutableFolder()/L"assets"/L"tools"/L"intro-logo"/L"intro_logo_patcher.exe";
    const std::string cacheKey=Sha256File(image)+Sha256File(patcher)+Narrow(platformName);
    const bool reusable=PreparedIntroMatches(root,modded,webCache,cacheKey,Sha256File);
    if(!reusable) {
        std::filesystem::remove_all(original,ec); std::filesystem::remove_all(modded,ec);
        std::filesystem::create_directories(work,ec);
        if (!RunIntroLogoPatcher({L"prepare", L"--cooked", cooked.wstring(), L"--image", image.wstring(),
        L"--backup-dir", original.wstring(), L"--output-dir", modded.wstring(), L"--work-dir", work.wstring(),
        L"--web-cache", webCache.wstring(), L"--platform", platformName, L"--universal-cache"}, error)) return false;
        std::ofstream(root/L"prepared-key.txt")<<cacheKey;
    }
    try {
        nlohmann::json manifest; std::ifstream(modded / L"intro_logo_manifest.json", std::ios::binary) >> manifest;
        nlohmann::json journal{{"webCache", Narrow(webCache.wstring())}, {"files", nlohmann::json::array()}};
        const auto transaction = root / L"TransactionOriginal";
        std::filesystem::remove_all(transaction, ec); std::filesystem::create_directories(transaction);
        for (const auto& file : manifest.at("files")) {
            const std::string name = file.at("name").get<std::string>();
            if (name.empty() || name.find('/') != std::string::npos || name.find('\\') != std::string::npos)
                throw std::runtime_error("The prepared intro-branding manifest contains an unsafe name.");
            const auto live = webCache / std::filesystem::u8path(name);
            const auto staged = modded / std::filesystem::u8path(name);
            const std::string inputHash = file.at("inputSha256").get<std::string>();
            const std::string outputHash = file.at("outputSha256").get<std::string>();
            if (Sha256File(live) != inputHash || Sha256File(staged) != outputHash)
                throw std::runtime_error("Rocket League refreshed its start-screen cache during preparation.");
            std::filesystem::copy_file(live, transaction / std::filesystem::u8path(name),
                                       std::filesystem::copy_options::overwrite_existing);
            journal["files"].push_back({{"name", name}, {"originalSha256", inputHash},
                                         {"installedSha256", outputHash}});
        }
        const auto marker = root / L"installed.json", tempMarker = root / L"installed.json.tmp";
        { std::ofstream out(tempMarker, std::ios::binary | std::ios::trunc); out << journal.dump(2); }
        std::filesystem::rename(tempMarker, marker);
        for (const auto& file : journal["files"]) {
            const auto name = std::filesystem::u8path(file["name"].get<std::string>());
            const auto live = webCache / name, staged = modded / name;
            const auto temp = std::filesystem::path(live.wstring() + L".rocketswap-intro");
            std::filesystem::copy_file(staged, temp, std::filesystem::copy_options::overwrite_existing);
            if (!MoveFileExW(temp.c_str(), live.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
                throw std::runtime_error("Windows could not install the prepared start-screen branding.");
        }
        return true;
    } catch (const std::exception& ex) {
        error = ex.what(); std::string restoreError; RestoreIntroLogoFiles(restoreError); return false;
    }
}

class LaunchService final : public ILaunchService {
public:
    LaunchService() {
        const auto preference = JoyToKeyPreferencePath();
        joyToKeyEnabled_ = !preference.empty() && std::filesystem::is_regular_file(preference);
        Refresh();
        std::string ignored;
        if (!ProcessRunning(L"RocketLeague.exe")) {
            RestoreIntroLogoFiles(ignored);
            RestoreMenuAdvertisement();
        } else {
            for (const auto& root : {EpicRocketLeagueRoot(), SteamRocketLeagueRoot(), ManualRocketLeagueRoot()}) {
                const auto cooked = root / L"TAGame" / L"CookedPCConsole";
                const auto shellHash = Sha256File(cooked / L"GFxShell_SF.upk");
                const auto revision = FindMenuTickerRevision(shellHash);
                if (!root.empty() && revision && shellHash != revision->original) StartMenuTickerWatchdog(cooked);
            }
        }
    }

    const std::vector<PlatformStatus>& Platforms() const override { return platforms_; }
    LaunchPlatform Preferred() const override { std::scoped_lock lock(stateMutex_); return preferred_; }
    void SetPreferred(LaunchPlatform platform) override {
        std::scoped_lock lock(stateMutex_);
        // Never switch installation or save profile under a launch in progress.
        if (LaunchSelectionLocked() && platform != preferred_) return;
        preferred_ = platform; selectedGamePlatform.store(platform);SetSaveProfilePlatform(platform);
    }
    void Refresh() override {
        // Detection runs unlocked (file system work); only the results are
        // stored under the lock. platforms_ is used on the UI thread only.
        const std::filesystem::path epic = EpicLaunchGameRoot(
            EpicRocketLeagueRoot(), ManualRocketLeagueRoot(), EpicLauncherRegistered());
        const std::filesystem::path steam = SteamRocketLeagueRoot();
        const std::wstring heroic = HeroicInstallPath();
        const auto epicExe = RocketLeagueExecutable(epic);
        const auto steamExe = RocketLeagueExecutable(steam);
        auto joyToKey = FindJoyToKeyExecutable();
        std::vector<PlatformStatus> platforms;
        platforms.push_back({LaunchPlatform::Epic, !epicExe.empty(), Narrow(epic.wstring()),
                             !epicExe.empty() ? Narrow(FileVersion(epicExe)) : "Not detected"});
        platforms.push_back({LaunchPlatform::Steam, !steamExe.empty(), Narrow(steam.wstring()),
                             !steamExe.empty() ? Narrow(FileVersion(steamExe)) : "Not detected"});
        platforms.push_back({LaunchPlatform::Heroic, !heroic.empty(), Narrow(heroic), !heroic.empty() ? "Installed" : "Not detected"});
        platforms_ = std::move(platforms);
        std::scoped_lock lock(stateMutex_);
        joyToKeyPath_ = std::move(joyToKey);
        // Detection always refreshes, but the selection stays put while a launch
        // is being prepared (Settings re-scans every few seconds).
        preferred_ = ChooseLauncher(preferred_, platforms_, LaunchSelectionLocked());
        selectedGamePlatform.store(preferred_);
        SetSaveProfilePlatform(preferred_);
    }
    bool JoyToKeyInstalled() const override {
        std::filesystem::path path;
        { std::scoped_lock lock(stateMutex_); path = joyToKeyPath_; }
        std::error_code error;
        return !path.empty() && std::filesystem::is_regular_file(path, error);
    }
    bool JoyToKeyEnabled() const override { return joyToKeyEnabled_; }
    void SetJoyToKeyEnabled(bool enabled) override {
        joyToKeyEnabled_ = enabled;
        const auto path = JoyToKeyPreferencePath();
        if (path.empty()) return;
        std::error_code error;
        if (!enabled) {
            std::filesystem::remove(path, error);
            return;
        }
        std::filesystem::create_directories(path.parent_path(), error);
        if (error) return;
        std::ofstream marker(path, std::ios::binary | std::ios::trunc);
        marker << "1\n";
    }
    bool RestartJoyToKey() override {
        lastError_.clear();
        // Runs on the launch thread while Settings may re-scan: work on a local
        // copy and only publish it under the lock.
        const std::filesystem::path joyToKey = FindJoyToKeyExecutable();
        { std::scoped_lock lock(stateMutex_); joyToKeyPath_ = joyToKey; }
        if (joyToKey.empty()) {
            lastError_ = "JoyToKey is not installed. Install it or turn off Launch with JoyToKey.";
            return false;
        }
        if (!CloseJoyToKeyProcesses(lastError_)) return false;

        std::wstring command = QuoteArgument(joyToKey.wstring());
        STARTUPINFOW startup{sizeof(startup)};
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(joyToKey.c_str(), command.data(), nullptr, nullptr, FALSE, 0,
                            nullptr, joyToKey.parent_path().c_str(), &startup, &process)) {
            lastError_ = "JoyToKey could not be started. Check the installation, then try again.";
            return false;
        }
        CloseHandle(process.hThread);
        const DWORD earlyExit = WaitForSingleObject(process.hProcess, 750);
        DWORD exitCode = 0;
        if (earlyExit == WAIT_OBJECT_0) GetExitCodeProcess(process.hProcess, &exitCode);
        CloseHandle(process.hProcess);
        if (earlyExit == WAIT_OBJECT_0) {
            lastError_ = "JoyToKey closed immediately (exit code " + std::to_string(exitCode) + ").";
            return false;
        }
        return true;
    }
    bool Launch(LaunchPlatform platform, const std::string& arguments) override {
        lastError_.clear();
        if (!EnsureSessionRecovery(lastError_)) return false;
        if (ProcessRunning(L"RocketLeague.exe")) {
            lastError_ = "Rocket League is already running.";
            return false;
        }
        static std::atomic_bool launchInProgress{false};
        bool expected = false;
        if (!launchInProgress.compare_exchange_strong(expected, true)) {
            lastError_ = "A Rocket League launch is already being prepared.";
            return false;
        }
        struct LaunchGuard {
            std::atomic_bool& value;
            ~LaunchGuard() { value.store(false); }
        } launchGuard{launchInProgress};
        const auto launchRoot = RocketLeagueRootForPlatform(platform);
        if (launchRoot.empty()) {
            lastError_ = "Rocket League's game folder was not found. Select its folder in Settings before launching. [RS-F02]";
            return false;
        }
        const auto inventoryRecovery = RestoreNativeInventory(ExecutableFolder() / L"assets");
        if (!inventoryRecovery.first) { lastError_ = inventoryRecovery.second; return false; }
        const auto pingRecovery = RestoreNativePing(ExecutableFolder() / L"assets");
        if (!pingRecovery.first) { lastError_ = pingRecovery.second; return false; }
        const auto avatarRecovery = RestoreNativeAvatar(ExecutableFolder() / L"assets", launchRoot);
        if (!avatarRecovery.first) { lastError_ = avatarRecovery.second; return false; }
        const auto menuRecovery = RestoreRemovedMenuText(launchRoot, ExecutableFolder() / L"assets");
        if (!menuRecovery.first) { lastError_ = "Original menu restoration failed: " + menuRecovery.second; return false; }
        const auto lobbyRecovery = RestoreRemovedLobby(launchRoot, ExecutableFolder() / L"assets");
        if (!lobbyRecovery.first) { lastError_ = "Original lobby restoration failed: " + lobbyRecovery.second; return false; }
        RestoreUnsafeMenuTicker(platform);
        InstallMenuTicker(platform);
        bool rollbackMenuTicker = true;
        struct MenuTickerGuard {
            bool& rollback; const std::filesystem::path& root;
            ~MenuTickerGuard() { if (rollback) { std::string ignored; RestoreMenuAdvertisementFile(root, ignored); } }
        } menuTickerGuard{rollbackMenuTicker, launchRoot};
        // MMR enrichment is optional. A protected/missing stats config must
        // never prevent Rocket League itself from launching.
        if (!tracker::ConfigureStatsApi(launchRoot))
            rs::ui::LogWarning("Game tracking", "Game tracking could not be configured. Match overlays may be unavailable. [RS-P03]");
        // Run disjoint pre-launch stages in parallel while preserving ordering dependencies:
        // - IntroLogo: only modifies WebCache/
        // - NativePing: only modifies Engine.upk
        // - NativeInventory (ProjectX.upk) -> then NativeAvatar (GFxShell_SF / Startup /
        //   GFX_StartMenu / GFX_PlayMenuV4), because NativeAvatar verifies the developer-title
        //   bridge that NativeInventory writes to NativeInventory/session.json + ProjectX.upk.
        // All complete before RankSpoofBridge runs (which layers on top of GFxShell_SF / GFX_PlayMenuV4).
        const auto assetsRoot = ExecutableFolder() / L"assets";
        struct IntroLaunchResult {
            bool installed = false;
            bool fatal = false;
            std::string error;
        };
        auto introFuture = std::async(std::launch::async, [platform, launchRoot]() -> IntroLaunchResult {
            IntroLaunchResult res;
            if (platform == LaunchPlatform::Heroic) return res;
            const bool recoveryWasPending =
                std::filesystem::is_regular_file(IntroLogoRoot() / L"installed.json");
            res.installed = InstallIntroLogoFiles(platform, launchRoot, res.error);
            if (!res.installed) {
                // Only an unfinished recovery blocks the launch. Once it is done,
                // new branding that cannot be prepared is skipped like any other.
                if ((recoveryWasPending && std::filesystem::is_regular_file(IntroLogoRoot() / L"installed.json")) ||
                    std::filesystem::is_regular_file(IntroLogoRoot() / L"transaction.pending")) {
                    res.fatal = true;
                } else {
                    LogIntroLogo("Skipped optional local start-screen branding: " + res.error);
                }
            }
            return res;
        });
        auto pingFuture = std::async(std::launch::async, [launchRoot, assetsRoot]() {
            return PrepareNativePing(launchRoot, assetsRoot);
        });
        const auto nativeInventory = PrepareNativeInventory(launchRoot, assetsRoot);
        std::pair<bool, std::string> nativeAvatar{false, {}};
        if (nativeInventory.first) {
            nativeAvatar = PrepareNativeAvatar(launchRoot, assetsRoot);
        }

        const auto introResult = introFuture.get();
        const auto nativePing = pingFuture.get();

        bool rollbackIntroBranding = introResult.installed;
        struct IntroBrandingGuard {
            bool& rollback;
            ~IntroBrandingGuard() {
                if (rollback) { std::string ignored; RestoreIntroLogoFiles(ignored); }
            }
        } introBrandingGuard{rollbackIntroBranding};
        bool rollbackInventory = nativeInventory.first;
        struct InventoryGuard {
            bool& rollback;
            ~InventoryGuard() { if (rollback) RestoreNativeInventory(ExecutableFolder() / L"assets"); }
        } inventoryGuard{rollbackInventory};
        bool rollbackPing = nativePing.first;
        struct PingGuard {
            bool& rollback;
            ~PingGuard() { if (rollback) RestoreNativePing(ExecutableFolder() / L"assets"); }
        } pingGuard{rollbackPing};
        bool rollbackAvatar = nativeAvatar.first;
        struct AvatarGuard {
            bool& rollback;
            ~AvatarGuard() { if (rollback) RestoreNativeAvatar(ExecutableFolder() / L"assets"); }
        } avatarGuard{rollbackAvatar};

        std::filesystem::path activeNameHelper;
        bool nameProxyArmed = false;
        const auto rollbackNameProxy = [&] {
            if (!nameProxyArmed || activeNameHelper.empty()) return;
            StopProcesses(L"RocketSwap.NameSpoofBridge.exe");
            RunHelperCleanup(activeNameHelper);
            nameProxyArmed = false;
        };

        if (introResult.fatal) { lastError_ = introResult.error; rollbackNameProxy(); return false; }
        if (!nativeInventory.first) { lastError_ = nativeInventory.second; rollbackNameProxy(); return false; }
        if (!nativePing.first) { lastError_ = nativePing.second; rollbackNameProxy(); return false; }
        if (!nativeAvatar.first) { lastError_ = nativeAvatar.second; rollbackNameProxy(); return false; }

        // Arm the shared launch-scoped Epic display proxy when Name Spoofing or
        // Fake Friends has an active rule. The helper reads per-user config
        // itself so account IDs and display names never appear in a process
        // command line. It also watches this RocketSwap process and cleans up
        // immediately if the app is force-closed.
        wchar_t localData[MAX_PATH]{};
        // Titles own the underlying UI. Rank/reward display edits are applied
        // afterward and recover first under the shared rank-owner mutex.
        struct RankLaunchGuard {
            HANDLE process = nullptr;
            bool rollback = true;
            ~RankLaunchGuard() {
                if (!process) return;
                if (rollback && WaitForSingleObject(process, 0) == WAIT_TIMEOUT) {
                    const HANDLE cancel = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\RocketSwapRS.Rank.Cancel");
                    if (cancel) { SetEvent(cancel); CloseHandle(cancel); }
                    WaitForSingleObject(process, 20000);
                }
                CloseHandle(process);
            }
        } rankGuard;
        if (GetEnvironmentVariableW(L"LOCALAPPDATA", localData, MAX_PATH) > 0) {
            const auto config = std::filesystem::path(localData) / L"RocketSwapRS" / L"rank-spoof.tsv";
            std::ifstream input(config, std::ios::binary); std::string line;
            if (input && std::getline(input, line) && RankDisplayRequested(line)) {
                std::vector<std::string> fields; size_t start = 0;
                while (true) { size_t tab = line.find('\t', start); fields.push_back(line.substr(start, tab == std::string::npos ? tab : tab - start)); if (tab == std::string::npos) break; start = tab + 1; }
                const auto root = launchRoot;
                const auto cooked = root / L"TAGame" / L"CookedPCConsole";
                const auto helper = ExecutableFolder() / L"assets" / L"tools" / L"rank" / L"RocketSwap.RankSpoofBridge.exe";
                if (fields.size() < 4 || !std::filesystem::is_regular_file(helper) || !std::filesystem::is_directory(cooked)) {
                    lastError_ = "Rank Spoofer is configured but its helper or Rocket League folder is missing.";
                    rollbackNameProxy(); return false;
                }
                auto quote = [](const std::wstring& text) { return L"\"" + text + L"\""; };
                std::wstring command = quote(helper.wstring()) + L" run " + quote(cooked.wstring()) + L" " +
                    quote(Wide(fields[1])) + L" " + quote(Wide(fields[2])) + L" " + quote(Wide(fields[3]));
                if (fields.size() >= 5) command += L" " + quote(Wide(fields[4]));
                else command += L" -1";
                command += fields[0] == "1" ? L" 1" : L" 0";
                command += fields.size() >= 6 ? L" " + quote(Wide(fields[5])) : L" -1";
                const auto ready = std::filesystem::path(localData) / L"RocketSwapRS" / L"RankSpoofing" / L"ready";
                std::error_code readyError;
                std::filesystem::remove(ready, readyError);
                STARTUPINFOW si{sizeof(si)}; si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE; PROCESS_INFORMATION pi{};
                if (!CreateProcessW(helper.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, helper.parent_path().c_str(), &si, &pi)) {
                    lastError_ = "The Rank Spoofer could not start.";
                    rollbackNameProxy(); return false;
                }
                CloseHandle(pi.hThread);
                rankGuard.process = pi.hProcess;
                bool helperExited = false; DWORD helperCode = 0;
                for (int attempt = 0; attempt < 3000 && !std::filesystem::is_regular_file(ready); ++attempt) {
                    if (WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0) { helperExited = true; GetExitCodeProcess(pi.hProcess, &helperCode); break; }
                    Sleep(20);
                }
                if (!helperExited && !std::filesystem::is_regular_file(ready)) {
                    TerminateProcess(pi.hProcess, ERROR_TIMEOUT);
                    WaitForSingleObject(pi.hProcess, 3000);
                    StopProcesses(L"rank_spoof.exe");
                    StopProcesses(L"reward_level.exe");
                    const auto original = std::filesystem::path(localData) / L"RocketSwapRS" /
                                          L"RankSpoofing" / L"Backups" /
                                          L"GFX_PlayMenuV4_SF.upk.orig";
                    std::error_code restoreError;
                    if (std::filesystem::is_regular_file(original))
                        std::filesystem::copy_file(original, cooked / L"GFX_PlayMenuV4_SF.upk",
                            std::filesystem::copy_options::overwrite_existing, restoreError);
                    std::filesystem::remove(ready, restoreError);
                    // Let the helper recover its separately tracked reward shell as well.
                    std::wstring restoreCommand = quote(helper.wstring()) + L" restore " + quote(cooked.wstring());
                    STARTUPINFOW restoreSi{sizeof(restoreSi)}; PROCESS_INFORMATION restorePi{};
                    if (CreateProcessW(helper.c_str(), restoreCommand.data(), nullptr, nullptr, FALSE,
                                       CREATE_NO_WINDOW, nullptr, helper.parent_path().c_str(), &restoreSi, &restorePi)) {
                        CloseHandle(restorePi.hThread);
                        WaitForSingleObject(restorePi.hProcess, 20000);
                        CloseHandle(restorePi.hProcess);
                    }
                }
                if (!std::filesystem::is_regular_file(ready)) {
                    lastError_ = helperExited
                        ? "Rank display could not be prepared. Try Original season rewards, then retry."
                        : "Rank Spoofer did not prepare within 60 seconds; all launch changes were rolled back.";
                    rollbackNameProxy(); return false;
                }
            }
        }
        // Start the display proxy after file preparation. Its game-start
        // timeout must cover launcher startup, never package patching.
        if (GetEnvironmentVariableW(L"LOCALAPPDATA", localData, MAX_PATH) > 0) {
            const auto dataRoot = std::filesystem::path(localData) / L"RocketSwapRS";
            const auto nameConfig = dataRoot / L"name-spoof.tsv";
            std::ifstream input(nameConfig, std::ios::binary);
            std::string line;
            bool nameEnabled = false;
            if (input && std::getline(input, line) && !line.empty() && line[0] == '1') {
                std::vector<std::string> fields; size_t start = 0;
                while (true) {
                    const size_t tab = line.find('\t', start);
                    fields.push_back(line.substr(start, tab == std::string::npos ? tab : tab - start));
                    if (tab == std::string::npos) break;
                    start = tab + 1;
                }
                if (fields.size() < 3 || fields[1].size() != 32 || fields[2].empty()) {
                    lastError_ = "Name Spoofer is enabled but its account ID or display name is invalid.";
                    return false;
                }
                nameEnabled = true;
            }
            bool fakeFriendsEnabled = false;
            {
                std::ifstream fakeInput(dataRoot / L"fake-friends.json", std::ios::binary);
                try {
                    nlohmann::json fakeConfig;
                    if (fakeInput) fakeInput >> fakeConfig;
                    if (fakeConfig.contains("friends") && fakeConfig["friends"].is_array()) {
                        fakeFriendsEnabled = std::any_of(
                            fakeConfig["friends"].begin(), fakeConfig["friends"].end(),
                            [](const nlohmann::json& item) {
                                return item.is_object() && item.value("active", true) &&
                                       item.value("accountId", std::string{}).size() == 32 &&
                                       !item.value("displayName", std::string{}).empty();
                            });
                    }
                } catch (...) {
                    fakeFriendsEnabled = false;
                }
            }
            if (nameEnabled || fakeFriendsEnabled) {
                activeNameHelper = ExecutableFolder() / L"assets" / L"tools" / L"name-spoof" /
                                   L"RocketSwap.NameSpoofBridge.exe";
                if (!std::filesystem::is_regular_file(activeNameHelper)) {
                    lastError_ = HelperLaunchError(ERROR_FILE_NOT_FOUND) +
                                 "\nTechnical cause:\nstage=name_helper_start result=missing";
                    return false;
                }
                const auto nameStateDir = dataRoot / L"NameSpoofing";
                const auto ready = nameStateDir / L"ready";
                const auto proxySnapshot = nameStateDir / L"rs-proxy-snapshot.json";
                std::error_code staleEc;
                const bool staleNameProxy =
                    ProcessRunning(L"RocketSwap.NameSpoofBridge.exe") ||
                    std::filesystem::is_regular_file(proxySnapshot, staleEc) ||
                    std::filesystem::is_regular_file(ready, staleEc);
                if (staleNameProxy) {
                    StopProcesses(L"RocketSwap.NameSpoofBridge.exe");
                    RunHelperCleanup(activeNameHelper);
                }
                // HelperStart.cs keeps this marker while the Windows prompt is open.
                const auto approval = nameStateDir / L"approval-pending";
                const auto helperStatus = nameStateDir / L"session-status.json";
                std::error_code staleFile;
                for (const auto& stale : {ready, approval, helperStatus}) std::filesystem::remove(stale, staleFile);
                auto quote = [](const std::wstring& text) { return L"\"" + text + L"\""; };
                std::wstring command = quote(activeNameHelper.wstring()) + L" run-config " +
                                       std::to_wstring(GetCurrentProcessId());
                STARTUPINFOW si{sizeof(si)}; si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
                PROCESS_INFORMATION pi{};
                if (!CreateProcessW(activeNameHelper.c_str(), command.data(), nullptr, nullptr, FALSE,
                                    CREATE_NO_WINDOW, nullptr, activeNameHelper.parent_path().c_str(), &si, &pi)) {
                    const DWORD error = GetLastError();
                    lastError_ = HelperLaunchError(error) +
                                 "\nTechnical cause:\nstage=name_helper_start api=CreateProcessW win32=" + std::to_string(error);
                    return false;
                }
                CloseHandle(pi.hThread);
                const auto exists = [](const std::filesystem::path& file) {
                    std::error_code ignored; return std::filesystem::is_regular_file(file, ignored);
                };
                const NameHelperWait helperWait = WaitForNameHelper(
                    [&] { return exists(ready); },
                    [&] { return WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0; },
                    [&] {
                        const bool pending = exists(approval);
                        certificateApprovalPending.store(pending);
                        return pending;
                    },
                    [] { return certificateApprovalAbandoned.load(); },
                    [] { return std::chrono::steady_clock::now(); }, [] { Sleep(20); });
                certificateApprovalPending.store(false);
                DWORD helperCode = 0;
                if (helperWait == NameHelperWait::Exited) GetExitCodeProcess(pi.hProcess, &helperCode);
                CloseHandle(pi.hProcess);
                if (helperWait != NameHelperWait::Ready) {
                    StopProcesses(L"RocketSwap.NameSpoofBridge.exe");
                    RunHelperCleanup(activeNameHelper);
                    lastError_ = NameHelperFailure(helperWait, helperCode, NameHelperRecordedFailure(helperStatus));
                    return false;
                }
                nameProxyArmed = true;
            }
        }
        const wchar_t* target = platform == LaunchPlatform::Steam
                                    ? L"steam://rungameid/252950"
                                    : platform == LaunchPlatform::Epic
                                          // Match the original C# launcher flow.
                                          ? L"com.epicgames.launcher://apps/Sugar?action=launch&silent=true"
                                          : L"heroic://launch/rocket-league";
        // Launcher protocols are the supported ownership-aware way to start
        // Rocket League. Steam accepts launch options after the URL; Epic and
        // Heroic own their argument forwarding and are opened without a fake
        // command-line parameter.
        const std::wstring wideArgs = Wide(arguments);
        const wchar_t* parameters =
            platform == LaunchPlatform::Steam && !wideArgs.empty() ? wideArgs.c_str() : nullptr;
        const HINSTANCE result =
            ShellExecuteW(nullptr, L"open", target, parameters, nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(result) <= 32) {
            lastError_ = "Windows could not open the selected launcher. Verify it is installed and associated with its launch protocol.";
            rollbackNameProxy();
            return false;
        }
        { std::scoped_lock lock(stateMutex_); preferred_ = platform; }  // Launch thread; the UI also reads it.
        // From here the branded files belong to the live launch session. The
        // application/game-exit watchdog owns their eventual restoration.
        rollbackIntroBranding = false;
        rollbackMenuTicker = false;
        rankGuard.rollback = false;
        rollbackAvatar = false;
        rollbackPing = false;
        rollbackInventory = false;
        return true;
    }
    bool RestoreIntroBranding() override { return RestoreIntroLogoFiles(lastError_); }
    bool RestoreMenuAdvertisement() override {
        lastError_.clear();
        const auto inventory = RestoreNativeInventory(ExecutableFolder() / L"assets");
        if (!inventory.first) { lastError_ = inventory.second; return false; }
        const auto ping = RestoreNativePing(ExecutableFolder() / L"assets");
        if (!ping.first) { lastError_ = ping.second; return false; }
        const auto underglow = RestoreNativeUnderglow(ExecutableFolder() / L"assets");
        if (!underglow.first) { lastError_ = underglow.second; return false; }
        const auto avatar = RestoreNativeAvatar(ExecutableFolder() / L"assets");
        if (!avatar.first) { lastError_ = avatar.second; return false; }
        bool ok = true;
        for (const auto& root : {EpicRocketLeagueRoot(), SteamRocketLeagueRoot(), ManualRocketLeagueRoot()}) {
            std::string detail;
            if (!RestoreMenuAdvertisementFile(root, detail)) {
                ok = false;
                rs::ui::LogErrorDetailed("Menu appearance", "The menu advertisement could not be restored. Verify Rocket League's files in your launcher. [RS-H05]", detail);
                lastError_ = "The menu advertisement could not be restored. Verify Rocket League's files in your launcher. [RS-H05]";
            }
        }
        return ok;
    }
    const std::string& LastError() const override { return lastError_; }

private:
    std::vector<PlatformStatus> platforms_;
    // Guards preferred_ and joyToKeyPath_: the launch thread (Launch,
    // RestartJoyToKey) and the UI (Settings re-scans, launcher cards) share them.
    mutable std::mutex stateMutex_;
    LaunchPlatform preferred_ = LaunchPlatform::Epic;
    std::filesystem::path joyToKeyPath_;
    bool joyToKeyEnabled_ = false;
    std::string lastError_;
};

class GameStatusService final : public IGameStatusService {
public:
    GameStatusService() { Refresh(); }

    // Launch preparation refreshes from a background thread while the main loop
    // and pages read: hand out copies and swap in a complete new status under
    // the lock, so a reader never sees a string being rewritten.
    GameStatus Status() const override { std::scoped_lock lock(mutex_); return status_; }
    void Refresh() override {
        GameStatus next;
        const auto root = RocketLeagueRootForPlatform(selectedGamePlatform.load());
        const auto executable = RocketLeagueExecutable(root);
        next.installed = !executable.empty();
        next.running = ProcessRunning(L"RocketLeague.exe");
        next.version = !executable.empty() ? Narrow(FileVersion(executable))
                                           : next.installed ? "Installed" : "Not detected";
        next.installPath = Narrow(root.wstring());
        next.activeModifications = 0;
        next.state = next.running ? ConnectionState::Ready
                                  : next.installed ? ConnectionState::Warning : ConnectionState::Offline;
        std::scoped_lock lock(mutex_);
        status_ = std::move(next);
    }

private:
    mutable std::mutex mutex_;
    GameStatus status_;
};

std::wstring QuoteArgument(const std::wstring& value) {
    std::wstring quoted = L"\"";
    unsigned int slashes = 0;
    for (wchar_t ch : value) {
        if (ch == L'\\') { ++slashes; continue; }
        if (ch == L'\"') {
            quoted.append(slashes * 2 + 1, L'\\');
            quoted.push_back(ch); slashes = 0; continue;
        }
        quoted.append(slashes, L'\\'); slashes = 0; quoted.push_back(ch);
    }
    quoted.append(slashes * 2, L'\\');
    quoted.push_back(L'\"');
    return quoted;
}

class ItemSwapService final : public IItemSwapService {
public:
    ItemSwapService(GameStatusService& game, ItemCatalog& catalog) : game_(game), catalog_(catalog) {
        LoadPrepared();
        RefreshActiveCount();
        if (prepared_.empty() && installedCount_ > 0) MigrateInstalledSelections();
    }

    bool Apply(const Item& target, const Item& donor, const Paint& paint,
               const std::string& boostColorHex) override {
        std::scoped_lock lock(operationMutex_);
        lastError_.clear();
        if (paint.experimental) {
            lastError_ = "Testing paints are available for item spawning only.";
            return false;
        }
        if (target.category != donor.category) {
            lastError_ = "Slot mismatch: " + target.name + " is " + CategoryLabel(target.category) +
                         ", but " + donor.name + " is " + CategoryLabel(donor.category) + ".";
            return false;
        }
        // A body can be recoloured in place: pick the same body as its own donor
        // plus a paint (e.g. Fennec -> Fennec, Black). There is no mesh change, so
        // the engine paints the equipped body package directly. Every other slot
        // still needs a genuinely different donor to have anything to redirect to.
        const bool sameItemBodyRepaint =
            target.id == donor.id && target.category == ItemCategory::Body && !paint.none;
        if (target.id == donor.id && !sameItemBodyRepaint) {
            lastError_ = target.category == ItemCategory::Body
                ? "Pick a paint to recolour this body in place, or choose a different donor body."
                : "Choose a different visual item.";
            return false;
        }
        game_.Refresh();
        const GameStatus& status = game_.Status();
        if (!status.installed || status.installPath.empty()) {
            lastError_ = "Rocket League was not found. Use Launch > Scan again first.";
            return false;
        }
        if (status.running) {
            lastError_ = "Close Rocket League before applying item swaps. Painted decals and bodies edit game packages that Rocket League keeps locked while running.";
            return false;
        }
        std::filesystem::path cooked = std::filesystem::path(Wide(status.installPath)) /
                                       L"TAGame" / L"CookedPCConsole";
        std::wstring slot;
        switch (target.category) {
            case ItemCategory::Body: slot = L"Body"; break;
            case ItemCategory::Wheels: slot = L"Wheels"; break;
            case ItemCategory::Boost: slot = L"Rocket Boost"; break;
            case ItemCategory::Decal: slot = L"Decal"; break;
            case ItemCategory::Topper: slot = L"Topper"; break;
            case ItemCategory::Antenna: slot = L"Antenna"; break;
            case ItemCategory::Trail: slot = L"Trail"; break;
            case ItemCategory::Explosion: slot = L"Goal Explosion"; break;
            case ItemCategory::Banner: slot = L"Player Banner"; break;
            case ItemCategory::PlayerAnthem: slot = L"Player Anthem"; break;
            case ItemCategory::EngineAudio: slot = L"Engine Audio"; break;
            case ItemCategory::AvatarBorder: slot = L"Avatar Border"; break;
            case ItemCategory::Other: slot = L"Other"; break;
            case ItemCategory::PaintFinish: slot = L"Paint Finish"; break;
            case ItemCategory::Crate: slot = L"Crate"; break;
            case ItemCategory::Blueprint: slot = L"Blueprint"; break;
            case ItemCategory::BoostAudio: slot = L"Boost Audio"; break;
            case ItemCategory::PlayerTitle: slot = L"Player Title"; break;
            case ItemCategory::Currency: slot = L"Currency"; break;
            default: lastError_ = "This item category cannot be redirected."; return false;
        }
        std::vector<std::wstring> arguments = {L"apply", L"--cooked", cooked.wstring(), L"--slot", slot,
            L"--target", Wide(target.name), L"--donor", Wide(donor.name),
            L"--target-id", std::to_wstring(target.productId),
            L"--donor-id", std::to_wstring(donor.productId)};
        if (!paint.none) { arguments.push_back(L"--paint"); arguments.push_back(Wide(paint.id)); }
        if (!boostColorHex.empty()) {
            arguments.push_back(L"--boost-color");
            arguments.push_back(Wide(boostColorHex));
        }
        const bool ok = Run(arguments);
        if (ok) {
            PreparedSwap prepared;
            prepared.display = {target.name, donor.name, Narrow(slot), paint.id};
            prepared.targetId = target.productId;
            prepared.donorId = donor.productId;
            prepared.boostColor = boostColorHex;
            const auto existing = std::find_if(prepared_.begin(), prepared_.end(),
                [&](const PreparedSwap& item) { return item.display.targetName == target.name; });
            if (existing == prepared_.end()) prepared_.push_back(std::move(prepared));
            else *existing = std::move(prepared);
            RebuildActive();
            SavePrepared();
            RefreshActiveCount();
        }
        return ok;
    }

    bool RestoreAll() override {
        std::scoped_lock lock(operationMutex_);
        lastError_.clear();
        game_.Refresh();
        if (game_.Status().running) {
            lastError_ = "Close Rocket League before restoring custom headlights and items.";
            return false;
        }
        const bool ok = Run({L"restore-all"});
        if (ok) {
            installedCount_ = 0; prepared_.clear(); active_.clear(); activeCount_ = 0;
            RebuildActive();
            SavePrepared();
        }
        if (!ok) return false;
        // Custom cars are applied above appearance on the same package.
        // Unwind them first so appearance can verify its recorded preimage.
        const auto assets = ExecutableFolder() / L"assets";
        const auto trainer = RestoreAerialTrainer(assets);
        if (!trainer.first) { lastError_ = trainer.second; return false; }
        const auto cars = RestoreCustomCars(assets);
        if (!cars.first) { lastError_ = cars.second; return false; }
        const auto appearance = RestoreAppearance(assets);
        if (!appearance.first) { lastError_ = appearance.second; return false; }
        const auto wheelTrim = RestoreWheelTrim(assets);
        if (!wheelTrim.first) { lastError_ = wheelTrim.second; return false; }
        auto settings = LoadAppearance();
        settings.headlightsEnabled = false;
        settings.flipResetEnabled = false;
        settings.hideDemoSmoke = false;
        settings.hideDemoBoomText = false;
        if (!SaveAppearance(settings, lastError_)) return false;
        return true;
    }
    bool RestoreSessionFiles() override {
        std::scoped_lock lock(operationMutex_);
        lastError_.clear();
        if (installedCount_ <= 0) RefreshActiveCount();
        if (installedCount_ <= 0) return true;
        const bool ok = Run({L"restore-all"});
        if (ok) installedCount_ = 0;
        return ok;
    }
    bool ApplyEquipped() override {
        std::scoped_lock lock(operationMutex_);
        lastError_.clear();
        game_.Refresh();
        if (game_.Status().running) { lastError_ = "Close Rocket League before preparing equipped swaps."; return false; }
        RefreshActiveCount();
        // Matching counts do not prove that the installed items and paints
        // match these selections, especially after another build used them.
        if (installedCount_ > 0 && !Run({L"restore-all"})) return false;
        installedCount_ = 0;
        for (const PreparedSwap& item : prepared_) {
            std::vector<std::wstring> args = {
                L"apply", L"--cooked", (std::filesystem::path(Wide(game_.Status().installPath)) /
                    L"TAGame" / L"CookedPCConsole").wstring(),
                L"--slot", Wide(item.display.slot), L"--target", Wide(item.display.targetName),
                L"--donor", Wide(item.display.donorName),
                L"--target-id", std::to_wstring(item.targetId),
                L"--donor-id", std::to_wstring(item.donorId)};
            if (!item.display.paint.empty() && item.display.paint != "none") {
                args.push_back(L"--paint"); args.push_back(Wide(item.display.paint));
            }
            if (!item.boostColor.empty()) {
                args.push_back(L"--boost-color"); args.push_back(Wide(item.boostColor));
            }
            if (!Run(args)) {
                const auto failure = lastError_;
                if (Run({L"restore-all"})) { installedCount_ = 0; lastError_ = failure; }
                else {
                    const auto recoveryFailure = lastError_;
                    RefreshActiveCount();
                    lastError_ = ItemPreparationRecoveryFailure(failure, recoveryFailure);
                }
                return false;
            }
            ++installedCount_;
        }
        // Local scoreboard titles are cosmetic and run at every launch, even
        // with no features on. If they cannot be prepared (report 29: a
        // TAGame.upk RocketSwap cannot read), skip them for this launch with a
        // warning instead of failing it. The bridge changes no file on failure.
        localTitlesSkipped_ = false;
        if (!Run({L"prepare-local-titles", L"--cooked", (std::filesystem::path(Wide(game_.Status().installPath)) /
            L"TAGame" / L"CookedPCConsole").wstring()})) {
            localTitlesSkipped_ = true;
            // RS-P06 is only for a game file the bridge could not prepare. When
            // the bridge itself could not start (report 33: blocked by a security
            // app), name that instead; every swap needs the same helper.
            if (lastStartError_ != 0) {
                const auto split = lastError_.find("\nTechnical cause:\n");
                rs::ui::LogWarningDetailed("Items and titles", lastError_.substr(0, split),
                    split == std::string::npos ? lastError_ : lastError_.substr(split + 18));
            } else {
                rs::ui::LogWarningDetailed("Items and titles",
                    "Local scoreboard titles were skipped for this launch because a game file could not be prepared. "
                    "Everything else still works. Verify game files in your launcher if this repeats. [RS-P06]", lastError_);
            }
            lastError_.clear();
        }
        RefreshActiveCount();
        return true;
    }
    bool VerifyEquipped() override {
        std::scoped_lock lock(operationMutex_);
        lastError_.clear();
        for (const PreparedSwap& item : prepared_) {
            if (!Run({L"verify", L"--target-id", std::to_wstring(item.targetId),
                      L"--donor-id", std::to_wstring(item.donorId),
                      L"--paint", Wide(item.display.paint)})) return false;
        }
        return localTitlesSkipped_ || Run({L"verify-local-titles"});
    }
    bool Revert(const AppliedSwap& swap) override {
        std::scoped_lock lock(operationMutex_);
        lastError_.clear();
        const auto prepared = std::find_if(prepared_.begin(), prepared_.end(),
            [&](const PreparedSwap& item) {
                return item.display.targetName == swap.targetName;
            });
        // Revert is intentionally idempotent. The app restores physical UPK
        // files after a play session but keeps these prepared selections so it
        // can reinstall them on the next RocketSwap launch. In that state the
        // row is still real, but there is no live bridge mapping to restore.
        // Removing the saved selection is therefore the complete revert.
        if (prepared == prepared_.end()) {
            RebuildActive();
            return true;
        }

        std::string installed;
        if (!Run({L"list"}, &installed)) return false;
        bool targetIsInstalled = false;
        std::istringstream lines(installed);
        std::string line;
        while (std::getline(lines, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const size_t tab = line.find('\t');
            const std::string target = line.substr(0, tab);
            if (target == swap.targetName) { targetIsInstalled = true; break; }
        }

        const bool ok = !targetIsInstalled ||
            Run({L"restore-one", L"--target", Wide(swap.targetName)});
        if (ok) {
            std::erase_if(prepared_, [&](const PreparedSwap& item) {
                return item.display.targetName == swap.targetName;
            });
            RebuildActive(); SavePrepared(); RefreshActiveCount();
        }
        return ok;
    }
    bool RestoreWhenGameCloses() override {
        std::scoped_lock lock(operationMutex_);
        lastError_.clear();
        const std::filesystem::path bridge = ExecutableFolder() / L"assets" / L"tools" /
                                             L"swapper" / L"RocketSwap.SwapperBridge.exe";
        if (!std::filesystem::is_regular_file(bridge)) {
            lastError_ = "The verified swap cleanup engine is missing.";
            return false;
        }
        std::wstring command = QuoteArgument(bridge.wstring()) + L" restore-after-game";
        STARTUPINFOW startup{sizeof(startup)};
        startup.dwFlags = STARTF_USESHOWWINDOW;
        startup.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION process{};
        const BOOL started = CreateProcessW(
            bridge.c_str(), command.data(), nullptr, nullptr, FALSE,
            CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | DETACHED_PROCESS, nullptr,
            bridge.parent_path().c_str(), &startup, &process);
        if (!started) {
            lastError_ = "Windows could not schedule swap cleanup after Rocket League closes.";
            return false;
        }
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        return true;
    }
    int ActiveCount() const override {
        std::scoped_lock lock(snapshotMutex_);
        return static_cast<int>(activeSnapshot_.size());
    }
    std::vector<AppliedSwap> Active() const override {
        std::scoped_lock lock(snapshotMutex_);
        return activeSnapshot_;
    }
    std::string LastError() const override {
        std::scoped_lock lock(operationMutex_);
        return lastError_;
    }

private:
    struct PreparedSwap {
        AppliedSwap display;
        int targetId = 0;
        int donorId = 0;
        std::string boostColor;
    };
    static std::filesystem::path PreparedPath() {
        wchar_t local[MAX_PATH]{};
        if (GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH) == 0) return {};
        return std::filesystem::path(local) / L"RocketSwapRS" / L"equipped-item-swaps.tsv";
    }
    void RebuildActive() {
        active_.clear(); active_.reserve(prepared_.size());
        for (const PreparedSwap& item : prepared_) active_.push_back(item.display);
        activeCount_ = static_cast<int>(active_.size());
        // Rendering reads a separate snapshot so it stays responsive during
        // a package build while transaction writes remain serialized.
        std::scoped_lock lock(snapshotMutex_);
        activeSnapshot_ = active_;
    }
    void SavePrepared() const {
        const auto path = PreparedPath(); if (path.empty()) return;
        std::error_code ec; std::filesystem::create_directories(path.parent_path(), ec);
        const auto temporary = path.wstring() + L".tmp";
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        for (const PreparedSwap& item : prepared_)
            out << item.display.targetName << '\t' << item.display.donorName << '\t'
                << item.display.slot << '\t' << item.display.paint << '\t'
                << item.targetId << '\t' << item.donorId << '\t' << item.boostColor << '\n';
        out.close();
        if (out) MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }
    void LoadPrepared() {
        std::ifstream in(PreparedPath(), std::ios::binary); std::string line;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::vector<std::string> f; std::size_t start = 0;
            while (true) { const auto tab = line.find('\t', start);
                f.push_back(line.substr(start, tab == std::string::npos ? tab : tab - start));
                if (tab == std::string::npos) break; start = tab + 1; }
            if (f.size() < 6) continue;
            try { prepared_.push_back({{f[0], f[1], f[2], f[3]}, std::stoi(f[4]),
                                      std::stoi(f[5]), f.size() > 6 ? f[6] : ""}); } catch (...) {}
        }
        RebuildActive();
    }
    void MigrateInstalledSelections() {
        std::string list;
        if (!Run({L"list"}, &list)) return;
        std::istringstream lines(list); std::string line;
        while (std::getline(lines, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::vector<std::string> f; std::size_t start = 0;
            while (true) { const auto tab = line.find('\t', start);
                f.push_back(line.substr(start, tab == std::string::npos ? tab : tab - start));
                if (tab == std::string::npos) break; start = tab + 1; }
            if (f.size() < 3) continue;
            const Item* target = nullptr; const Item* donor = nullptr;
            for (const Item& item : catalog_.All()) {
                if (!target && item.name == f[0]) target = &item;
                if (!donor && item.name == f[1]) donor = &item;
            }
            if (!target || !donor) continue;
            prepared_.push_back({{f[0], f[1], f[2], f.size() > 3 ? f[3] : "none"},
                                 target->productId, donor->productId, ""});
        }
        RebuildActive(); SavePrepared();
    }
    bool Run(const std::vector<std::wstring>& arguments, std::string* captured = nullptr) {
        const std::filesystem::path bridge = ExecutableFolder() / L"assets" / L"tools" /
                                             L"swapper" / L"RocketSwap.SwapperBridge.exe";
        if (!std::filesystem::is_regular_file(bridge)) {
            lastError_ = "The verified swap engine is missing from the application assets.";
            return false;
        }
        std::wstring command = QuoteArgument(bridge.wstring());
        for (const auto& argument : arguments) command += L" " + QuoteArgument(argument);

        SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
        HANDLE readPipe = nullptr, writePipe = nullptr;
        if (!CreatePipe(&readPipe, &writePipe, &security, 0)) {
            lastError_ = "Windows could not create the swap engine output channel."; return false;
        }
        SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
        STARTUPINFOW startup{sizeof(startup)};
        startup.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
        startup.wShowWindow = SW_HIDE;
        startup.hStdOutput = writePipe; startup.hStdError = writePipe;
        PROCESS_INFORMATION process{};
        const BOOL started = CreateProcessW(bridge.c_str(), command.data(), nullptr, nullptr, TRUE,
                                            CREATE_NO_WINDOW, nullptr, bridge.parent_path().c_str(),
                                            &startup, &process);
        const DWORD startError = started ? 0 : GetLastError();
        CloseHandle(writePipe);
        lastStartError_ = startError;
        if (!started) {
            // Report 33: keep the Windows reason so a blocked helper is not
            // reported as a game-file problem.
            CloseHandle(readPipe);
            lastError_ = HelperLaunchError(startError) + "\nTechnical cause:\nThe verified swap engine could not start. "
                         "stage=swap_engine api=CreateProcessW win32=" + std::to_string(startError);
            return false;
        }
        // Drain output while the helper runs. Painted decal/body builds emit
        // enough progress text to fill a Windows pipe; waiting first caused a
        // parent/child deadlock that looked like a frozen application.
        std::string output; char buffer[4096]; DWORD read = 0;
        const ULONGLONG deadline = GetTickCount64() + 5ULL * 60ULL * 1000ULL;
        bool timedOut = false;
        for (;;) {
            DWORD available = 0;
            while (PeekNamedPipe(readPipe, nullptr, 0, nullptr, &available, nullptr) && available > 0) {
                const DWORD request = std::min<DWORD>(available, sizeof(buffer));
                if (!ReadFile(readPipe, buffer, request, &read, nullptr) || read == 0) break;
                output.append(buffer, read);
            }
            if (WaitForSingleObject(process.hProcess, 25) == WAIT_OBJECT_0) break;
            if (GetTickCount64() >= deadline) {
                timedOut = true; TerminateProcess(process.hProcess, 1); WaitForSingleObject(process.hProcess, 5000); break;
            }
        }
        // Do not perform a blocking final ReadFile. Paint helpers can spawn a
        // short-lived child that inherits stdout; that inherited write handle
        // keeps the pipe open after the bridge exits and previously left the
        // UI displaying "Applying..." forever. Drain only bytes already ready.
        for (;;) {
            DWORD available = 0;
            if (!PeekNamedPipe(readPipe, nullptr, 0, nullptr, &available, nullptr) || available == 0) break;
            const DWORD request = std::min<DWORD>(available, sizeof(buffer));
            if (!ReadFile(readPipe, buffer, request, &read, nullptr) || read == 0) break;
            output.append(buffer, read);
        }
        DWORD exitCode = 1; GetExitCodeProcess(process.hProcess, &exitCode);
        CloseHandle(readPipe); CloseHandle(process.hThread); CloseHandle(process.hProcess);
        while (!output.empty() && (output.back() == '\r' || output.back() == '\n')) output.pop_back();
        if (captured != nullptr) *captured = output;
        if (timedOut) lastError_ = "The painted swap exceeded five minutes and was stopped safely. Original files were not committed.";
        else if (exitCode != 0) lastError_ = output.empty() ? "The swap engine rejected the operation." : output;
        return !timedOut && exitCode == 0;
    }

    void RefreshActiveCount() {
        std::string status;
        if (!Run({L"status"}, &status)) return;
        const std::string marker = "\"active\":";
        const size_t pos = status.find(marker);
        if (pos == std::string::npos) return;
        try { installedCount_ = std::max(0, std::stoi(status.substr(pos + marker.size()))); }
        catch (...) { installedCount_ = 0; }
        activeCount_ = static_cast<int>(active_.size());
    }
    GameStatusService& game_;
    ItemCatalog& catalog_;
    mutable std::mutex operationMutex_;
    mutable std::mutex snapshotMutex_;
    std::vector<AppliedSwap> activeSnapshot_;
    int activeCount_ = 0;
    int installedCount_ = 0;
    bool localTitlesSkipped_ = false;
    DWORD lastStartError_ = 0;
    std::vector<AppliedSwap> active_;
    std::vector<PreparedSwap> prepared_;
    std::string lastError_;
};

}  // namespace

// ---------------------------------------------------------------------------

// Launches / stops the standalone WPF input-overlay helper
// (assets/tools/input-overlay). One overlay at a time; stopping terminates the
// helper process (the overlay also self-closes on Esc).
class InputOverlayService final : public IInputOverlayService {
public:
    ~InputOverlayService() override { Stop(); }

    void Start(int mode) override {
        Stop();
        mode_ = mode;
        const wchar_t* modeArg = mode == 3 ? L"kbm" : mode == 1 ? L"ps4" : mode == 2 ? L"ps5" : L"xbox";
        const std::filesystem::path bridge = ExecutableFolder() / L"assets" / L"tools" /
            L"input-overlay" / L"RocketSwap.InputOverlayBridge.exe";
        std::error_code ec;
        if (!std::filesystem::exists(bridge, ec)) return;
        std::wstring command = L"\"" + bridge.wstring() + L"\" --mode " + modeArg;
        STARTUPINFOW si{}; si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(bridge.c_str(), command.data(), nullptr, nullptr, FALSE,
                           CREATE_NO_WINDOW, nullptr, bridge.parent_path().c_str(), &si, &pi)) {
            CloseHandle(pi.hThread);
            process_ = pi.hProcess;
        }
    }

    void Stop() override {
        if (!process_) return;
        TerminateProcess(process_, 0);
        WaitForSingleObject(process_, 2000);
        CloseHandle(process_);
        process_ = nullptr;
    }

    bool IsRunning() override {
        if (!process_) return false;
        if (WaitForSingleObject(process_, 0) == WAIT_OBJECT_0) {  // closed itself (Esc)
            CloseHandle(process_); process_ = nullptr; return false;
        }
        return true;
    }

    int CurrentMode() const override { return mode_; }
    InputOverlayConfig Config(int mode) const override {
        const auto values = ReadSettings(); InputOverlayConfig config;
        const char* colorKey = mode == 3 ? "colorKbm" : mode == 1 ? "colorPs4" :
                               mode == 2 ? "colorPs5" : "colorXbox";
        auto text = [&](const char* key, const std::string& fallback) {
            const auto found = values.find(key); return found == values.end() ? fallback : found->second;
        };
        auto number = [&](const char* key, float fallback) {
            try { return std::stof(text(key, std::to_string(fallback))); } catch (...) { return fallback; }
        };
        config.color = text(colorKey, mode == 2 ? "white" : mode == 3 ? "white" : "black");
        config.highlight = text("highlight", "off");
        config.opacity = std::clamp(number("opacity", 1.0f), 0.3f, 1.0f);
        config.scale = std::clamp(number("scale", 1.0f), 0.5f, 2.0f);
        config.posX = std::clamp(number("positionX", 100.0f) / 100.0f, 0.0f, 1.0f);
        config.posY = std::clamp(number("positionY", 100.0f) / 100.0f, 0.0f, 1.0f);
        config.onlyOverGame = text("onlyOverGame", "true") == "true";
        return config;
    }
    void SetConfig(int mode, const InputOverlayConfig& config) override {
        auto values = ReadSettings();
        const char* colorKey = mode == 3 ? "colorKbm" : mode == 1 ? "colorPs4" :
                               mode == 2 ? "colorPs5" : "colorXbox";
        values[colorKey] = config.color; values["highlight"] = config.highlight;
        values["opacity"] = std::to_string(std::clamp(config.opacity, 0.3f, 1.0f));
        values["scale"] = std::to_string(std::clamp(config.scale, 0.5f, 2.0f));
        values["positionX"] = std::to_string(static_cast<int>(std::round(std::clamp(config.posX, 0.0f, 1.0f) * 100.0f)));
        values["positionY"] = std::to_string(static_cast<int>(std::round(std::clamp(config.posY, 0.0f, 1.0f) * 100.0f)));
        values["onlyOverGame"] = config.onlyOverGame ? "true" : "false";
        WriteSettings(values);
        if (IsRunning()) Start(mode);
    }

private:
    static std::filesystem::path SettingsPath() {
        wchar_t roaming[MAX_PATH]{};
        return GetEnvironmentVariableW(L"APPDATA", roaming, MAX_PATH)
            ? std::filesystem::path(roaming) / L"RLInputOverlay" / L"settings.txt"
            : std::filesystem::path();
    }
    static std::unordered_map<std::string, std::string> ReadSettings() {
        std::unordered_map<std::string, std::string> values;
        std::ifstream input(SettingsPath(), std::ios::binary); std::string line;
        while (std::getline(input, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const size_t split = line.find('=');
            if (split != std::string::npos) values[line.substr(0, split)] = line.substr(split + 1);
        }
        return values;
    }
    static void WriteSettings(const std::unordered_map<std::string, std::string>& values) {
        const auto path = SettingsPath(); if (path.empty()) return;
        std::error_code ec; std::filesystem::create_directories(path.parent_path(), ec);
        const auto temporary = std::filesystem::path(path.wstring() + L".tmp");
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        for (const auto& [key, value] : values) output << key << '=' << value << "\r\n";
        output.close();
        if (output) MoveFileExW(temporary.c_str(), path.c_str(),
                                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }
    HANDLE process_ = nullptr;
    int mode_ = 0;
};

struct PlaceholderBackend::Impl {
    ItemCatalog items;
    LoadoutService loadouts;
    TitleCatalog titles;
    WorkshopCatalog workshop;
    TrackerService tracker;
    OverlayService overlays;
    LaunchService launch;
    GameStatusService game;
    ItemSwapService swaps;
    InputOverlayService inputOverlay;

    Impl() : swaps(game, items) {}
};

PlaceholderBackend::PlaceholderBackend() : impl_(std::make_unique<Impl>()) {}
PlaceholderBackend::~PlaceholderBackend() = default;

ServiceHub PlaceholderBackend::hub() {
    ServiceHub hub;
    hub.items = &impl_->items;
    hub.loadouts = &impl_->loadouts;
    hub.titles = &impl_->titles;
    hub.workshop = &impl_->workshop;
    hub.tracker = &impl_->tracker;
    hub.overlays = &impl_->overlays;
    hub.launch = &impl_->launch;
    hub.game = &impl_->game;
    hub.swaps = &impl_->swaps;
    hub.inputOverlay = &impl_->inputOverlay;
    return hub;
}

}  // namespace rs::backend
