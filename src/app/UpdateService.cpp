#include "app/UpdateService.h"
#include "app/ProjectLinks.h"
#include "update/UpdateSignature.h"

#include <windows.h>
#include <winhttp.h>
#include <tlhelp32.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <vector>

#include <nlohmann/json.hpp>

namespace rs::app { namespace {

#ifndef ROCKETSWAP_VERSION
#define ROCKETSWAP_VERSION "0.0.0"
#endif
// GitHub excludes drafts and pre-releases from "latest".
constexpr char kLatestReleaseUrl[] = "https://api.github.com/repos/" ROCKETSWAP_RELEASES_REPO "/releases/latest";
constexpr char kPackageUrl[] = "https://github.com/" ROCKETSWAP_RELEASES_REPO "/releases/download/v{version}/rocketswap.zip";
constexpr char kPackageName[] = "rocketswap.zip";
// Every package must have the owner's signature beside it (update/UpdateSignature.h).
constexpr char kSignatureName[] = "rocketswap.zip.sig";
constexpr wchar_t kGitHubApiHeaders[] =
    L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n";

constexpr std::uint64_t kMaxReleaseBytes = 1024 * 1024;
constexpr std::uint64_t kMaxPackageBytes = 2ull * 1024 * 1024 * 1024;

struct InternetHandle {
    HINTERNET value = nullptr;
    ~InternetHandle() { if (value) WinHttpCloseHandle(value); }
};

std::wstring Wide(const std::string& value) {
    if (value.empty()) return {};
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                                          static_cast<int>(value.size()), nullptr, 0);
    if (count <= 0) return {};
    std::wstring result(static_cast<size_t>(count), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                        static_cast<int>(value.size()), result.data(), count);
    return result;
}

bool ParseSecureUrl(const std::string& url, std::wstring& host, std::wstring& path,
                    INTERNET_PORT& port) {
    const std::wstring wide = Wide(url);
    if (wide.empty()) return false;
    URL_COMPONENTSW parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = static_cast<DWORD>(-1);
    parts.dwUrlPathLength = static_cast<DWORD>(-1);
    parts.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(wide.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS)
        return false;
    host.assign(parts.lpszHostName, parts.dwHostNameLength);
    std::transform(host.begin(), host.end(), host.begin(), towlower);
    if (host != L"api.github.com" && host != L"github.com") return false;
    path.assign(parts.lpszUrlPath, parts.dwUrlPathLength);
    if (parts.dwExtraInfoLength) path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
    if (path.empty()) path = L"/";
    port = parts.nPort;
    return true;
}

bool Request(const std::string& url, const std::function<bool(const void*, DWORD)>& sink,
             std::uint64_t limit, std::uint64_t* received, std::uint64_t* contentLength,
             std::string& error, const wchar_t* headers = WINHTTP_NO_ADDITIONAL_HEADERS) {
    std::wstring host, path;
    INTERNET_PORT port = 0;
    if (!ParseSecureUrl(url, host, path, port)) {
        error = "The update address is not an approved secure GitHub address.";
        return false;
    }
    InternetHandle session{WinHttpOpen(L"RocketSwap Updater/" L"2.0",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS, 0)};
    InternetHandle connection{session.value ? WinHttpConnect(session.value, host.c_str(), port, 0) : nullptr};
    InternetHandle request{connection.value ? WinHttpOpenRequest(connection.value, L"GET", path.c_str(),
        nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr};
    DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    if (request.value) {
        WinHttpSetOption(request.value, WINHTTP_OPTION_REDIRECT_POLICY,
                         &redirectPolicy, sizeof(redirectPolicy));
    }
    if (!request.value || !WinHttpSendRequest(request.value, headers,
                                               headers ? static_cast<DWORD>(-1L) : 0,
                                               WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.value, nullptr)) {
        error = "RocketSwap could not connect to GitHub to check for updates.";
        return false;
    }
    DWORD status = 0, statusSize = sizeof(status);
    WinHttpQueryHeaders(request.value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX);
    if (status == 403 || status == 429) {
        error = "GitHub is limiting update checks from this network. Try again in an hour.";
        return false;
    }
    if (status != 200) {
        error = "GitHub returned HTTP " + std::to_string(status) + " for the update check.";
        return false;
    }
    DWORD declaredLength = 0;
    DWORD declaredLengthSize = sizeof(declaredLength);
    if (!WinHttpQueryHeaders(request.value,
                             WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &declaredLength,
                             &declaredLengthSize, WINHTTP_NO_HEADER_INDEX)) {
        declaredLength = 0;
    }
    if (contentLength) *contentLength = declaredLength;
    if (declaredLength > limit) {
        error = "The update file exceeded its safety limit.";
        return false;
    }
    std::array<unsigned char, 64 * 1024> buffer{};
    std::uint64_t total = 0;
    for (;;) {
        DWORD count = 0;
        if (!WinHttpReadData(request.value, buffer.data(), static_cast<DWORD>(buffer.size()), &count)) {
            error = "The update download was interrupted.";
            return false;
        }
        if (count == 0) break;
        total += count;
        if (total > limit || !sink(buffer.data(), count)) {
            error = total > limit ? "The update file exceeded its safety limit."
                                  : "RocketSwap could not save the update file.";
            return false;
        }
    }
    if (received) *received = total;
    return true;
}

bool ParseVersion(const std::string& text, std::array<unsigned long long, 4>& parts) {
    parts.fill(0);
    if (text.empty()) return false;
    size_t start = 0, index = 0;
    while (start < text.size()) {
        if (index >= parts.size()) return false;
        const size_t end = text.find('.', start);
        const std::string item = text.substr(start, end == std::string::npos ? text.size() - start : end - start);
        if (item.empty() || !std::all_of(item.begin(), item.end(), [](unsigned char c) { return std::isdigit(c); }))
            return false;
        try { parts[index++] = std::stoull(item); } catch (...) { return false; }
        if (end == std::string::npos) { start = text.size(); break; }
        start = end + 1;
    }
    return start == text.size() && index > 0 && text.back() != '.';
}

bool IsNewer(const std::string& candidate, const std::string& current) {
    std::array<unsigned long long, 4> a{}, b{};
    return ParseVersion(candidate, a) && ParseVersion(current, b) && a > b;
}

std::string NormalizeVersion(std::string value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    value.erase(0, first);
    value.erase(value.find_last_not_of(" \t\r\n") + 1);
    if (!value.empty() && (value.front() == 'v' || value.front() == 'V')) value.erase(0, 1);
    return value;
}

std::string PackageUrl(const std::string& version) {
    std::string url = kPackageUrl;
    constexpr const char* marker = "{version}";
    const size_t position = url.find(marker);
    if (position == std::string::npos) return {};
    url.replace(position, std::char_traits<char>::length(marker), version);
    return url;
}

bool LooksLikeZip(const std::filesystem::path& path) {
    std::array<unsigned char, 4> signature{};
    std::ifstream input(path, std::ios::binary);
    input.read(reinterpret_cast<char*>(signature.data()), signature.size());
    return input.gcount() == static_cast<std::streamsize>(signature.size()) &&
           signature[0] == 0x50 && signature[1] == 0x4b &&
           ((signature[2] == 0x03 && signature[3] == 0x04) ||
            (signature[2] == 0x05 && signature[3] == 0x06) ||
            (signature[2] == 0x07 && signature[3] == 0x08));
}

std::filesystem::path UpdateDirectory() {
    wchar_t local[MAX_PATH]{};
    const DWORD count = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    if (!count || count >= MAX_PATH) return {};
    return std::filesystem::path(local) / L"RocketSwapRS" / L"Updates";
}

std::filesystem::path AvailableVersionFile() {
    const auto directory = UpdateDirectory();
    return directory.empty() ? std::filesystem::path{} : directory.parent_path() / L"available-update.txt";
}

void SaveAvailableVersion(const std::string& version) {
    const auto path = AvailableVersionFile();
    if (path.empty()) return;
    std::error_code error;
    if (version.empty()) {
        std::filesystem::remove(path, error);
        return;
    }
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) return;
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (output) output << version;
}

std::wstring Quote(const std::wstring& value) {
    std::wstring result = L"\"";
    for (const wchar_t c : value) result += c == L'\"' ? L"\\\"" : std::wstring(1, c);
    return result + L"\"";
}

// Rocket League keeps RocketSwap's cleanup helpers running from the install
// folder until it closes, so the updater could not replace them. Ask before
// downloading instead of closing RocketSwap into a paused update. A failed
// process check does not block: the bootstrap checks every file again.
bool RocketLeagueRunning() {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W entry{sizeof(entry)};
    bool found = false;
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (_wcsicmp(entry.szExeFile, L"RocketLeague.exe") == 0) { found = true; break; }
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return found;
}

constexpr char kCloseGameFirst[] =
    "Close Rocket League before updating. RocketSwap finishes restoring its game changes "
    "when Rocket League closes, and the update needs those files.";

bool LaunchBootstrap(const std::filesystem::path& zip, std::string& error) {
    wchar_t module[MAX_PATH]{};
    if (!GetModuleFileNameW(nullptr, module, MAX_PATH)) {
        error = "RocketSwap could not locate its installation folder.";
        return false;
    }
    const auto installDirectory = std::filesystem::path(module).parent_path();
    const auto helperDirectory = UpdateDirectory();
    const auto bootstrapSource = installDirectory / L"RocketSwap.UpdateBootstrap.exe";
    const auto updaterSource = installDirectory / L"updater.exe";
    const auto bootstrap = helperDirectory / L"RocketSwap.UpdateBootstrap.exe";
    const auto updater = helperDirectory / L"updater.exe";
    std::error_code ec;
    std::filesystem::copy_file(bootstrapSource, bootstrap,
                               std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
        error = "RocketSwap.UpdateBootstrap.exe is missing from this RocketSwap installation.";
        return false;
    }
    ec.clear();
    std::filesystem::copy_file(updaterSource, updater,
                               std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
        error = "updater.exe is missing from this RocketSwap installation.";
        return false;
    }
    std::wstring command = Quote(bootstrap.wstring()) +
                           L" --parent " + std::to_wstring(GetCurrentProcessId()) +
                           L" --updater " + Quote(updater.wstring()) +
                           L" --install-dir " + Quote(installDirectory.wstring()) +
                           L" --zip " + Quote(zip.wstring());
    std::vector<wchar_t> mutableCommand(command.begin(), command.end());
    mutableCommand.push_back(L'\0');
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(bootstrap.c_str(), mutableCommand.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, helperDirectory.c_str(), &startup, &process)) {
        error = "RocketSwap could not start the update helper.";
        return false;
    }
    CloseHandle(process.hThread); CloseHandle(process.hProcess);
    return true;
}

}  // namespace

