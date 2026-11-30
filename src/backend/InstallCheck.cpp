#include "backend/InstallCheck.h"
#include "backend/RepairArchive.h"

#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <fstream>
#include <miniz.h>

namespace rs::backend {
namespace {
namespace fs = std::filesystem;
constexpr std::uintmax_t kMaximumCrcBytes = 64ull * 1024 * 1024;
}  // namespace

InstallCheck CheckInstalledHelpers(const fs::path& tools, const fs::path& archive) {
    InstallCheck check;
    FILE* file = nullptr;
    if (_wfopen_s(&file, archive.c_str(), L"rb") != 0 || !file) { check.result = "no_archive"; return check; }
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_cfile(&zip, file, 0, 0)) { fclose(file); check.result = "error"; return check; }
    struct Guard { mz_zip_archive* z; FILE* f; ~Guard() { mz_zip_reader_end(z); fclose(f); } } guard{&zip, file};
    const auto record = [&](const std::string& name, const char* why) {
        ++check.mismatchCount;
        if (check.mismatches.size() < 8) check.mismatches.push_back(name + "(" + why + ")");
    };
    for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip); ++i) {
        if (mz_zip_reader_is_file_a_directory(&zip, i)) continue;
        mz_zip_archive_file_stat stat{};
        if (!mz_zip_reader_file_stat(&zip, i, &stat)) { check.result = "error"; return check; }
        const std::string name = stat.m_filename;
        if (name == kRepairReleaseEntry) continue;  // Describes the archive; not an installed file.
        const auto relative = fs::u8path(name);
        if (relative.is_absolute() || relative.has_root_name() ||
            std::any_of(relative.begin(), relative.end(), [](const fs::path& part) { return part == L".."; })) {
            check.result = "error"; return check;
        }
        ++check.checked;
        const auto target = tools / relative;
        std::error_code ec;
        if (!fs::is_regular_file(target, ec)) { record(name, "missing"); continue; }
        const auto size = fs::file_size(target, ec);
        if (ec || size != stat.m_uncomp_size) { record(name, "size"); continue; }
        auto extension = relative.extension().wstring();
        std::transform(extension.begin(), extension.end(), extension.begin(), std::towlower);
        if (extension != L".exe" || size > kMaximumCrcBytes) continue;
        std::ifstream in(target, std::ios::binary);
        std::vector<char> buffer(1 << 16);
        mz_ulong crc = 0;
        while (in) {
            in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            crc = mz_crc32(crc, reinterpret_cast<const unsigned char*>(buffer.data()), static_cast<size_t>(in.gcount()));
        }
        if (!in.eof() || crc != stat.m_crc32) record(name, "crc");
    }
    check.result = check.mismatchCount ? "mismatch" : "ok";
    return check;
}

}  // namespace rs::backend
