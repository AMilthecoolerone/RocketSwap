#include "backend/DiagnosticContext.h"

#include "app/PrivateBuildArchive.h"
#include "backend/Appearance.h"
#include "backend/CustomCars.h"
#include "backend/GameInstallPath.h"
#include "backend/InstantSuite.h"
#include "backend/NativeAvatar.h"
#include "backend/NativeUnderglow.h"
#include "backend/SaveHelperVersion.h"
#include "backend/SaveProfiles.h"
#include "backend/WheelTrim.h"

#include <windows.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <mutex>

namespace rs::backend {
namespace {
namespace fs = std::filesystem;

std::mutex g_mutex;
std::string g_gameRoot;
std::chrono::steady_clock::time_point g_cachedAt{};
app::DiagnosticContext g_cached;
constexpr auto kCacheLifetime = std::chrono::minutes(10);

fs::path LocalState() {
    wchar_t local[32768]{};
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", local, 32768);
    return length && length < 32768 ? fs::path(local) / L"RocketSwapRS" : fs::path{};
}

fs::path AppFolder() {
    wchar_t module[32768]{};
    const DWORD length = GetModuleFileNameW(nullptr, module, 32768);
    return length && length < 32768 ? fs::path(module).parent_path() : fs::path{};
}

std::string Prefix(const std::string& hash) { return hash.size() == 64 ? hash.substr(0, 12) : std::string{}; }

std::string FileVersion(const fs::path& file) {
    DWORD ignored = 0;
    const DWORD bytes = GetFileVersionInfoSizeW(file.c_str(), &ignored);
    if (bytes == 0) return {};
    std::vector<unsigned char> data(bytes);
    if (!GetFileVersionInfoW(file.c_str(), 0, bytes, data.data())) return {};
    VS_FIXEDFILEINFO* info = nullptr;
    UINT length = 0;
    if (!VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info), &length) || !info) return {};
    return std::to_string(HIWORD(info->dwFileVersionMS)) + "." + std::to_string(LOWORD(info->dwFileVersionMS)) + "." +
           std::to_string(HIWORD(info->dwFileVersionLS)) + "." + std::to_string(LOWORD(info->dwFileVersionLS));
}

bool HasItemSwaps() {
    std::ifstream input(LocalState() / L"equipped-item-swaps.tsv", std::ios::binary);
    for (std::string line; std::getline(input, line);)
        if (line.find_first_not_of(" \t\r") != std::string::npos) return true;
    return false;
}

std::string Join(const std::vector<std::string>& values, const char* separator) {
    std::string out;
    for (const auto& value : values) out += (out.empty() ? "" : separator) + value;
    return out;
}
}  // namespace

void SetDiagnosticGameRoot(const std::string& installPathUtf8) {
    std::lock_guard lock(g_mutex);
    if (g_gameRoot != installPathUtf8) { g_gameRoot = installPathUtf8; g_cachedAt = {}; }
}