const char* UpdateService::CurrentVersion() { return ROCKETSWAP_VERSION; }

std::string UpdateService::CachedAvailableVersion() {
    const auto path = AvailableVersionFile();
    if (path.empty()) return {};
    std::ifstream input(path, std::ios::binary);
    std::string value;
    if (!input || !std::getline(input, value) || value.size() > 64) return {};
    value = NormalizeVersion(value);
    if (!IsNewer(value, CurrentVersion())) {
        SaveAvailableVersion({});
        return {};
    }
    return value;
}

UpdateCheckResult UpdateService::Check() {
    UpdateCheckResult result;
    std::string body;
    if (!Request(kLatestReleaseUrl,
                 [&body](const void* data, DWORD count) {
                     body.append(static_cast<const char*>(data), count); return true;
                 }, kMaxReleaseBytes, nullptr, nullptr, result.error, kGitHubApiHeaders)) return result;
    bool hasPackage = false;
    bool hasSignature = false;
    try {
        const auto release = nlohmann::json::parse(body);
        result.manifest.version = NormalizeVersion(release.value("tag_name", std::string{}));
        for (const auto& asset : release.value("assets", nlohmann::json::array()))
            if (asset.is_object()) {
                const auto name = asset.value("name", std::string{});
                if (name == kPackageName) hasPackage = true;
                if (name == kSignatureName) hasSignature = true;
            }
    } catch (...) {
        result.error = "GitHub returned an unreadable release.";
        return result;
    }
    std::array<unsigned long long, 4> parsedVersion{};
    if (!ParseVersion(result.manifest.version, parsedVersion)) {
        result.error = "The latest GitHub release does not have a valid version tag.";
        return result;
    }
    if (!hasPackage) {
        result.error = "The latest GitHub release does not include rocketswap.zip yet.";
        return result;
    }
    if (!hasSignature) {
        result.error = "The latest GitHub release is not signed (rocketswap.zip.sig is missing), "
                       "so RocketSwap will not install it.";
        return result;
    }
    result.manifest.packageUrl = PackageUrl(result.manifest.version);
    std::wstring host, path;
    INTERNET_PORT port = 0;
    if (result.manifest.packageUrl.empty() ||
        !ParseSecureUrl(result.manifest.packageUrl, host, path, port)) {
        result.error = "RocketSwap's update package address is invalid.";
        return result;
    }
    result.manifest.notes = "A new RocketSwap release is available.";
    result.success = true;
    result.updateAvailable = IsNewer(result.manifest.version, CurrentVersion());
    SaveAvailableVersion(result.updateAvailable ? result.manifest.version : std::string{});
    return result;
}

