#include "backend/WorkshopNative.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include <windows.h>
#include <tlhelp32.h>
#include <winhttp.h>

#include "miniz.h"
#include "backend/WorkshopArchive.h"
#include "backend/WorkshopSlots.h"
#include "update/UpdateSignature.h"

namespace rs::backend::workshop {
namespace {

constexpr std::size_t kMaximumDownloadBytes = 1024ull * 1024ull * 1024ull;
std::mutex mapInstallMutex;

std::string Lower(std::string value);

struct StandardArena {
    const char* label;
    const char* file;
};

// Standard Soccar persistent maps. Donors with extra required packages or
// incompatible replicated actors are excluded from discovery below.
constexpr StandardArena kStandardArenas[] = {
    {"AquaDome", "Underwater_P.upk"}, {"AquaDome (Salty Shallows)", "Underwater_GRS_P.upk"},
    {"Beckwith Park", "Park_P.upk"}, {"Beckwith Park (Midnight)", "Park_Night_P.upk"},
    {"Beckwith Park (Stormy)", "Park_Rainy_P.upk"}, {"Champions Field", "CS_P.upk"},
    {"Champions Field (Day)", "CS_Day_P.upk"}, {"DFH Stadium", "Stadium_P.upk"},
    {"DFH Stadium (Day)", "Stadium_Day_P.upk"}, {"DFH Stadium (Stormy)", "Stadium_Foggy_P.upk"},
    {"DFH Stadium (10th Anniversary)", "Stadium_10a_P.upk"}, {"Estadio Vida", "Paname_Dusk_P.upk"},
    {"Farmstead", "Farm_P.upk"}, {"Farmstead (Pitched)", "Farm_GRS_P.upk"},
    {"Forbidden Temple", "CHN_Stadium_P.upk"}, {"Forbidden Temple (Day)", "CHN_Stadium_Day_P.upk"},
    {"Futura Garden", "FF_Dusk_P.upk"}, {"Mannfield", "EuroStadium_P.upk"},
    {"Mannfield (Dusk)", "EuroStadium_Dusk_P.upk"}, {"Mannfield (Night)", "EuroStadium_Night_P.upk"},
    {"Mannfield (Stormy)", "EuroStadium_Rainy_P.upk"}, {"Neo Tokyo", "NeoTokyo_Standard_P.upk"},
    {"Sovereign Heights", "Street_P.upk"}, {"Starbase ARC", "ARC_Standard_P.upk"},
    {"The Block", "Mall_Day_P.upk"}, {"Urban Central", "TrainStation_P.upk"},
    {"Urban Central (Dawn)", "TrainStation_Dawn_P.upk"}, {"Urban Central (Night)", "TrainStation_Night_P.upk"},
    {"Utopia Coliseum", "UtopiaStadium_P.upk"}, {"Utopia Coliseum (Dusk)", "UtopiaStadium_Dusk_P.upk"},
    {"Utopia Coliseum (Gilded)", "UtopiaStadium_Lux_P.upk"}, {"Urban Central (Dawn variant)", "UF_Day_P.upk"},
    {"Urban Central (Night variant)", "UF_Night_P.upk"}, {"Wasteland", "Wasteland_S_P.upk"},
    {"Wasteland (Pitched)", "Wasteland_GRS_P.upk"}, {"Deadeye Canyon", "Outlaw_P.upk"},
    {"Deadeye Canyon (Oasis)", "Outlaw_Oasis_P.upk"}, {"Salty Shores", "Beach_P.upk"},
    {"Salty Shores (Night)", "Beach_Night_GRS_P.upk"},
};

struct PackageIdentity {
    std::uint16_t fileVersion = 0;
    std::uint16_t licenseeVersion = 0;
    std::array<std::uint32_t, 4> guid{};
    std::uint64_t guidOffset = 0;
};

std::uint16_t ReadU16(std::istream& input) {
    std::array<unsigned char, 2> b{};
    input.read(reinterpret_cast<char*>(b.data()), b.size());
    return static_cast<std::uint16_t>(b[0] | (b[1] << 8));
}

std::uint32_t ReadU32(std::istream& input) {
    std::array<unsigned char, 4> b{};
    input.read(reinterpret_cast<char*>(b.data()), b.size());
    return static_cast<std::uint32_t>(b[0]) |
           (static_cast<std::uint32_t>(b[1]) << 8) |
           (static_cast<std::uint32_t>(b[2]) << 16) |
           (static_cast<std::uint32_t>(b[3]) << 24);
}

bool ReadPackageIdentity(const std::filesystem::path& path, PackageIdentity& identity,
                         std::string& error) {
    std::ifstream input(path, std::ios::binary);
    if (!input || ReadU32(input) != 0x9E2A83C1u) {
        error = "An arena package has an invalid Unreal package header: " + path.filename().string();
        return false;
    }
    identity.fileVersion = ReadU16(input);
    identity.licenseeVersion = ReadU16(input);
    (void)ReadU32(input);  // TotalHeaderSize
    const auto folderLength = static_cast<std::int32_t>(ReadU32(input));
    const std::uint64_t folderBytes = folderLength >= 0
        ? static_cast<std::uint64_t>(folderLength)
        : static_cast<std::uint64_t>(-static_cast<std::int64_t>(folderLength)) * 2ull;
    if (folderBytes > 1024ull * 1024ull) {
        error = "An arena package has an invalid folder-name field: " + path.filename().string();
        return false;
    }
    input.seekg(static_cast<std::streamoff>(folderBytes), std::ios::cur);
    // PackageFlags, then eleven 32-bit summary fields through ThumbnailTableOffset.
    for (int i = 0; i < 12; ++i) (void)ReadU32(input);
    if (!input) {
        error = "RocketSwap could not read the arena package identity: " + path.filename().string();
        return false;
    }
    identity.guidOffset = static_cast<std::uint64_t>(input.tellg());
    for (auto& part : identity.guid) part = ReadU32(input);
    if (!input) {
        error = "RocketSwap could not read the arena GUID: " + path.filename().string();
        return false;
    }
    return true;
}

bool SameIdentity(const PackageIdentity& a, const PackageIdentity& b) {
    return a.fileVersion == b.fileVersion && a.licenseeVersion == b.licenseeVersion &&
           a.guid == b.guid;
}

bool SameGuid(const PackageIdentity& a, const PackageIdentity& b) {
    return a.guid == b.guid;
}

bool FilesEqual(const std::filesystem::path& a, const std::filesystem::path& b) {
    std::error_code ec;
    if (std::filesystem::file_size(a, ec) != std::filesystem::file_size(b, ec) || ec) return false;
    std::ifstream left(a, std::ios::binary);
    std::ifstream right(b, std::ios::binary);
    if (!left || !right) return false;
    std::array<char, 64 * 1024> leftBytes{};
    std::array<char, 64 * 1024> rightBytes{};
    while (left && right) {
        left.read(leftBytes.data(), leftBytes.size());
        right.read(rightBytes.data(), rightBytes.size());
        const auto count = left.gcount();
        if (count != right.gcount() ||
            !std::equal(leftBytes.begin(), leftBytes.begin() + count, rightBytes.begin())) return false;
    }
    return left.eof() && right.eof();
}

// Generated aliases are byte-for-byte copies of the donor except for the
// sixteen-byte package GUID. This lets restore distinguish our own alias from
// a genuinely updated game package without relying on the donor's serialization
// version, which is intentionally preserved by PatchGuid().
bool AliasPayloadMatches(const std::filesystem::path& live,
                         const PackageIdentity& liveIdentity,
                         const std::filesystem::path& donor,
                         const PackageIdentity& donorIdentity) {
    std::error_code ec;
    const auto liveSize = std::filesystem::file_size(live, ec);
    if (ec || liveSize != std::filesystem::file_size(donor, ec) || ec) return false;
    if (liveIdentity.guidOffset != donorIdentity.guidOffset ||
        liveIdentity.guidOffset + 16 > liveSize) return false;

    std::ifstream left(live, std::ios::binary);
    std::ifstream right(donor, std::ios::binary);
    if (!left || !right) return false;
    std::array<char, 64 * 1024> leftBytes{};
    std::array<char, 64 * 1024> rightBytes{};
    std::uint64_t position = 0;
    while (left && right) {
        left.read(leftBytes.data(), leftBytes.size());
        right.read(rightBytes.data(), rightBytes.size());
        const auto count = left.gcount();
        if (count != right.gcount()) return false;
        for (std::streamsize i = 0; i < count; ++i, ++position) {
            if (position >= liveIdentity.guidOffset && position < liveIdentity.guidOffset + 16) continue;
            if (leftBytes[static_cast<std::size_t>(i)] != rightBytes[static_cast<std::size_t>(i)]) return false;
        }
    }
    return left.eof() && right.eof();
}

std::filesystem::path FindInsensitive(const std::filesystem::path& folder,
                                      const std::string& file) {
    std::error_code ec;
    const std::string wanted = Lower(file);
    for (const auto& entry : std::filesystem::directory_iterator(folder, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        if (Lower(entry.path().filename().string()) == wanted) return entry.path();
    }
    return {};
}

std::filesystem::path AliasBackupFolder(const std::filesystem::path& cooked) {
    (void)cooked;
    wchar_t localAppData[MAX_PATH]{};
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return {};
    return std::filesystem::path(localAppData) / L"RocketSwapRS" / L"ArenaAliasBackups";
}

std::filesystem::path LegacyAliasBackupFolder(const std::filesystem::path& cooked) {
    return cooked / L"RocketSwap_ArenaAlias_Backups";
}

std::filesystem::path MenuBackgroundBackupFolder() {
    wchar_t localAppData[MAX_PATH]{};
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return {};
    return std::filesystem::path(localAppData) / L"RocketSwapRS" / L"MenuBackgroundBackup";
}

bool MigrateLegacyAliasBackups(const std::filesystem::path& cooked, std::string& error) {
    const auto legacy = LegacyAliasBackupFolder(cooked);
    const auto current = AliasBackupFolder(cooked);
    std::error_code ec;
    if (!std::filesystem::is_directory(legacy, ec)) {
        if (ec == std::errc::no_such_file_or_directory) ec.clear();
        if (ec) {
            error = "RocketSwap could not inspect the old arena backup folder.";
            return false;
        }
        return true;
    }
    if (current.empty()) {
        error = "Windows did not provide a safe local backup folder.";
        return false;
    }
    std::filesystem::create_directories(current, ec);
    if (ec) {
        error = "RocketSwap could not create the safe arena backup folder: " + ec.message();
        return false;
    }
    for (const auto& entry : std::filesystem::directory_iterator(legacy, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        std::filesystem::copy_file(entry.path(), current / entry.path().filename(),
            std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) break;
    }
    if (ec) {
        error = "RocketSwap could not migrate an arena backup: " + ec.message();
        return false;
    }
    std::filesystem::remove_all(legacy, ec);
    if (ec) {
        error = "Backups were copied safely, but the duplicate package folder could not be removed: " +
                ec.message();
        return false;
    }
    return true;
}

bool PatchGuid(const std::filesystem::path& file, const PackageIdentity& donor,
               const PackageIdentity& source, std::string& error) {
    std::fstream stream(file, std::ios::binary | std::ios::in | std::ios::out);
    if (!stream) {
        error = "RocketSwap could not open a generated arena alias.";
        return false;
    }
    // Preserve the donor's serialization versions; changing those can make a
    // valid background unreadable. Only the target package GUID is its alias identity.
    stream.seekp(static_cast<std::streamoff>(donor.guidOffset));
    for (std::uint32_t part : source.guid) {
        const char bytes[4] = {
            static_cast<char>(part & 0xFF), static_cast<char>((part >> 8) & 0xFF),
            static_cast<char>((part >> 16) & 0xFF), static_cast<char>((part >> 24) & 0xFF)};
        stream.write(bytes, sizeof(bytes));
    }
    stream.flush();
    if (!stream) {
        error = "RocketSwap could not write the generated arena identity.";
        return false;
    }
    return true;
}

std::string Lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

bool EndsWithInsensitive(const std::string& value, std::string_view suffix) {
    if (value.size() < suffix.size()) return false;
    return Lower(value.substr(value.size() - suffix.size())) == Lower(std::string(suffix));
}

bool IsValidMapId(const std::string& value) {
    return !value.empty() &&
           std::all_of(value.begin(), value.end(), [](unsigned char c) { return std::isdigit(c); });
}

bool IsValidArenaName(const std::string& value) {
    if (value.size() < 10 || value.find_first_of("/\\") != std::string::npos) return false;
    const std::string lower = Lower(value);
    return lower.starts_with("labs_") && lower.ends_with(".upk");
}

bool IsAllowedHost(std::wstring host) {
    std::transform(host.begin(), host.end(), host.begin(), towlower);
    constexpr std::wstring_view root = L"bakkesplugins.com";
    return host == root ||
           (host.size() > root.size() && host.ends_with(root) &&
            host[host.size() - root.size() - 1] == L'.');
}

std::string WindowsError(const char* action) {
    return std::string(action) + " (Windows error " + std::to_string(GetLastError()) + ").";
}

bool RocketLeagueRunning() {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W entry{sizeof(entry)};
    bool running = false;
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (_wcsicmp(entry.szExeFile, L"RocketLeague.exe") == 0) {
                running = true;
                break;
            }
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return running;
}

struct InternetHandle {
    HINTERNET value = nullptr;
    ~InternetHandle() { if (value) WinHttpCloseHandle(value); }
    InternetHandle() = default;
    InternetHandle(const InternetHandle&) = delete;
    InternetHandle& operator=(const InternetHandle&) = delete;
};

// Fetches `url` via the system curl.exe (browser-like TLS/HTTP stack), capturing
// the raw response into `bytes`. BakkesPlugins is behind Cloudflare, which serves
// WinHTTP's non-browser fingerprint a bot-challenge page instead of the real map
// page (so the cdn.bakkesplugins.com/uploads/*.zip link is missing). curl passes
// the challenge, mirroring the tracker.gg workaround. Binary-safe.
bool CurlFetch(const std::wstring& url, std::vector<unsigned char>& bytes, std::string& error) {
    wchar_t systemDir[MAX_PATH]{};
    if (GetSystemDirectoryW(systemDir, MAX_PATH) == 0) {
        error = "The Windows system directory could not be located.";
        return false;
    }
    const std::filesystem::path curl = std::filesystem::path(systemDir) / L"curl.exe";
    std::error_code ec;
    if (!std::filesystem::is_regular_file(curl, ec)) {
        error = "curl.exe was not found (Windows 10 1803+ / 11 required).";
        return false;
    }
    const std::wstring ua =
        L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
        L"(KHTML, like Gecko) Chrome/124.0.0.0 Safari/537.36";
    // Fail quickly on a dead endpoint instead of leaving the UI showing an
    // endless install.  The map archive itself uses the streaming path below.
    const std::wstring command = L"\"" + curl.wstring() +
        L"\" -4 --noproxy \"*\" -fsSL --compressed --connect-timeout 10 --max-time 75 "
        L"--retry 3 --retry-all-errors --retry-delay 2 -A \"" + ua + L"\" \"" + url + L"\"";

    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    HANDLE readPipe = nullptr, writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &security, 0)) {
        error = "RocketSwap could not create the Workshop download channel.";
        return false;
    }
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{}; si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = writePipe;
    si.hStdError = writePipe;   // curl -s keeps stderr quiet, so stdout stays clean
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> mutableCommand(command.begin(), command.end());
    mutableCommand.push_back(L'\0');
    if (!CreateProcessW(curl.wstring().c_str(), mutableCommand.data(), nullptr, nullptr, TRUE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(readPipe); CloseHandle(writePipe);
        error = "curl.exe could not be started.";
        return false;
    }
    CloseHandle(writePipe);
    bytes.clear();
    unsigned char buffer[65536];
    DWORD read = 0;
    while (ReadFile(readPipe, buffer, sizeof(buffer), &read, nullptr) && read) {
        if (bytes.size() + read > kMaximumDownloadBytes) {
            TerminateProcess(pi.hProcess, ERROR_FILE_TOO_LARGE);
            error = "The Workshop response exceeded RocketSwap's safety limit.";
            break;
        }
        bytes.insert(bytes.end(), buffer, buffer + read);
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(readPipe); CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    if (code != 0) {
        error = "The Workshop download via curl failed (code " + std::to_string(code) + ").";
        return false;
    }
    return true;
}

bool CurlDownloadFile(const std::wstring& url, const std::filesystem::path& output,
                      std::string& error,const std::function<void(const std::string&)>& progress) {
    wchar_t systemDir[MAX_PATH]{};
    if (GetSystemDirectoryW(systemDir, MAX_PATH) == 0) {
        error = "The Windows system directory could not be located.";
        return false;
    }
    const std::filesystem::path curl = std::filesystem::path(systemDir) / L"curl.exe";
    std::error_code ec;
    if (!std::filesystem::is_regular_file(curl, ec)) {
        error = "curl.exe was not found (Windows 10 1803+ / 11 required).";
        return false;
    }
    const std::wstring ua =
        L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
        L"(KHTML, like Gecko) Chrome/124.0.0.0 Safari/537.36";
    const std::wstring command = L"\"" + curl.wstring() +
        L"\" -4 --noproxy \"*\" -fsSL --compressed --connect-timeout 10 --max-time 240 --retry 4 "
        L"--retry-all-errors --retry-delay 2 -A \"" + ua + L"\" -o \"" + output.wstring() +
        L"\" \"" + url + L"\"";
    STARTUPINFOW si{};si.cb=sizeof(si);si.dwFlags=STARTF_USESHOWWINDOW;si.wShowWindow=SW_HIDE;
    PROCESS_INFORMATION pi{};std::vector<wchar_t> mutableCommand(command.begin(),command.end());mutableCommand.push_back(L'\0');
    if(!CreateProcessW(curl.c_str(),mutableCommand.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi)){
        error="RocketSwap could not start the Workshop downloader.";return false;
    }
    DWORD wait=WAIT_TIMEOUT;DWORD code=1;ULONGLONG elapsed=0;
    while(elapsed<330000){wait=WaitForSingleObject(pi.hProcess,250);if(wait!=WAIT_TIMEOUT)break;elapsed+=250;std::error_code sizeError;const auto bytes=std::filesystem::file_size(output,sizeError);if(progress&&!sizeError){char status[80];std::snprintf(status,sizeof(status),"Downloading... %.1f MB",bytes/(1024.0*1024.0));progress(status);}}
    if(wait==WAIT_TIMEOUT){TerminateProcess(pi.hProcess,ERROR_TIMEOUT);error="The Workshop download timed out. Check your connection and try again.";}
    else GetExitCodeProcess(pi.hProcess,&code);
    CloseHandle(pi.hThread);CloseHandle(pi.hProcess);
    if(wait==WAIT_TIMEOUT)return false;
    if(code!=0){error="The Workshop download failed (network code "+std::to_string(code)+").";return false;}
    const auto size=std::filesystem::file_size(output,ec);
    if(ec||size==0){error="The Workshop download was empty.";return false;}
    if(size>kMaximumDownloadBytes){error="The Workshop download is larger than RocketSwap's 1 GB safety limit.";return false;}
    return true;
}

bool Download(const std::wstring& url, std::vector<unsigned char>& bytes, std::string& error) {
    URL_COMPONENTS parts{sizeof(parts)};
    wchar_t host[512]{};
    wchar_t path[8192]{};
    parts.lpszHostName = host;
    parts.dwHostNameLength = static_cast<DWORD>(std::size(host));
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = static_cast<DWORD>(std::size(path));
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) {
        error = "The Workshop download address is invalid.";
        return false;
    }
    const std::wstring hostName(parts.lpszHostName, parts.dwHostNameLength);
    if (parts.nScheme != INTERNET_SCHEME_HTTPS || !IsAllowedHost(hostName)) {
        error = "RocketSwap blocked a Workshop download from an untrusted address.";
        return false;
    }
    std::wstring requestPath(parts.lpszUrlPath, parts.dwUrlPathLength);
    if (parts.dwExtraInfoLength) requestPath.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);

    // Prefer curl.exe so Cloudflare serves the real page/file; fall back to
    // WinHTTP only when curl is unavailable.
    {
        std::string curlError;
        if (CurlFetch(url, bytes, curlError) && !bytes.empty()) return true;
        bytes.clear();
    }

    InternetHandle session;
    session.value = WinHttpOpen(L"RocketSwap/2.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.value) {
        error = WindowsError("Could not start the secure Workshop download");
        return false;
    }
    WinHttpSetTimeouts(session.value, 15000, 15000, 30000, 30000);

    InternetHandle connection;
    connection.value = WinHttpConnect(session.value, hostName.c_str(), parts.nPort, 0);
    if (!connection.value) {
        error = WindowsError("Could not connect to BakkesPlugins");
        return false;
    }

    InternetHandle request;
    request.value = WinHttpOpenRequest(connection.value, L"GET", requestPath.c_str(), nullptr,
                                       WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                       WINHTTP_FLAG_SECURE);
    if (!request.value ||
        !WinHttpSendRequest(request.value, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.value, nullptr)) {
        error = WindowsError("The Workshop download failed");
        return false;
    }

    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    if (!WinHttpQueryHeaders(request.value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize,
                             WINHTTP_NO_HEADER_INDEX) || status < 200 || status >= 300) {
        error = "BakkesPlugins returned download error " + std::to_string(status) + ".";
        return false;
    }

    bytes.clear();
    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request.value, &available)) {
            error = WindowsError("The Workshop download was interrupted");
            return false;
        }
        if (!available) break;
        if (bytes.size() > kMaximumDownloadBytes - available) {
            error = "The Workshop download is larger than RocketSwap's 1 GB safety limit.";
            return false;
        }
        const std::size_t offset = bytes.size();
        bytes.resize(offset + available);
        DWORD read = 0;
        if (!WinHttpReadData(request.value, bytes.data() + offset, available, &read)) {
            error = WindowsError("The Workshop download was interrupted");
            return false;
        }
        bytes.resize(offset + read);
    }
    return true;
}

