#include "backend/ZipArchive.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <limits>
#include <vector>

#include <windows.h>

#include "miniz.h"

namespace rs::backend {
namespace {

// Runs 7-Zip's CLI to extract a .7z into `destination`. Returns false with a
// message if 7-Zip is not installed or the extraction fails.
bool ExtractSevenZip(const std::filesystem::path& archive,
                     const std::filesystem::path& destination, std::string& error) {
    const wchar_t* candidates[] = {L"C:\\Program Files\\7-Zip\\7z.exe",
                                   L"C:\\Program Files (x86)\\7-Zip\\7z.exe"};
    std::filesystem::path exe;
    for (const wchar_t* candidate : candidates) {
        if (std::filesystem::is_regular_file(candidate)) { exe = candidate; break; }
    }
    if (exe.empty()) {
        error = "7-Zip is not installed. Install 7-Zip, or upload a .zip instead.";
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(destination, ec);
    // 7z x -y -bso0 -bsp0 -o<dest> <archive>
    std::wstring command = L"\"" + exe.wstring() + L"\" x -y -bso0 -bsp0 -o\"" +
                           destination.wstring() + L"\" \"" + archive.wstring() + L"\"";
    STARTUPINFOW si{}; si.cb = sizeof(si); si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> mutableCommand(command.begin(), command.end());
    mutableCommand.push_back(L'\0');
    if (!CreateProcessW(exe.c_str(), mutableCommand.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        error = "RocketSwap could not start 7-Zip to extract the .7z archive.";
        return false;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (code != 0) {
        error = "7-Zip could not extract the archive (it may be corrupt or password-protected).";
        return false;
    }
    return true;
}

constexpr std::size_t kMaximumArchiveBytes = 1024ull * 1024ull * 1024ull;
constexpr mz_uint64 kMaximumExtractedBytes = 4ull * 1024ull * 1024ull * 1024ull;
constexpr mz_uint kMaximumEntries = 10000;

bool ReadArchive(const std::filesystem::path& path, std::vector<unsigned char>& bytes,
                 std::string& error) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size == 0) {
        error = "The selected ZIP pack is empty or unavailable.";
        return false;
    }
    if (size > kMaximumArchiveBytes ||
        size > static_cast<std::uintmax_t>(std::numeric_limits<std::size_t>::max())) {
        error = "The selected ZIP pack is larger than RocketSwap's 1 GB safety limit.";
        return false;
    }
    bytes.resize(static_cast<std::size_t>(size));
    std::ifstream input(path, std::ios::binary);
    if (!input || !input.read(reinterpret_cast<char*>(bytes.data()),
                              static_cast<std::streamsize>(bytes.size()))) {
        error = "RocketSwap could not read the selected ZIP pack.";
        return false;
    }
    return true;
}

bool SafeRelativePath(std::string name, std::filesystem::path& relative) {
    std::replace(name.begin(), name.end(), '\\', '/');
    if (name.empty() || name.front() == '/' || name.find(':') != std::string::npos ||
        name.find('\0') != std::string::npos) {
        return false;
    }
    relative.clear();
    std::size_t offset = 0;
    while (offset <= name.size()) {
        const std::size_t slash = name.find('/', offset);
        const std::string part = name.substr(offset, slash == std::string::npos
                                                        ? std::string::npos
                                                        : slash - offset);
        if (part == "..") return false;
        if (!part.empty() && part != ".") relative /= std::filesystem::path(part);
        if (slash == std::string::npos) break;
        offset = slash + 1;
    }
    return !relative.empty() && !relative.is_absolute();
}

}  // namespace

bool ExtractZipSafely(const std::filesystem::path& archive,
                      const std::filesystem::path& destination,
                      std::string& error) {
    error.clear();
    std::vector<unsigned char> bytes;
    if (!ReadArchive(archive, bytes, error)) return false;

    mz_zip_archive zip{};
    if (!mz_zip_reader_init_mem(&zip, bytes.data(), bytes.size(), 0)) {
        error = "The selected file is not a valid ZIP pack.";
        return false;
    }

    bool success = true;
    mz_uint64 totalSize = 0;
    const mz_uint count = mz_zip_reader_get_num_files(&zip);
    if (count > kMaximumEntries) {
        error = "The ZIP pack contains too many files.";
        success = false;
    }

    for (mz_uint index = 0; success && index < count; ++index) {
        mz_zip_archive_file_stat stat{};
        if (!mz_zip_reader_file_stat(&zip, index, &stat)) {
            error = "RocketSwap could not inspect a file in the ZIP pack.";
            success = false;
            break;
        }
        std::filesystem::path relative;
        if (!SafeRelativePath(stat.m_filename ? stat.m_filename : "", relative)) {
            error = "RocketSwap blocked an unsafe path inside the ZIP pack.";
            success = false;
            break;
        }
        const std::filesystem::path output = destination / relative;
        std::error_code ec;
        if (stat.m_is_directory) {
            std::filesystem::create_directories(output, ec);
            if (ec) {
                error = "RocketSwap could not create a pack folder: " + ec.message();
                success = false;
            }
            continue;
        }
        if (stat.m_uncomp_size > kMaximumArchiveBytes ||
            totalSize > kMaximumExtractedBytes - stat.m_uncomp_size) {
            error = "The unpacked texture pack exceeds RocketSwap's safety limit.";
            success = false;
            break;
        }
        totalSize += stat.m_uncomp_size;
        std::filesystem::create_directories(output.parent_path(), ec);
        if (ec) {
            error = "RocketSwap could not create a pack folder: " + ec.message();
            success = false;
            break;
        }
        std::vector<unsigned char> content(static_cast<std::size_t>(stat.m_uncomp_size));
        if (!content.empty() &&
            !mz_zip_reader_extract_to_mem(&zip, index, content.data(), content.size(), 0)) {
            error = "RocketSwap could not unpack a file from the ZIP pack.";
            success = false;
            break;
        }
        std::ofstream file(output, std::ios::binary | std::ios::trunc);
        if (!file || (!content.empty() &&
                      !file.write(reinterpret_cast<const char*>(content.data()),
                                  static_cast<std::streamsize>(content.size())))) {
            error = "RocketSwap could not write an imported texture file.";
            success = false;
            break;
        }
    }
    mz_zip_reader_end(&zip);
    return success;
}

bool ExtractArchive(const std::filesystem::path& archive,
                    const std::filesystem::path& destination, std::string& error) {
    std::wstring extension = archive.extension().wstring();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](wchar_t ch) { return static_cast<wchar_t>(towlower(ch)); });
    if (extension == L".7z") {
        return ExtractSevenZip(archive, destination, error);
    }
    // .zip (and anything else we optimistically try as a zip)
    return ExtractZipSafely(archive, destination, error);
}