UpdateInstallResult UpdateService::DownloadAndInstall(
    const UpdateManifest& manifest, const std::function<void(int)>& progress) {
    UpdateInstallResult result;
    std::wstring host, path;
    INTERNET_PORT port = 0;
    std::array<unsigned long long, 4> parsedVersion{};
    if (!ParseVersion(manifest.version, parsedVersion) || manifest.packageUrl.empty() ||
        !ParseSecureUrl(manifest.packageUrl, host, path, port)) {
        result.error = "The selected RocketSwap update is invalid.";
        return result;
    }
    if (RocketLeagueRunning()) { result.error = kCloseGameFirst; return result; }
    const auto directory = UpdateDirectory();
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    if (directory.empty() || ec) { result.error = "RocketSwap could not create its update folder."; return result; }
    const auto partial = directory / (L"RocketSwap-" + Wide(manifest.version) + L".zip.part");
    const auto package = directory / (L"RocketSwap-" + Wide(manifest.version) + L".zip");
    if (progress) progress(1);
    // Fetch the small signature first so an unsigned release fails before the
    // large download.
    std::string signature;
    if (!Request(manifest.packageUrl + ".sig",
                 [&signature](const void* data, DWORD count) {
                     signature.append(static_cast<const char*>(data), count); return true;
                 }, rs::update::kMaxSignatureBytes, nullptr, nullptr, result.error)) {
        result.error = "RocketSwap could not download the update's signature (rocketswap.zip.sig), "
                       "so it did not install the update. " + result.error;
        return result;
    }
    std::ofstream output(partial, std::ios::binary | std::ios::trunc);
    if (!output) { result.error = "RocketSwap could not save the update."; return result; }
    std::uint64_t received = 0;
    std::uint64_t expected = 0;
    const bool downloaded = Request(manifest.packageUrl,
        [&](const void* data, DWORD count) {
            output.write(static_cast<const char*>(data), count);
            received += count;
            if (progress && expected)
                progress(static_cast<int>(std::min<std::uint64_t>(99, received * 100 / expected)));
            return output.good();
        }, kMaxPackageBytes, nullptr, &expected, result.error);
    output.close();
    if (!downloaded || received == 0 || (expected && received != expected)) {
        std::filesystem::remove(partial, ec);
        if (result.error.empty()) result.error = "The update download was incomplete.";
        return result;
    }
    if (!LooksLikeZip(partial)) {
        std::filesystem::remove(partial, ec);
        result.error = "The downloaded update is not a valid ZIP package.";
        return result;
    }
    const auto verification = rs::update::VerifyPackageSignature(partial, signature);
    if (!verification.valid || verification.version != manifest.version) {
        std::filesystem::remove(partial, ec);
        result.error = verification.valid
            ? "The update's signature is for RocketSwap " + verification.version +
                  ", not " + manifest.version + ", so RocketSwap did not install it."
            : verification.error;
        return result;
    }
    std::filesystem::remove(package, ec); ec.clear();
    std::filesystem::rename(partial, package, ec);
    if (ec) { result.error = "RocketSwap could not finalize the update download."; return result; }
    // The game may have been started while the package downloaded.
    if (RocketLeagueRunning()) { result.error = kCloseGameFirst; return result; }
    if (!LaunchBootstrap(package, result.error)) return result;
    if (progress) progress(100);
    result.success = true;
    return result;
}

}  // namespace rs::app
