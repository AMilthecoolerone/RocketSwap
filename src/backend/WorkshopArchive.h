#pragma once

#include <algorithm>
#include <cstdio>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>
#include "miniz.h"

namespace rs::backend::workshop {

// The stage is private to this installation. Only package/cache files are
// extracted, with flattened, validated names; archive paths are never trusted.
inline bool UnpackWorkshop(const std::filesystem::path& archive,
                           const std::filesystem::path& stage,
                           std::filesystem::path& map,
                           std::vector<std::filesystem::path>& dependencies,
                           std::string& error, bool dependenciesOnly = false, bool* ownsStage = nullptr) {
    if(ownsStage) *ownsStage=false;
    error.clear(); map.clear(); dependencies.clear();
    auto lower = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        return s;
    };
    auto package = [](const std::filesystem::path& p) {
        std::error_code ec;
        if(std::filesystem::file_size(p,ec)<32 || ec) return false;
        std::ifstream in(p, std::ios::binary); unsigned char tag[4]{};
        in.read(reinterpret_cast<char*>(tag), 4);
        return in && tag[0] == 0xc1 && tag[1] == 0x83 && tag[2] == 0x2a && tag[3] == 0x9e;
    };
    std::error_code ec;
    if (!std::filesystem::create_directory(stage, ec) || ec) {
        error = "Could not create a fresh map staging folder."; return false;
    }
    if(ownsStage) *ownsStage=true;
    if (package(archive)) {
        if(dependenciesOnly) { error="The shared textures download must be an archive."; return false; }
        map = stage / L"map.udk";
        std::filesystem::copy_file(archive, map, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) { error = "Could not stage the downloaded map: " + ec.message(); return false; }
        return true;
    }
    FILE* file = _wfopen(archive.c_str(), L"rb");
    if (!file) { error = "The downloaded map could not be opened."; return false; }
    struct FileGuard { FILE* f; ~FileGuard() { fclose(f); } } guard{file};
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_cfile(&zip, file, 0, 0)) {
        error = "The download is not a ZIP or Unreal map file. The map host may have returned an error page.";
        return false;
    }
    struct ZipGuard { mz_zip_archive* z; ~ZipGuard() { mz_zip_reader_end(z); } } zg{&zip};
    struct Entry { mz_uint index; std::filesystem::path path; std::string extension; };
    std::vector<Entry> entries;
    std::map<std::string, bool> names;
    std::vector<size_t> maps, packages;
    mz_uint64 total = 0;
    const auto count = mz_zip_reader_get_num_files(&zip);
    if (count > 10000) { error = "This map archive contains too many entries."; return false; }
    for (mz_uint i = 0; i < count; ++i) {
        mz_zip_archive_file_stat stat{};
        if (!mz_zip_reader_file_stat(&zip, i, &stat)) { error = "The map archive directory is damaged."; return false; }
        if (stat.m_is_directory) continue;
        std::string name = stat.m_filename;
        std::replace(name.begin(), name.end(), '\\', '/');
        if (name.starts_with("__MACOSX/") || name.find("/._") != std::string::npos || name.starts_with("._")) continue;
        const auto relative = std::filesystem::u8path(name);
        const std::string ext = lower(relative.extension().string());
        if (ext != ".udk" && ext != ".upk" && ext != ".tfc") continue;
        if (name.empty() || name.front() == '/' || name.find(':') != std::string::npos ||
            std::any_of(relative.begin(), relative.end(), [](const auto& p) { return p == L".."; })) {
            error = "This map archive contains an invalid package path."; return false;
        }
        const auto basename = relative.filename();
        const auto filename=basename.string();
        if(filename.empty() || filename.back()=='.' || filename.back()==' ' ||
           filename.find_first_of("<>\"|?*")!=std::string::npos) {
            error="This archive contains an invalid package filename."; return false;
        }
        if (!names.emplace(lower(basename.string()), true).second) {
            error = "This archive contains conflicting packages with the same filename."; return false;
        }
        total += stat.m_uncomp_size;
        if (!stat.m_uncomp_size || stat.m_uncomp_size > 1024ull*1024*1024 || total > 4ull*1024*1024*1024) {
            error = "The map archive contains an empty or oversized package."; return false;
        }
        if (ext == ".udk") maps.push_back(entries.size());
        if (ext == ".upk") packages.push_back(entries.size());
        entries.push_back({i, stage / basename, ext});
    }
    for (size_t i = 0; i < entries.size(); ++i) {
        const auto& entry = entries[i];
        FILE* out = _wfopen(entry.path.c_str(), L"wb");
        if (!out) { error = "Could not create an extracted map package."; return false; }
        const bool extracted = mz_zip_reader_extract_to_cfile(&zip, entry.index, out, 0) != 0;
        const int closed = fclose(out);
        if (!extracted || closed != 0) { error = "The map archive is damaged or could not be fully extracted."; return false; }
        if (entry.extension != ".tfc" && !package(entry.path)) {
            error = "The archive contains an invalid Unreal package: " + entry.path.filename().string(); return false;
        }
    }
    if (dependenciesOnly) {
        for (const auto& entry : entries) dependencies.push_back(entry.path);
        if (dependencies.empty()) { error = "The shared texture archive contains no packages."; return false; }
        return true;
    }
    if (maps.empty()) {
        // UE3's PKG_ContainsMap flag distinguishes a .upk arena from its textures.
        for (const auto i : packages) {
            std::ifstream in(entries[i].path, std::ios::binary);
            auto u32 = [&]() { unsigned char b[4]{}; in.read(reinterpret_cast<char*>(b),4);
                return unsigned(b[0]) | unsigned(b[1])<<8 | unsigned(b[2])<<16 | unsigned(b[3])<<24; };
            in.seekg(12);
            const auto folderLength = static_cast<int32_t>(u32());
            const int64_t bytes = folderLength < 0 ? -int64_t(folderLength)*2 : int64_t(folderLength);
            if (bytes > 1024*1024) continue;
            in.seekg(bytes, std::ios::cur);
            const auto flags = u32();
            if (in && (flags & 0x00020000u)) maps.push_back(i);
        }
        if (maps.empty() && packages.size() == 1) maps = packages;
    }
    if (maps.empty()) { error = "The archive contains no playable map; it may be an asset or texture pack."; return false; }
    if (maps.size() != 1) {
        error = "This archive contains multiple maps. Use a single-map download so RocketSwap can select the correct arena.";
        return false;
    }
    map = entries[maps.front()].path;
    for (size_t i=0;i<entries.size();++i) if(i!=maps.front()) dependencies.push_back(entries[i].path);
    return true;
}
} // namespace rs::backend::workshop