bool CreateZipFromDirectory(const std::filesystem::path& source,
                            const std::filesystem::path& archive, std::string& error) {
    error.clear();
    if (!std::filesystem::is_directory(source)) {
        error = "The extracted texture-pack folder is unavailable.";
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(archive.parent_path(), ec);
    mz_zip_archive zip{};
    const std::string destination = archive.string();
    if (!mz_zip_writer_init_file(&zip, destination.c_str(), 0)) {
        error = "RocketSwap could not create a normalized ZIP for this 7Z pack.";
        return false;
    }
    bool success = true;
    std::size_t count = 0;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(source, ec)) {
        if (ec || !entry.is_regular_file()) continue;
        if (++count > kMaximumEntries) { error = "The texture pack contains too many files."; success = false; break; }
        const auto size = entry.file_size(ec);
        if (ec || size > kMaximumArchiveBytes) { error = "A texture-pack file exceeds the safety limit."; success = false; break; }
        std::string relative = std::filesystem::relative(entry.path(), source, ec).generic_string();
        if (ec || relative.empty() || relative.find("..") != std::string::npos) {
            error = "RocketSwap blocked an unsafe archive path."; success = false; break;
        }
        if (!mz_zip_writer_add_file(&zip, relative.c_str(), entry.path().string().c_str(),
                                    nullptr, 0, MZ_BEST_COMPRESSION)) {
            error = "RocketSwap could not add a file to the normalized ZIP.";
            success = false; break;
        }
    }
    if (!mz_zip_writer_finalize_archive(&zip)) {
        if (success) error = "RocketSwap could not finalize the normalized ZIP.";
        success = false;
    }
    mz_zip_writer_end(&zip);
    if (!success) std::filesystem::remove(archive, ec);
    return success;
}

}  // namespace rs::backend