std::wstring WorkshopPageUrl(const std::string& mapId) {
    return L"https://bakkesplugins.com/maps/" +
           std::wstring(mapId.begin(), mapId.end());
}

bool FindArchiveUrl(const std::vector<unsigned char>& page, std::wstring& url) {
    const std::string html(page.begin(), page.end());
    const std::string lowerHtml = Lower(html);
    constexpr std::string_view host = "cdn.bakkesplugins.com/uploads/";
    std::size_t cursor = 0;
    while (cursor < lowerHtml.size()) {
        const std::size_t begin = lowerHtml.find(host, cursor);
        if (begin == std::string::npos) return false;
        cursor = begin + host.size();

        // The redesigned BakkesPlugins page lists preview images before the
        // archive. The old parser paired the first preview URL with a much
        // later ".zip" and rejected the entire page. Examine each CDN URL on
        // its own and skip non-archive assets instead.
        const std::size_t end = html.find_first_of("\"'<>\\ \r\n\t", begin);
        const std::size_t length = (end == std::string::npos ? html.size() : end) - begin;
        if (length > 2048) continue;
        std::string address = "https://" + html.substr(begin, length);
        const auto query = address.find('?');
        const auto filePart = address.substr(0, query);
        if (!EndsWithInsensitive(filePart, ".zip") && !EndsWithInsensitive(filePart, ".udk") &&
            !EndsWithInsensitive(filePart, ".upk")) continue;
        for (size_t amp = address.find("&amp;"); amp != std::string::npos; amp = address.find("&amp;"))
            address.replace(amp, 5, "&");
        const bool safe = std::all_of(address.begin(), address.end(), [](unsigned char c) {
            return std::isalnum(c) || c == ':' || c == '/' || c == '.' || c == '-' ||
                   c == '_' || c == '%' || c == '~' || c == '+' || c == '?' || c == '=' || c == '&';
        });
        if (!safe) continue;
        url.assign(address.begin(), address.end());
        return true;
    }
    return false;
}

