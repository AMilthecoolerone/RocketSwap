#include "backend/RepairArchive.h"

#include <cctype>
#include <cstdio>
#include <miniz.h>
#include <nlohmann/json.hpp>

namespace rs::backend {
namespace {
// Version strings go into the report; keep only what a version can contain.
std::string Printable(std::string_view value) {
    std::string out;
    for (const char c : value.substr(0, 40))
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-') out += c;
    return out.empty() ? "none" : out;
}
}  // namespace

std::optional<std::string> RepairArchiveReleaseBlock(const std::filesystem::path& archive,
                                                     std::string_view expectedVersion,
                                                     std::string_view expectedBuildId) {
    if (expectedVersion.empty()) return std::nullopt;
    FILE* file = nullptr;
    _wfopen_s(&file, archive.c_str(), L"rb");
    if (!file) return std::nullopt;
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_cfile(&zip, file, 0, 0)) { fclose(file); return std::nullopt; }
    std::string version = "missing", buildId = "missing";
    const int index = mz_zip_reader_locate_file(&zip, kRepairReleaseEntry, nullptr, 0);
    mz_zip_archive_file_stat stat{};
    if (index >= 0 && mz_zip_reader_file_stat(&zip, static_cast<mz_uint>(index), &stat) && stat.m_uncomp_size <= 4096) {
        size_t size = 0;
        void* bytes = mz_zip_reader_extract_to_heap(&zip, static_cast<mz_uint>(index), &size, 0);
        version = buildId = "unreadable";
        if (bytes) {
            try {
                const auto json = nlohmann::json::parse(static_cast<const char*>(bytes), static_cast<const char*>(bytes) + size);
                if (json.value("schema", 0) == 1 && json.contains("version") && json["version"].is_string() &&
                    json.contains("buildId") && json["buildId"].is_string()) {
                    version = json["version"].get<std::string>();
                    buildId = json["buildId"].get<std::string>();
                }
            } catch (...) {}
            mz_free(bytes);
        }
    } else if (index >= 0) {
        version = buildId = "unreadable";
    }
    mz_zip_reader_end(&zip);
    fclose(file);
    if (version == expectedVersion && buildId == expectedBuildId) return std::nullopt;
    return "Repair stopped without changing any files: RocketSwap's recovery files are from a different version. "
           "Reinstall the complete RocketSwap update. [RS-S07]\nTechnical cause:\nstage=helper_repair_archive_release"
           " archive_version=" + Printable(version) + " archive_build=" + Printable(buildId) +
           " expected_version=" + Printable(expectedVersion) + " expected_build=" + Printable(expectedBuildId) +
           " files_changed=none";
}

}  // namespace rs::backend
