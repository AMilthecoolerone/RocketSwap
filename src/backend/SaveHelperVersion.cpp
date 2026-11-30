#include "backend/SaveHelperVersion.h"

#include <windows.h>
#include <bcrypt.h>
#include <miniz.h>
#include <cstdio>
#include <mutex>
#include <system_error>
#include <vector>

#include "app/PrivateBuildArchive.h"

namespace rs::backend {
namespace {
std::string Sha256Hex(const void* data, size_t size) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    unsigned char digest[32]{};
    bool ok = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0 &&
              BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0 &&
              BCryptHashData(hash, static_cast<PUCHAR>(const_cast<void*>(data)), static_cast<ULONG>(size), 0) >= 0 &&
              BCryptFinishHash(hash, digest, sizeof(digest), 0) >= 0;
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    if (!ok) return {};
    static constexpr char hex[] = "0123456789abcdef";
    std::string text;
    for (const unsigned char byte : digest) { text += hex[byte >> 4]; text += hex[byte & 15]; }
    return text;
}

std::string ArchiveVersionFailure(std::string_view archived, std::string_view expected) {
    std::string evidence = "stage=helper_repair_archive_version archive_save_bridge_sha256_prefix=";
    evidence += IsSha256Hex(archived) ? std::string(archived.substr(0, 12)) : std::string("unreadable");
    evidence += " expected_save_bridge_sha256_prefix=" + std::string(expected.substr(0, 12)) +
                " save_bridge_matches_release=no files_changed=none";
    return "Repair stopped without changing any files: RocketSwap's recovery files are from a different version. "
           "Reinstall the complete RocketSwap update. [RS-S07]\nTechnical cause:\n" + evidence;
}
}  // namespace

std::optional<std::string> ArchiveSaveHelperVersionBlock(const std::filesystem::path& archive) {
    if (!IsSha256Hex(ExpectedSaveBridgeSha256)) return std::nullopt;
    FILE* file = nullptr;
    _wfopen_s(&file, archive.c_str(), L"rb");
    if (!file) return std::nullopt;  // Repair reports a missing archive itself.
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_cfile(&zip, file, 0, 0)) { fclose(file); return std::nullopt; }  // Reported as damaged by Repair.
    std::optional<std::string> result;
    const int index = mz_zip_reader_locate_file(&zip, kArchivedSaveHelper, nullptr, 0);
    if (index >= 0) {
        size_t size = 0;
        void* bytes = mz_zip_reader_extract_to_heap(&zip, static_cast<mz_uint>(index), &size, 0);
        const std::string archived = bytes ? Sha256Hex(bytes, size) : std::string{};
        if (bytes) mz_free(bytes);
        if (SaveHelperMismatch(archived, ExpectedSaveBridgeSha256))
            result = ArchiveVersionFailure(archived, ExpectedSaveBridgeSha256);
    }
    mz_zip_reader_end(&zip);
    fclose(file);
    return result;
}

std::string InstalledSaveHelperSha256(const std::filesystem::path& helper) {
    static std::mutex lock;
    static std::filesystem::path cachedPath;
    static std::uintmax_t cachedSize = 0;
    static std::filesystem::file_time_type cachedTime{};
    static std::string cachedHash;
    std::error_code error;
    const auto size = std::filesystem::file_size(helper, error);
    if (error) return {};
    const auto time = std::filesystem::last_write_time(helper, error);
    if (error) return {};
    std::scoped_lock guard(lock);
    if (cachedPath == helper && cachedSize == size && cachedTime == time && !cachedHash.empty()) return cachedHash;
    std::string hash;
    try { hash = app::PrivateBuildFileHash(helper); } catch (...) { hash.clear(); }
    cachedPath = helper; cachedSize = size; cachedTime = time; cachedHash = hash;
    return hash;
}

std::optional<std::string> SaveHelperVersionBlock(const std::filesystem::path& helper) {
    if (!IsSha256Hex(ExpectedSaveBridgeSha256)) return std::nullopt;
    const auto installed = InstalledSaveHelperSha256(helper);
    if (!SaveHelperMismatch(installed, ExpectedSaveBridgeSha256)) return std::nullopt;
    return SaveHelperMismatchFailure(installed, ExpectedSaveBridgeSha256);
}

}  // namespace rs::backend