bool ExtractMap(const std::vector<unsigned char>& archive, std::vector<unsigned char>& map,
                std::string& error) {
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_mem(&zip, archive.data(), archive.size(), 0)) {
        error = "The downloaded Workshop file is not a valid ZIP archive.";
        return false;
    }

    bool found = false;
    const mz_uint count = mz_zip_reader_get_num_files(&zip);
    for (mz_uint index = 0; index < count; ++index) {
        mz_zip_archive_file_stat stat{};
        if (!mz_zip_reader_file_stat(&zip, index, &stat) || stat.m_is_directory) continue;
        const std::string name = stat.m_filename ? stat.m_filename : "";
        if (!EndsWithInsensitive(name, ".udk") && !EndsWithInsensitive(name, ".upk")) continue;
        if (stat.m_uncomp_size > kMaximumDownloadBytes ||
            stat.m_uncomp_size > static_cast<mz_uint64>(std::numeric_limits<std::size_t>::max())) {
            error = "The map inside this archive is too large.";
            break;
        }
        map.resize(static_cast<std::size_t>(stat.m_uncomp_size));
        if (!mz_zip_reader_extract_to_mem(&zip, index, map.data(), map.size(), 0)) {
            error = "RocketSwap could not unpack the map from the ZIP archive.";
            map.clear();
            break;
        }
        found = true;
        break;
    }
    mz_zip_reader_end(&zip);
    if (!found && error.empty()) error = "The ZIP archive contains no .udk or .upk map.";
    return found;
}

