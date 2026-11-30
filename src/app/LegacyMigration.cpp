#include "app/LegacyMigration.h"

#include <windows.h>
#include <ncrypt.h>

#include <algorithm>
#include <array>
#include <cwctype>
#include <string>

namespace rs::app { namespace {

std::wstring Lower(std::wstring value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return value;
}

bool HasLegacyMarker(const std::filesystem::path& root) {
    constexpr std::array<const wchar_t*, 3> markers = {
        L"Rocket Swap.dll",
        L"Rocket Swap.deps.json",
        L"Rocket Swap.runtimeconfig.json",
    };
    std::error_code ec;
    for (const wchar_t* marker : markers) {
        if (std::filesystem::is_regular_file(root / marker, ec)) return true;
        ec.clear();
    }
    return false;
}

bool IsLegacyRootFile(const std::filesystem::path& file) {
    const std::wstring name = Lower(file.filename().wstring());
    // This is the native 2.x compatibility launcher. The 1.5.5 updater and
    // existing desktop shortcuts intentionally continue to use this name.
    if (name == L"rocket swap.exe") return false;
    if (name.starts_with(L"rocket swap.")) return true;
    return file.has_extension() && Lower(file.extension().wstring()) == L".dll";
}

bool RemoveLegacyDirectory(const std::filesystem::path& directory, std::error_code& ec) {
    const DWORD attributes = GetFileAttributesW(directory.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        return std::filesystem::remove(directory, ec);
    }
    return std::filesystem::remove_all(directory, ec) > 0;
}

}  // namespace

LegacyCleanupResult CleanupLegacyCSharpInstall(const std::filesystem::path& installDirectory) {
    LegacyCleanupResult result;
    std::error_code ec;
    if (!std::filesystem::is_directory(installDirectory, ec) || !HasLegacyMarker(installDirectory))
        return result;
    result.detected = true;

    for (std::filesystem::directory_iterator entry(installDirectory, ec), end;
         !ec && entry != end; entry.increment(ec)) {
        std::error_code typeError;
        if (!entry->is_regular_file(typeError) || !IsLegacyRootFile(entry->path())) continue;
        std::error_code removeError;
        if (std::filesystem::remove(entry->path(), removeError)) ++result.filesRemoved;
        else ++result.failures;
    }
    if (ec) ++result.failures;

    // These are shipped 1.x runtime/dependency folders. User-owned state such
    // as Auth, Backups, Config, Tracker, mods, cache, *Configs, and *Work is not
    // included here and therefore survives the migration.
    constexpr std::array<const wchar_t*, 7> legacyDirectories = {
        L"Backend",
        L"BackendCompiled",
        L"Licenses",
        L"Resources",
        L"runtimes",
        L"Swapper",
        L"Tools",
    };
    for (const wchar_t* name : legacyDirectories) {
        const std::filesystem::path path = installDirectory / name;
        ec.clear();
        if (!std::filesystem::exists(path, ec)) continue;
        ec.clear();
        if (RemoveLegacyDirectory(path, ec) && !ec) ++result.directoriesRemoved;
        else ++result.failures;
    }
    return result;
}

std::size_t RemoveRetiredSignIn() {
    std::size_t removed = 0;
    wchar_t local[MAX_PATH]{};
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    if (length > 0 && length < MAX_PATH) {
        for (const wchar_t* app : {L"RocketSwapRS", L"RocketSwapQALauncher"}) {
            const auto folder = std::filesystem::path(local) / app / L"Auth";
            std::error_code ec;
            if (!std::filesystem::is_directory(folder, ec)) continue;
            const auto count = std::filesystem::remove_all(folder, ec);
            if (!ec && count != static_cast<std::uintmax_t>(-1)) removed += static_cast<std::size_t>(count);
        }
    }
    // The device-binding key was created in the TPM when available, otherwise
    // in the software key store. NCryptDeleteKey also frees the handle.
    for (const wchar_t* providerName : {MS_PLATFORM_CRYPTO_PROVIDER, MS_KEY_STORAGE_PROVIDER}) {
        NCRYPT_PROV_HANDLE provider{};
        if (NCryptOpenStorageProvider(&provider, providerName, 0) != ERROR_SUCCESS) continue;
        NCRYPT_KEY_HANDLE key{};
        if (NCryptOpenKey(provider, &key, L"RocketSwap.DeviceBinding.P256.v1", 0, NCRYPT_SILENT_FLAG) == ERROR_SUCCESS) {
            if (NCryptDeleteKey(key, NCRYPT_SILENT_FLAG) == ERROR_SUCCESS) ++removed;
            else NCryptFreeObject(key);
        }
        NCryptFreeObject(provider);
    }
    return removed;
}

}  // namespace rs::app
