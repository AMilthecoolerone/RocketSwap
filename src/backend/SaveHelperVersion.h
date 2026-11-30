#pragma once
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

// SHA-256 of assets/tools/save-data/RocketSwap.SaveDataBridge.exe in this
// build, set by CMake. The release pipeline ships that file unchanged (only
// RocketSwap.exe is signed; only managed DLLs are protected), so an installed
// helper with another hash came from a different release (RS-S05, report 13).
#ifndef ROCKETSWAP_EXPECTED_SAVE_BRIDGE_SHA256
#define ROCKETSWAP_EXPECTED_SAVE_BRIDGE_SHA256 ""
#endif

namespace rs::backend {

inline constexpr std::string_view ExpectedSaveBridgeSha256 = ROCKETSWAP_EXPECTED_SAVE_BRIDGE_SHA256;

inline bool IsSha256Hex(std::string_view value) {
    if (value.size() != 64) return false;
    for (const char c : value)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}

// A helper is mismatched only when this build knows the expected fingerprint.
inline bool SaveHelperMismatch(std::string_view installed, std::string_view expected) {
    return IsSha256Hex(expected) && installed != expected;
}

inline std::string SaveHelperVersionEvidence(std::string_view installed, std::string_view expected) {
    std::string evidence = "installed_save_bridge_sha256_prefix=";
    evidence += IsSha256Hex(installed) ? std::string(installed.substr(0, 12)) : std::string("unreadable");
    evidence += " expected_save_bridge_sha256_prefix=";
    evidence += IsSha256Hex(expected) ? std::string(expected.substr(0, 12)) : std::string("unset");
    evidence += " save_bridge_matches_release=";
    evidence += !IsSha256Hex(expected) ? "unknown" : installed == expected ? "yes" : "no";
    return evidence;
}

// Save-changing operations stop before running a helper from another release.
inline std::string SaveHelperMismatchFailure(std::string_view installed, std::string_view expected) {
    return "RocketSwap's save helper is from a different version, so your save was not changed. "
           "Use Settings > Repair, then retry; reinstall the complete update if it repeats. [RS-S07]"
           "\nTechnical cause:\nstage=save_helper_version " + SaveHelperVersionEvidence(installed, expected);
}

// SHA-256 of the installed helper (empty when unreadable). Cached until the
// file's size or write time changes.
std::string InstalledSaveHelperSha256(const std::filesystem::path& helper);

// A failure message when the installed helper does not match this build.
std::optional<std::string> SaveHelperVersionBlock(const std::filesystem::path& helper);

// Path of the save helper inside assets/repair/helpers.zip.
inline constexpr char kArchivedSaveHelper[] = "save-data/RocketSwap.SaveDataBridge.exe";

// Checked by Repair before it replaces any file: a failure message when the
// recovery archive's save helper does not match this build (an archive left
// over from another release would otherwise overwrite a correct helper).
// None when the archive has no save helper or the build has no expectation.
std::optional<std::string> ArchiveSaveHelperVersionBlock(const std::filesystem::path& archive);

}  // namespace rs::backend