bool ExtractMapFile(const std::filesystem::path& archive, const std::filesystem::path& output,
                    std::string& error) {
    mz_zip_archive zip{};
    if(!mz_zip_reader_init_file(&zip,archive.string().c_str(),0)){
        error="The downloaded Workshop file is not a valid ZIP archive.";return false;
    }
    bool found=false;const mz_uint count=mz_zip_reader_get_num_files(&zip);
    for(mz_uint index=0;index<count;++index){mz_zip_archive_file_stat stat{};
        if(!mz_zip_reader_file_stat(&zip,index,&stat)||stat.m_is_directory)continue;
        const std::string name=stat.m_filename?stat.m_filename:"";
        if(!EndsWithInsensitive(name,".udk")&&!EndsWithInsensitive(name,".upk"))continue;
        if(stat.m_uncomp_size>kMaximumDownloadBytes){error="The map inside this archive is too large.";break;}
        if(!mz_zip_reader_extract_to_file(&zip,index,output.string().c_str(),0)){
            error="RocketSwap could not unpack the map from the ZIP archive.";break;
        }
        found=true;break;
    }
    mz_zip_reader_end(&zip);
    if(!found&&error.empty())error="The ZIP archive contains no .udk or .upk map.";
    return found;
}

bool WriteAtomically(const std::filesystem::path& target,
                     const std::vector<unsigned char>& data, std::string& error) {
    const std::filesystem::path temporary = target.wstring() + L".rocketswap_tmp";
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output || (!data.empty() &&
                        !output.write(reinterpret_cast<const char*>(data.data()),
                                      static_cast<std::streamsize>(data.size())))) {
            error = "RocketSwap could not write the replacement map beside the arena.";
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            return false;
        }
    }
    if (!MoveFileExW(temporary.c_str(), target.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error = WindowsError("RocketSwap could not replace the selected arena");
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        return false;
    }
    return true;
}

}  // namespace

