#include "app/PrivateBuildArchive.h"
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <fstream>
#include <regex>
#include <set>
#include <vector>
#include "miniz.h"

namespace rs::app {
bool PrivateBuildIdValid(const std::string& id) {
    static const std::regex pattern(R"(^[0-9]{1,5}\.[0-9]{1,5}\.[0-9]{1,5}-[a-z0-9][a-z0-9.-]{0,47}$)");
    return std::regex_match(id, pattern);
}
bool PrivateBuildHashValid(const std::string& hash) {
    return hash.size() == 64 && hash.find_first_not_of("0123456789abcdef") == std::string::npos;
}
bool PrivateBuildPathSafe(const std::filesystem::path& path) {
    // Validate every existing ancestor, including LocalAppData. Never follow junctions.
    std::filesystem::path current;
    for (const auto& part : path) {
        current /= part;
        const DWORD attributes = GetFileAttributesW(current.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    }
    return path.is_absolute();
}
std::string PrivateBuildFileHash(const std::filesystem::path& file) {
    BCRYPT_ALG_HANDLE algorithm{};
    BCRYPT_HASH_HANDLE hash{};
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return {};
    std::string result;
    if (BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0) {
        std::ifstream input(file, std::ios::binary);
        std::array<char, 128 * 1024> buffer{};
        bool ok = input.is_open();
        while (ok && input) {
            input.read(buffer.data(), buffer.size());
            const auto count = input.gcount();
            if (count && BCryptHashData(hash, reinterpret_cast<PUCHAR>(buffer.data()), static_cast<ULONG>(count), 0) < 0) ok = false;
        }
        std::array<UCHAR, 32> digest{};
        if (ok && input.eof() && BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0) {
            constexpr char hex[] = "0123456789abcdef";
            for (auto byte : digest) { result += hex[byte >> 4]; result += hex[byte & 15]; }
        }
        BCryptDestroyHash(hash);
    }
    BCryptCloseAlgorithmProvider(algorithm, 0);
    return result;
}
namespace {
bool ArchivePath(std::string name, std::filesystem::path& relative) {
    std::replace(name.begin(), name.end(), '\\', '/');
    if (name.empty() || name.size() > 220 || name.front() == '/') return false;
    if (name.back() == '/') name.pop_back();
    relative.clear();
    size_t start = 0;
    while (start < name.size()) {
        const auto slash = name.find('/', start);
        const std::string part = name.substr(start, slash == std::string::npos ? slash : slash - start);
        if (part.empty() || part == "." || part == ".." || part.back() == '.' || part.back() == ' ' ||
            part.find_first_of(":<>\"|?*") != std::string::npos ||
            std::any_of(part.begin(), part.end(), [](unsigned char c) { return c < 32; })) return false;
        std::string stem = part.substr(0, part.find('.'));
        std::transform(stem.begin(), stem.end(), stem.begin(), [](unsigned char c) { return static_cast<char>(toupper(c)); });
        if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" ||
            (stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) && stem[3] >= '0' && stem[3] <= '9')) return false;
        // Release packages use UTF-8 paths; invalid encodings throw and reject the package.
        relative /= std::filesystem::u8path(part);
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    return !relative.empty() && !relative.is_absolute();
}
struct Output { std::ofstream file; std::uint64_t written = 0, limit = 0; };
size_t Write(void* opaque, mz_uint64 offset, const void* data, size_t count) {
    auto& output = *static_cast<Output*>(opaque);
    if (offset != output.written || count > output.limit - output.written) return 0;
    output.file.write(static_cast<const char*>(data), static_cast<std::streamsize>(count));
    if (!output.file) return 0;
    output.written += count;
    return count;
}
}
bool ExtractPrivateBuild(const std::filesystem::path& archive, const std::filesystem::path& destination, std::string& error) {
    error.clear();
    mz_zip_archive zip{};
    FILE* file = nullptr;
    bool opened = false;
    try {
        if (!PrivateBuildPathSafe(destination) || !std::filesystem::is_empty(destination)) throw std::runtime_error("Private build staging folder must be empty and contain no links.");
        if (_wfopen_s(&file, archive.c_str(), L"rb") || !file) throw std::runtime_error("Could not read the private ZIP.");
        opened = mz_zip_reader_init_cfile(&zip, file, 0, 0) != 0;
        if (!opened) throw std::runtime_error("Invalid private build ZIP.");
        const auto count = mz_zip_reader_get_num_files(&zip);
        if (count == 0 || count > 50000) throw std::runtime_error("The test ZIP contains too many files.");
        std::vector<std::filesystem::path> paths;
        std::set<std::wstring> unique;
        std::uint64_t total = 0;
        for (mz_uint i = 0; i < count; ++i) {
            mz_zip_archive_file_stat stat{};
            if (!mz_zip_reader_file_stat(&zip, i, &stat) || stat.m_is_encrypted || !stat.m_is_supported ||
                ((stat.m_external_attr >> 16) & 0170000) == 0120000) throw std::runtime_error("Unsupported or linked entry in test ZIP.");
            std::filesystem::path path;
            if (!ArchivePath(stat.m_filename, path)) throw std::runtime_error("Unsafe path in private build ZIP.");
            auto key = path.wstring();
            std::transform(key.begin(), key.end(), key.begin(), towlower);
            if (!unique.insert(key).second) throw std::runtime_error("Duplicate path in private build ZIP.");
            paths.push_back(path);
            if (stat.m_uncomp_size > 4ull * 1024 * 1024 * 1024 || total > 16ull * 1024 * 1024 * 1024 - stat.m_uncomp_size)
                throw std::runtime_error("Private build exceeds the extraction size limit.");
            total += stat.m_uncomp_size;
        }
        if (std::filesystem::space(destination).available < total + 128 * 1024 * 1024)
            throw std::runtime_error("Not enough disk space to unpack the private build.");
        for (mz_uint i = 0; i < count; ++i) {
            mz_zip_archive_file_stat stat{};
            mz_zip_reader_file_stat(&zip, i, &stat);
            const auto outputPath = destination / paths[i];
            if (!PrivateBuildPathSafe(outputPath)) throw std::runtime_error("A link appeared in the private build folder.");
            if (stat.m_is_directory) { std::filesystem::create_directories(outputPath); continue; }
            std::filesystem::create_directories(outputPath.parent_path());
            Output output{std::ofstream(outputPath, std::ios::binary), 0, stat.m_uncomp_size};
            if (!output.file || !mz_zip_reader_extract_to_callback(&zip, i, Write, &output, 0) || output.written != stat.m_uncomp_size)
                throw std::runtime_error("Could not unpack a private build file.");
        }
    } catch (const std::exception& exception) { error = exception.what(); }
    if (opened) mz_zip_reader_end(&zip);
    if (file) fclose(file);
    return error.empty();
}
} // namespace rs::app