app::DiagnosticContext DiagnosticContextAtError() {
    app::DiagnosticContext context;
    const auto platform = SelectedSaveProfilePlatform();
    context.emplace_back("launcher", platform == LaunchPlatform::Steam ? "steam"
        : platform == LaunchPlatform::Heroic ? "heroic" : "epic");

    std::vector<std::string> features;
    const auto add = [&](bool on, const char* name) { if (on) features.emplace_back(name); };
    try { add(LoadNativeAvatar().enabled, "profile_pictures"); } catch (...) {}
    try { add(LoadInstantSuite().enabled, "instant_suite"); } catch (...) {}
    try { const auto glow = LoadNativeUnderglow(); add(glow.enabled, "underglow"); add(glow.camberEnabled, "wheel_camber"); } catch (...) {}
    try { add(LoadWheelTrim().enabled, "wheel_trim"); } catch (...) {}
    try { const auto look = LoadAppearance(); add(look.headlightsEnabled, "headlights"); add(look.creditsEnabled, "credits"); add(look.tournamentCreditsEnabled, "tournament_credits"); add(look.flipResetEnabled, "reset_indicator"); add(look.hideDemoSmoke, "hide_demo_smoke"); add(look.hideDemoBoomText, "hide_demo_boom"); } catch (...) {}
    try { add(LoadCustomCarSettings().enabled, "custom_cars"); } catch (...) {}
    try { add(HasItemSwaps(), "item_swaps"); } catch (...) {}
    context.emplace_back("features", features.empty() ? "none" : Join(features, ","));

    // A session journal left in a RocketSwap state folder means recovery is pending.
    std::vector<std::string> pending;
    std::error_code ec;
    const auto state = LocalState();
    if (!state.empty() && fs::is_directory(state, ec)) {
        for (const auto& entry : fs::directory_iterator(state, ec)) {
            std::error_code itemError;
            if (!entry.is_directory(itemError)) continue;
            const auto name = entry.path().filename().string();
            if (name.empty() || !std::all_of(name.begin(), name.end(), [](unsigned char ch) { return std::isalnum(ch); }))
                continue;
            if (fs::is_regular_file(entry.path() / L"session.json", itemError)) pending.push_back(name);
        }
    }
    std::sort(pending.begin(), pending.end());
    context.emplace_back("recoveryPending", pending.empty() ? "none" : Join(pending, ","));
    return context;
}

app::DiagnosticContext DiagnosticContextBeforeSend() {
    std::string root;
    {
        std::lock_guard lock(g_mutex);
        if (g_cachedAt != std::chrono::steady_clock::time_point{} &&
            std::chrono::steady_clock::now() - g_cachedAt < kCacheLifetime) return g_cached;
        root = g_gameRoot;
    }
    app::DiagnosticContext context;
    if (!root.empty()) {
        const auto game = NormalizeGameInstallRoot(fs::u8path(root));
        const auto exe = game.empty() ? fs::path{} : game / L"Binaries/Win64/RocketLeague.exe";
        std::error_code ec;
        if (!exe.empty() && fs::is_regular_file(exe, ec)) {
            if (const auto version = FileVersion(exe); !version.empty()) context.emplace_back("gameVersion", version);
            try { if (const auto hash = Prefix(app::PrivateBuildFileHash(exe)); !hash.empty()) context.emplace_back("gameExeSha256", hash); }
            catch (...) {}
        }
    }
    const auto assets = AppFolder() / L"assets";
    try {
        const auto saveHelper = InstalledSaveHelperSha256(assets / L"tools/save-data/RocketSwap.SaveDataBridge.exe");
        if (!Prefix(saveHelper).empty()) context.emplace_back("saveHelperSha256", Prefix(saveHelper));
        context.emplace_back("saveHelperMatchesRelease", ExpectedSaveBridgeSha256.empty() ? "unknown"
            : SaveHelperMismatch(saveHelper, ExpectedSaveBridgeSha256) ? "no" : "yes");
    } catch (...) {}
    try {
        const auto native = app::PrivateBuildFileHash(
            assets / L"tools/native-avatar/runtime/RocketSwap.NativeAvatar/RocketSwap.NativeAvatar.exe");
        if (!Prefix(native).empty()) context.emplace_back("nativeHelperSha256", Prefix(native));
    } catch (...) {}
    try {
        const auto check = CheckInstalledHelpers(assets / L"tools", assets / L"repair/helpers.zip");
        context.emplace_back("installCheck", check.result);
        if (check.checked) context.emplace_back("installChecked", std::to_string(check.checked));
        if (!check.mismatches.empty()) {
            auto list = Join(check.mismatches, ",");
            if (check.mismatchCount > check.mismatches.size())
                list += ",+" + std::to_string(check.mismatchCount - check.mismatches.size()) + " more";
            context.emplace_back("installMismatches", list);
        }
    } catch (...) { context.emplace_back("installCheck", "error"); }
    std::lock_guard lock(g_mutex);
    g_cached = context;
    g_cachedAt = std::chrono::steady_clock::now();
    return context;
}

void InstallDiagnosticContextProviders() {
    app::SetDiagnosticContextProviders(DiagnosticContextAtError, DiagnosticContextBeforeSend);
}

}  // namespace rs::backend