std::vector<std::string> DiscoverArenas(const std::filesystem::path& cooked,
                                        std::string& error) {
    error.clear();
    std::vector<std::string> arenas;
    std::error_code ec;
    if (!std::filesystem::is_directory(cooked, ec)) {
        error = "Rocket League's CookedPCConsole folder was not found.";
        return arenas;
    }
    for (const auto& entry : std::filesystem::directory_iterator(cooked, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        const std::string name = entry.path().filename().string();
        const std::string lower = Lower(name);
        if (lower.starts_with("labs_") && lower.ends_with("_p.upk") &&
            lower.find("mapimage") == std::string::npos) {
            arenas.push_back(name);
        }
    }
    if (ec) {
        error = "RocketSwap could not read the arena folder.";
        arenas.clear();
        return arenas;
    }
    SortArenasForWorkshop(arenas);
    return arenas;
}

bool ArenaAliasActive(const std::filesystem::path& cooked) {
    std::error_code ec;
    return std::filesystem::is_regular_file(AliasBackupFolder(cooked) / L"active.txt", ec) ||
           std::filesystem::is_regular_file(LegacyAliasBackupFolder(cooked) / L"active.txt", ec);
}

std::vector<ArenaVisualOption> DiscoverMenuBackgrounds(
    const std::filesystem::path& cooked, std::string& error) {
    static constexpr StandardArena backgrounds[] = {
        {"AquaDome", "BG_Underwater_GRS.upk"}, {"Salty Shores Night", "BG_BeachNight_GRS.upk"},
        {"Champions Field", "BG_CS.upk"}, {"Mannfield Dusk", "BG_EuroStadium_Dusk.upk"},
        {"Fire & Ice", "BG_FNI_Stadium.upk"}, {"The Block", "BG_Mall_Day_P.upk"},
        {"Neo Tokyo Arcade", "BG_NeoTokyo_Arcade.upk"}, {"Neo Tokyo Hax", "BG_NeoTokyo_Hax.upk"},
        {"Deadeye Canyon", "BG_Outlaw_Oasis.upk"}, {"Estadio Vida", "BG_Paname_Dusk.upk"},
        {"Beckwith Park Snowy", "BG_Park_Snowy.upk"}, {"Utopia Gilded", "BG_UF_Day_P.upk"},
        {"Utopia Night", "BG_UF_Night_P.upk"}, {"Utopia Snow", "BG_UtopiaSnow.upk"},
        {"Woods", "BG_Woods_Day_P.upk"}, {"Woods Night", "BG_Woods_Night_P.upk"}};
    error.clear();
    std::vector<ArenaVisualOption> result;
    for (const auto& item : backgrounds) {
        const auto found = FindInsensitive(cooked, item.file);
        if (!found.empty()) result.push_back({item.label, found.filename().string()});
    }
    if (result.empty()) error = "No compatible menu background packages were found.";
    return result;
}

bool MenuBackgroundAliasActive(const std::filesystem::path&) {
    std::error_code ec;
    return std::filesystem::is_regular_file(MenuBackgroundBackupFolder() / L"active.txt", ec);
}

bool RestoreMenuBackgroundAlias(const std::filesystem::path& cooked, std::string& error) {
    error.clear();
    if (RocketLeagueRunning()) { error = "Close Rocket League before restoring the menu background."; return false; }
    const auto folder = MenuBackgroundBackupFolder();
    const auto backup = folder / L"BG_FF_Dusk.upk";
    auto live = FindInsensitive(cooked, "BG_FF_Dusk.upk");
    if (live.empty()) live = cooked / L"BG_FF_Dusk.upk";
    std::error_code ec;
    if (!std::filesystem::is_regular_file(backup, ec)) { error = "No original menu background backup exists."; return false; }
    std::filesystem::copy_file(backup, live, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) { error = "RocketSwap could not restore the menu background: " + ec.message(); return false; }
    std::filesystem::remove(folder / L"active.txt", ec);
    return true;
}

bool ApplyMenuBackgroundAlias(const std::filesystem::path& cooked, const std::string& donorFile,
                              std::string& error) {
    error.clear();
    if (RocketLeagueRunning()) { error = "Close Rocket League before applying a menu background."; return false; }
    auto target = FindInsensitive(cooked, "BG_FF_Dusk.upk");
    const auto donor = FindInsensitive(cooked, donorFile);
    if (target.empty() || donor.empty()) { error = "The current or selected menu background package was not found."; return false; }
    const auto folder = MenuBackgroundBackupFolder();
    if (folder.empty()) { error = "Windows did not provide a safe menu backup folder."; return false; }
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    if (ec) { error = "RocketSwap could not create the menu backup folder: " + ec.message(); return false; }
    const auto backup = folder / L"BG_FF_Dusk.upk";
    if (!std::filesystem::is_regular_file(backup, ec)) {
        std::filesystem::copy_file(target, backup, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) { error = "RocketSwap could not back up the current menu background: " + ec.message(); return false; }
    } else if (MenuBackgroundAliasActive(cooked)) {
        std::filesystem::copy_file(backup, target, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) { error = "RocketSwap could not reset the previous menu background."; return false; }
    }
    PackageIdentity sourceIdentity, donorIdentity;
    if (!ReadPackageIdentity(backup, sourceIdentity, error) ||
        !ReadPackageIdentity(donor, donorIdentity, error)) return false;
    const auto temporary = std::filesystem::path(target.wstring() + L".rocketswap_menu_tmp");
    std::filesystem::copy_file(donor, temporary, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec || !PatchGuid(temporary, donorIdentity, sourceIdentity, error)) {
        std::filesystem::remove(temporary, ec);
        if (error.empty()) error = "RocketSwap could not generate the menu background alias.";
        return false;
    }
    if (!MoveFileExW(temporary.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error = WindowsError("RocketSwap could not install the menu background alias"); return false;
    }
    std::ofstream marker(folder / L"active.txt", std::ios::binary | std::ios::trunc);
    marker << donorFile;
    if (!marker) { error = "The background was applied but its restore marker could not be saved."; return false; }
    return true;
}

bool RestoreArenaAliases(const std::filesystem::path& cooked, std::string& error,
                         const std::function<void(const std::string&)>& progress) {
    error.clear();
    if (RocketLeagueRunning()) {
        error = "Close Rocket League before restoring arena visuals.";
        return false;
    }
    if (!MigrateLegacyAliasBackups(cooked, error)) return false;
    const auto backupFolder = AliasBackupFolder(cooked);
    std::error_code ec;
    if (!std::filesystem::is_directory(backupFolder, ec)) {
        error = "No arena-visual backup exists.";
        return false;
    }

    const auto markerPath = backupFolder / L"active.txt";
    std::string donorFile;
    {
        std::ifstream marker(markerPath, std::ios::binary);
        std::getline(marker, donorFile);
    }
    const auto donorBackup = donorFile.empty() ? std::filesystem::path{} :
        FindInsensitive(backupFolder, donorFile);
    PackageIdentity donorIdentity;
    const bool haveDonor = !donorBackup.empty() &&
        ReadPackageIdentity(donorBackup, donorIdentity, error);
    if (!donorFile.empty() && !haveDonor) return false;

    int restored = 0;
    int stale = 0;
    for (const auto& arena : kStandardArenas) {
        const auto backup = FindInsensitive(backupFolder, arena.file);
        if (backup.empty()) continue;
        auto live = FindInsensitive(cooked, arena.file);
        if (live.empty()) live = cooked / backup.filename();
        PackageIdentity backupIdentity;
        PackageIdentity liveIdentity;
        if (!ReadPackageIdentity(backup, backupIdentity, error)) return false;
        if (std::filesystem::is_regular_file(live, ec)) {
            if (!ReadPackageIdentity(live, liveIdentity, error)) return false;
            const bool originalStillPresent = SameIdentity(backupIdentity, liveIdentity) &&
                                              FilesEqual(backup, live);
            // Network-safe aliases intentionally rewrite boost actor names and
            // clear donor-only audio-bank references, so they are no longer a
            // byte-for-byte donor copy. The active marker plus the source GUID
            // is the stable ownership proof: RocketSwap writes that GUID into
            // every alias, while a real game update receives a new package GUID.
            const bool generatedAlias = haveDonor && SameGuid(backupIdentity, liveIdentity);
            if (!originalStillPresent && !generatedAlias) {
                // A game update replaced this arena after the alias was created.
                // Never overwrite the newer package with a stale backup.
                ++stale;
                continue;
            }
        }
        if (progress) progress("Restoring arena " + std::to_string(restored + 1) + "...");
        std::filesystem::copy_file(backup, live,
            std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) {
            error = "RocketSwap could not restore " + live.filename().string() + ": " + ec.message();
            return false;
        }
        if (!FilesEqual(backup, live)) {
            error = "RocketSwap restored " + live.filename().string() +
                    " but verification did not match its original backup.";
            return false;
        }
        ++restored;
    }
    if (stale == 0) std::filesystem::remove(markerPath, ec);
    if (stale > 0) {
        error = "Rocket League updated " + std::to_string(stale) +
                " arena package(s); RocketSwap kept those newer files and restored the others.";
        return false;
    }
    if (restored == 0) {
        error = "No original arena packages were available to restore.";
        return false;
    }
    return true;
}

bool RestoreArena(const std::filesystem::path& cooked, const std::string& arena,
                  std::string& error) {
    error.clear();
    if (!IsValidArenaName(arena)) {
        error = "Choose a valid Labs replacement arena.";
        return false;
    }
    if (RocketLeagueRunning()) {
        error = "Close Rocket League before restoring a Workshop map.";
        return false;
    }
    const std::filesystem::path target = cooked / std::filesystem::u8path(arena);
    const std::filesystem::path backup = target.wstring() + L".bak";
    if (!std::filesystem::is_regular_file(backup)) {
        error = "No backup exists for this arena.";
        return false;
    }
    std::error_code ec;
    std::filesystem::copy_file(backup, target,
                               std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
        error = "RocketSwap could not restore the original arena: " + ec.message();
        return false;
    }
    return true;
}

void RemoveUnusedDependencies(const std::filesystem::path& cooked,
                              const std::vector<std::string>& dependencies) {
    if (cooked.empty() || RocketLeagueRunning()) return;
    std::error_code ec;
    for (const std::string& name : dependencies) {
        if (name.empty() || name.find('/') != std::string::npos || name.find('\\') != std::string::npos) continue;
        const std::filesystem::path p = cooked / std::filesystem::u8path(name);
        if (std::filesystem::is_regular_file(p, ec)) {
            std::filesystem::remove(p, ec);
        }
    }
}

bool IsGameRunning() {
    return RocketLeagueRunning();
}

bool StageMapPackage(const std::string& mapId, const std::filesystem::path& cooked,
                     const std::filesystem::path& stageDir, StagedMapPackage& out,
                     std::string& error,
                     const std::function<void(const std::string&)>& progress) {
    out = StagedMapPackage{};
    error.clear();
    if (!IsValidMapId(mapId)) {
        error = "This map does not have a valid BakkesPlugins download ID.";
        return false;
    }
    if (stageDir.empty()) {
        error = "Workshop staging directory is invalid.";
        return false;
    }

    if (progress) progress("Finding download...");
    std::vector<unsigned char> page;
    if (!Download(WorkshopPageUrl(mapId), page, error)) return false;
    std::wstring archiveUrl;
    if (!FindArchiveUrl(page, archiveUrl)) {
        error = "No map download was found on the BakkesPlugins page.";
        return false;
    }

    wchar_t tempFolder[MAX_PATH]{};
    if (!GetTempPathW(MAX_PATH, tempFolder)) {
        error = "Windows did not provide a temporary download folder.";
        return false;
    }
    wchar_t archiveName[MAX_PATH]{};
    if (!GetTempFileNameW(tempFolder, L"RSW", 0, archiveName)) {
        error = "RocketSwap could not create a temporary Workshop file.";
        return false;
    }
    const std::filesystem::path archivePath = archiveName;
    const std::filesystem::path unpackStage = archivePath.wstring() + L".packages";
    bool ownsStage = false;
    struct Cleanup {
        std::filesystem::path a, b;
        bool& owns;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove(a, ec);
            if (owns) std::filesystem::remove_all(b, ec);
        }
    } cleanup{archivePath, unpackStage, ownsStage};

    if (progress) progress("Starting download...");
    if (!CurlDownloadFile(archiveUrl, archivePath, error, progress)) return false;
    if (progress) progress("Unpacking map...");
    std::filesystem::path selectedMap;
    std::vector<std::filesystem::path> dependencies;
    if (!UnpackWorkshop(archivePath, unpackStage, selectedMap, dependencies, error, false, &ownsStage)) {
        return false;
    }

    // Never replace an unrelated game package with a map's bundled textures.
    if (!cooked.empty()) {
        for (const auto& dependency : dependencies) {
            const auto live = FindInsensitive(cooked, dependency.filename().string());
            if (!live.empty() && !FilesEqual(live, dependency)) {
                error = "This map requires a different version of " + dependency.filename().string() +
                        ". The existing package was preserved.";
                return false;
            }
        }
    }

    const char* sharedPackages[] = {
        "EditorLandscapeResources.upk", "EditorMaterials.upk", "EditorMeshes.upk",
        "EditorResources.upk", "EngineBuildings.upk", "EngineDebugMaterials.upk",
        "EngineMaterials.upk", "EngineResources.upk", "EngineVolumetrics.upk",
        "Engine_MI_Shaders.upk", "MapTemplateIndex.upk", "MapTemplates.upk",
        "NodeBuddies.upk", "mods.upk"};
    const bool missingShared =
        cooked.empty() ||
        std::any_of(std::begin(sharedPackages), std::end(sharedPackages),
                    [&](const char* name) { return FindInsensitive(cooked, name).empty(); });
    if (missingShared) {
        if (progress) progress("Preparing shared Workshop textures...");
        std::vector<unsigned char> texturePage;
        std::wstring textureUrl;
        if (!Download(WorkshopPageUrl("96"), texturePage, error) ||
            !FindArchiveUrl(texturePage, textureUrl)) {
            if (error.empty()) error = "The shared Workshop texture download could not be found.";
            return false;
        }
        const auto textureArchive = unpackStage / L"shared.zip";
        if (!CurlDownloadFile(textureUrl, textureArchive, error, progress)) return false;
        std::filesystem::path unused;
        std::vector<std::filesystem::path> shared;
        if (!UnpackWorkshop(textureArchive, unpackStage / L"shared", unused, shared, error, true)) {
            return false;
        }
        for (const auto& dependency : shared) {
            // Existing engine packages belong to the current game version.
            if (!cooked.empty() && !FindInsensitive(cooked, dependency.filename().string()).empty()) continue;
            const bool bundled = std::any_of(dependencies.begin(), dependencies.end(), [&](const auto& p) {
                return Lower(p.filename().string()) == Lower(dependency.filename().string());
            });
            if (!bundled) dependencies.push_back(dependency);
        }
    }

    if (progress) progress("Staging Workshop files...");
    std::error_code ec;
    std::filesystem::remove_all(stageDir, ec);
    ec.clear();
    const std::filesystem::path depsDir = stageDir / L"deps";
    std::filesystem::create_directories(depsDir, ec);
    if (ec) {
        error = "Could not create the Workshop staging folder: " + ec.message();
        return false;
    }
    const std::filesystem::path stagedMap = stageDir / selectedMap.filename();
    std::filesystem::copy_file(selectedMap, stagedMap, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
        error = "Could not stage the Workshop map: " + ec.message();
        return false;
    }
    std::vector<std::filesystem::path> stagedDeps;
    stagedDeps.reserve(dependencies.size());
    for (const auto& dependency : dependencies) {
        const std::filesystem::path stagedDep = depsDir / dependency.filename();
        std::filesystem::copy_file(dependency, stagedDep, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) {
            error = "Could not stage Workshop dependency " + dependency.filename().string() + ": " + ec.message();
            return false;
        }
        stagedDeps.push_back(stagedDep);
    }

    out.stageDir = stageDir;
    out.mapFile = stagedMap;
    out.dependencies = std::move(stagedDeps);
    return true;
}

bool CommitStagedMap(const std::filesystem::path& stagedMapFile,
                     const std::vector<std::filesystem::path>& dependencies,
                     const std::filesystem::path& cooked, const std::string& arena,
                     std::string& error,
                     const std::function<void(const std::string&)>& progress,
                     const MapCommitHook& beforeCommit,
                     InstalledMapReceipt* receipt,
                     bool allowWhileGameRunning) {
    if (receipt) *receipt = InstalledMapReceipt{};
    std::lock_guard lock(mapInstallMutex);
    error.clear();
    if (!IsValidArenaName(arena)) {
        error = "Choose a valid Labs replacement arena.";
        return false;
    }
    if (!allowWhileGameRunning && RocketLeagueRunning()) {
        error = "Close Rocket League before installing a Workshop map.";
        return false;
    }
    if (!std::filesystem::is_regular_file(stagedMapFile)) {
        error = "The staged Workshop map file is missing.";
        return false;
    }
    const std::filesystem::path target = cooked / std::filesystem::u8path(arena);
    if (!std::filesystem::is_regular_file(target)) {
        error = "The selected replacement arena was not found.";
        return false;
    }
    for (const auto& dependency : dependencies) {
        const auto live = FindInsensitive(cooked, dependency.filename().string());
        if (!live.empty() && !FilesEqual(live, dependency)) {
            // Do not overwrite unrelated existing game packages; shared packages added earlier
            // are skipped in the copy loop if they already exist in cooked.
        }
    }

    // Copy to cooked volume first so MoveFileExW replaces atomically on the same filesystem.
    const std::filesystem::path mapPath = target.wstring() + L".rocketswap_tmp";
    struct TempCleanup {
        std::filesystem::path tmp;
        ~TempCleanup() {
            std::error_code ec;
            std::filesystem::remove(tmp, ec);
        }
    } tempCleanup{mapPath};
    std::error_code stageError;
    std::filesystem::copy_file(stagedMapFile, mapPath, std::filesystem::copy_options::overwrite_existing, stageError);
    if (stageError) {
        error = "Could not stage the Workshop map for install: " + stageError.message();
        return false;
    }

    if (beforeCommit && !beforeCommit(target, mapPath, dependencies, error)) return false;

    const std::filesystem::path backup = target.wstring() + L".bak";
    if (!std::filesystem::is_regular_file(backup)) {
        std::error_code ec;
        std::filesystem::copy_file(target, backup, std::filesystem::copy_options::none, ec);
        if (ec) {
            error = "RocketSwap could not create the arena backup: " + ec.message();
            return false;
        }
    }
    if (progress) progress("Installing map...");
    std::vector<std::filesystem::path> added;
    for (const auto& dependency : dependencies) {
        if (!std::filesystem::is_regular_file(dependency)) continue;
        if (!FindInsensitive(cooked, dependency.filename().string()).empty()) continue;
        const auto live = cooked / dependency.filename();
        std::error_code ec;
        std::filesystem::copy_file(dependency, live, std::filesystem::copy_options::none, ec);
        if (ec) {
            for (const auto& path : added) {
                std::error_code ignored;
                std::filesystem::remove(path, ignored);
            }
            error = "Could not install the map's supporting package: " + ec.message();
            return false;
        }
        added.push_back(live);
    }
    if (!MoveFileExW(mapPath.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const DWORD lastErr = GetLastError();
        for (const auto& path : added) {
            std::error_code ignored;
            std::filesystem::remove(path, ignored);
        }
        SetLastError(lastErr);
        error = WindowsError("RocketSwap could not replace the selected arena");
        return false;
    }
    if (receipt) {
        receipt->installedSha256 = rs::update::Sha256FileHex(target);
        for (const auto& path : added) {
            std::string utf8 = PathToUtf8(path.filename());
            if (!utf8.empty()) receipt->addedDependencies.push_back(std::move(utf8));
        }
    }
    return true;
}

bool InstallMap(const std::string& mapId, const std::filesystem::path& cooked,
                const std::string& arena, std::string& error,
                const std::function<void(const std::string&)>& progress,
                const MapCommitHook& beforeCommit,
                InstalledMapReceipt* receipt) {
    if (receipt) *receipt = InstalledMapReceipt{};
    error.clear();
    if (!IsValidMapId(mapId)) {
        error = "This map does not have a valid BakkesPlugins download ID.";
        return false;
    }
    if (!IsValidArenaName(arena)) {
        error = "Choose a valid Labs replacement arena.";
        return false;
    }
    if (RocketLeagueRunning()) {
        error = "Close Rocket League before installing a Workshop map.";
        return false;
    }
    const std::filesystem::path target = cooked / std::filesystem::u8path(arena);
    if (!std::filesystem::is_regular_file(target)) {
        error = "The selected replacement arena was not found.";
        return false;
    }

    wchar_t tempFolder[MAX_PATH]{};
    if (!GetTempPathW(MAX_PATH, tempFolder)) {
        error = "Windows did not provide a temporary download folder.";
        return false;
    }
    wchar_t stageTempName[MAX_PATH]{};
    if (!GetTempFileNameW(tempFolder, L"RSS", 0, stageTempName)) {
        error = "RocketSwap could not create a temporary Workshop staging folder.";
        return false;
    }
    std::error_code ec;
    std::filesystem::remove(stageTempName, ec);
    const std::filesystem::path stageDir = std::filesystem::path(stageTempName).wstring() + L".dir";
    struct StageCleanup {
        std::filesystem::path dir;
        ~StageCleanup() {
            std::error_code ignored;
            std::filesystem::remove_all(dir, ignored);
        }
    } stageCleanup{stageDir};

    StagedMapPackage staged;
    if (!StageMapPackage(mapId, cooked, stageDir, staged, error, progress)) return false;

    // Match the old C# workflow's second safety check: the game may have been
    // started while a large map was downloading.
    if (RocketLeagueRunning()) {
        error = "Rocket League started while the Workshop map was downloading. Close it and try again.";
        return false;
    }
    return CommitStagedMap(staged.mapFile, staged.dependencies, cooked, arena, error, progress,
                           beforeCommit, receipt);
}

}  // namespace rs::backend::workshop
