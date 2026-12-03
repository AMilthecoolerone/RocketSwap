#include "backend/RLBotService.h"
#include "update/UpdateSignature.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <nlohmann/json.hpp>
#include <thread>
#include <unordered_set>

namespace rs::backend {
namespace {

using Json = nlohmann::json;

std::filesystem::path LocalAppData() {
    wchar_t buf[32768]{};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, 32768);
    if (!n || n >= 32768) return {};
    return std::filesystem::path(buf);
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

bool DownloadHttpsToFile(const std::wstring& url,
                         const std::filesystem::path& outFile,
                         uint64_t maxBytes,
                         std::string& outError,
                         const RLBotProgressCallback& onProgress = {},
                         const std::string& stageLabel = {},
                         const std::atomic<bool>* cancel = nullptr,
                         bool jsonApiHeaders = false) {
    outError.clear();
    URL_COMPONENTSW parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = DWORD(-1);
    parts.dwUrlPathLength = DWORD(-1);
    parts.dwExtraInfoLength = DWORD(-1);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS) {
        outError = "Download URL must use HTTPS.";
        return false;
    }

    const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    const std::wstring path = std::wstring(parts.lpszUrlPath, parts.dwUrlPathLength) +
                              std::wstring(parts.lpszExtraInfo ? parts.lpszExtraInfo : L"", parts.dwExtraInfoLength);

    HINTERNET session = WinHttpOpen(L"RocketSwap-RLBot/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) { outError = "Could not initialize Windows HTTP client."; return false; }
    WinHttpSetTimeouts(session, 15000, 15000, 30000, 60000);

    HINTERNET conn = WinHttpConnect(session, host.c_str(), parts.nPort, 0);
    HINTERNET req = conn ? WinHttpOpenRequest(conn, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                              WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                         : nullptr;
    DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    const bool policyOk = req && WinHttpSetOption(req, WINHTTP_OPTION_REDIRECT_POLICY,
                                                  &redirectPolicy, sizeof(redirectPolicy)) != FALSE;
    const std::wstring headers = jsonApiHeaders
        ? L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n"
        : L"";

    bool ok = false;
    if (policyOk &&
        WinHttpSendRequest(req, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
                           headers.empty() ? 0 : static_cast<DWORD>(headers.size()),
                           WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(req, nullptr)) {
        DWORD status = 0, sz = sizeof(status);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
        if (status == 200) {
            wchar_t lenBuf[64]{};
            DWORD lenSz = sizeof(lenBuf);
            uint64_t totalBytes = 0;
            if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH,
                                    WINHTTP_HEADER_NAME_BY_INDEX, lenBuf, &lenSz, WINHTTP_NO_HEADER_INDEX)) {
                totalBytes = _wcstoui64(lenBuf, nullptr, 10);
            }
            std::filesystem::create_directories(outFile.parent_path());
            std::ofstream out(outFile, std::ios::binary | std::ios::trunc);
            if (!out) {
                outError = "Could not create temporary download file.";
            } else {
                std::vector<char> buf(65536);
                uint64_t downloaded = 0;
                for (;;) {
                    if (cancel && cancel->load()) {
                        outError = "Download canceled.";
                        break;
                    }
                    DWORD read = 0;
                    if (!WinHttpReadData(req, buf.data(), static_cast<DWORD>(buf.size()), &read)) {
                        outError = "Network read failed during download.";
                        break;
                    }
                    if (read == 0) {
                        out.flush();
                        ok = static_cast<bool>(out);
                        if (!ok) outError = "Failed to flush downloaded file.";
                        break;
                    }
                    downloaded += read;
                    if (downloaded > maxBytes) {
                        outError = "Downloaded file exceeded maximum allowed size.";
                        break;
                    }
                    out.write(buf.data(), static_cast<std::streamsize>(read));
                    if (onProgress) {
                        const float frac = totalBytes > 0
                            ? std::min(1.0f, static_cast<float>(downloaded) / static_cast<float>(totalBytes))
                            : 0.0f;
                        onProgress({frac, stageLabel});
                    }
                }
            }
        } else {
            outError = "Download server returned HTTP " + std::to_string(status) + ".";
        }
    } else if (outError.empty()) {
        outError = "Could not connect to download server.";
    }

    if (req) WinHttpCloseHandle(req);
    if (conn) WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session);
    if (!ok) {
        std::error_code ec;
        std::filesystem::remove(outFile, ec);
    }
    return ok;
}

bool FetchReleaseAssetUrl(const std::string& repo, const std::string& assetName,
                          std::string& outUrl, std::string& outError) {
    outUrl.clear();
    const auto stamp = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const auto tmp = std::filesystem::temp_directory_path() /
                     (L"rs-rlbot-release-" + std::to_wstring(stamp) + L".json");
    const std::wstring apiUrl = Utf8ToWide("https://api.github.com/repos/" + repo + "/releases/latest");
    if (!DownloadHttpsToFile(apiUrl, tmp, 2 * 1024 * 1024, outError, {}, {}, nullptr, true)) {
        return false;
    }
    std::error_code ec;
    try {
        std::ifstream in(tmp, std::ios::binary);
        const auto doc = Json::parse(in);
        in.close();
        std::filesystem::remove(tmp, ec);
        if (doc.contains("assets") && doc["assets"].is_array()) {
            for (const auto& asset : doc["assets"]) {
                if (asset.value("name", std::string{}) == assetName) {
                    outUrl = asset.value("browser_download_url", std::string{});
                    if (outUrl.rfind("https://", 0) == 0) return true;
                }
            }
        }
        outError = "Asset " + assetName + " was not found in " + repo + " latest release.";
        return false;
    } catch (...) {
        std::filesystem::remove(tmp, ec);
        outError = "Could not parse release metadata for " + repo + ".";
        return false;
    }
}

bool ExtractTarXzWithSystemTar(const std::filesystem::path& archive,
                               const std::filesystem::path& destination,
                               std::string& outError) {
    outError.clear();
    std::error_code ec;
    std::filesystem::create_directories(destination, ec);

    wchar_t sysDir[MAX_PATH]{};
    GetSystemDirectoryW(sysDir, MAX_PATH);
    const std::filesystem::path tarExe = std::filesystem::path(sysDir) / L"tar.exe";
    if (!std::filesystem::is_regular_file(tarExe, ec)) {
        outError = "Windows tar.exe was not found in System32.";
        return false;
    }

    std::wstring cmd = L"\"" + tarExe.wstring() + L"\" -xf \"" + archive.wstring() +
                       L"\" -C \"" + destination.wstring() + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(tarExe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, destination.c_str(), &si, &pi)) {
        outError = "Could not launch tar.exe to extract the bot pack.";
        return false;
    }
    const DWORD wait = WaitForSingleObject(pi.hProcess, 600000);  // up to 10 min for large xz
    DWORD code = 1;
    if (wait == WAIT_OBJECT_0) {
        GetExitCodeProcess(pi.hProcess, &code);
    } else {
        TerminateProcess(pi.hProcess, 124);
        WaitForSingleObject(pi.hProcess, 2000);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (wait != WAIT_OBJECT_0 || code != 0) {
        outError = "Extracting the RLBot pack failed (tar exit " + std::to_string(code) + ").";
        return false;
    }
    return true;
}

bool SendTcpFrame(unsigned short port, const std::vector<uint8_t>& frame, int timeoutMs,
                  std::string& outError) {
    outError.clear();
    static const bool wsaReady = [] {
        WSADATA wsa{};
        return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
    }();
    if (!wsaReady) {
        outError = "Windows networking (Winsock) could not be initialized.";
        return false;
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    SOCKET sock = INVALID_SOCKET;
    while (std::chrono::steady_clock::now() < deadline) {
        sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (sock == INVALID_SOCKET) {
            outError = "Could not create TCP socket for RLBotServer.";
            return false;
        }
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = htons(port);
        if (connect(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
            break;
        }
        closesocket(sock);
        sock = INVALID_SOCKET;
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
    }
    if (sock == INVALID_SOCKET) {
        outError = "Could not connect to RLBotServer on 127.0.0.1:" + std::to_string(port) + ".";
        return false;
    }
    BOOL noDelay = TRUE;
    setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));

    size_t sentTotal = 0;
    while (sentTotal < frame.size()) {
        const int n = send(sock, reinterpret_cast<const char*>(frame.data() + sentTotal),
                           static_cast<int>(frame.size() - sentTotal), 0);
        if (n <= 0) {
            closesocket(sock);
            outError = "Failed while sending command to RLBotServer.";
            return false;
        }
        sentTotal += static_cast<size_t>(n);
    }
    // Give RLBotServer a brief moment to read the frame before closing the control socket.
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    closesocket(sock);
    return true;
}

std::vector<wchar_t> BuildServerEnvironmentWithTorch() {
    std::vector<std::filesystem::path> torchDirs;
    const auto local = LocalAppData();
    if (!local.empty()) {
        for (const auto& candidate : {
                 DefaultRLBotPackDirectory() / L"torch-archive" / L"torch" / L"lib",
                 local / L"RLBot5" / L"bots" / L"torch-archive" / L"torch" / L"lib",
             }) {
            std::error_code ec;
            if (std::filesystem::is_directory(candidate, ec)) torchDirs.push_back(candidate);
        }
    }
    if (torchDirs.empty()) return {};

    std::wstring extraPath;
    for (const auto& d : torchDirs) extraPath += L";" + d.wstring();

    LPWCH rawEnv = GetEnvironmentStringsW();
    if (!rawEnv) return {};
    std::vector<wchar_t> block;
    bool patchedPath = false;
    for (const wchar_t* p = rawEnv; *p; p += wcslen(p) + 1) {
        std::wstring entry(p);
        if (!patchedPath && entry.size() >= 5 && _wcsnicmp(entry.c_str(), L"PATH=", 5) == 0) {
            entry += extraPath;
            patchedPath = true;
        }
        block.insert(block.end(), entry.begin(), entry.end());
        block.push_back(L'\0');
    }
    FreeEnvironmentStringsW(rawEnv);
    if (!patchedPath) {
        const std::wstring entry = L"PATH=" + extraPath.substr(1);
        block.insert(block.end(), entry.begin(), entry.end());
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return block;
}

}  // namespace

const std::vector<RLBotMapOption>& RLBotMaps() {
    static const std::vector<RLBotMapOption> kMaps = {
        {"DFH Stadium", "Stadium_P"},
        {"DFH Stadium (Stormy)", "Stadium_Foggy_P"},
        {"DFH Stadium (Day)", "Stadium_Day_P"},
        {"Mannfield", "EuroStadium_P"},
        {"Mannfield (Night)", "EuroStadium_Night_P"},
        {"Champions Field", "cs_p"},
        {"Champions Field (Day)", "cs_day_p"},
        {"Beckwith Park", "Park_P"},
        {"Beckwith Park (Midnight)", "Park_Night_P"},
        {"Utopia Coliseum", "UtopiaStadium_P"},
        {"Utopia Coliseum (Dusk)", "UtopiaStadium_Dusk_P"},
        {"Wasteland", "Wasteland_s_P"},
        {"Neo Tokyo", "NeoTokyo_Standard_P"},
        {"AquaDome", "Underwater_P"},
        {"Farmstead", "farm_p"},
        {"Salty Shores", "beach_P"},
        {"Forbidden Temple", "chn_stadium_p"},
        {"Deadeye Canyon", "outlaw_p"},
        {"Dunk House (Hoops)", "HoopsStadium_P"},
        {"Core 707 (Dropshot)", "ShatterShot_P"},
    };
    return kMaps;
}

std::filesystem::path DefaultRLBotPackDirectory() {
    const auto local = LocalAppData();
    return local.empty() ? std::filesystem::path{} : (local / L"RocketSwapRS" / L"RLBot" / L"BotPack");
}

std::filesystem::path FindRLBotServerExecutable() {
    const auto local = LocalAppData();
    if (local.empty()) return {};
    std::error_code ec;
    for (const auto& candidate : {
             local / L"RocketSwapRS" / L"Tools" / L"rlbot" / L"RLBotServer.exe",
             local / L"RLBot5" / L"RLBotServer.exe",
         }) {
        if (std::filesystem::is_regular_file(candidate, ec)) return candidate;
    }
    return {};
}

bool VerifyRLBotFileSha256(const std::filesystem::path& filePath,
                           std::string_view expectedSha256Hex,
                           std::string& outError) {
    outError.clear();
    const std::string actual = update::Sha256FileHex(filePath);
    if (actual.empty()) {
        outError = "Could not hash downloaded RLBotServer.exe for verification.";
        return false;
    }
    if (actual != expectedSha256Hex) {
        outError = "Downloaded RLBotServer.exe failed SHA-256 verification and was rejected.";
        return false;
    }
    return true;
}

bool DownloadRLBotServer(std::filesystem::path& outExecutable,
                         std::string& outError,
                         const RLBotProgressCallback& onProgress) {
    outExecutable.clear();
    outError.clear();
    const auto local = LocalAppData();
    if (local.empty()) {
        outError = "Could not locate %LOCALAPPDATA% for RLBot storage.";
        return false;
    }
    const auto stamp = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const auto tmpExe = std::filesystem::temp_directory_path() /
                        (L"rs-rlbot-server-" + std::to_wstring(stamp) + L".exe");
    if (!DownloadHttpsToFile(Utf8ToWide(kRLBotServerUrl), tmpExe, 32 * 1024 * 1024, outError,
                             onProgress, "Downloading RLBotServer " + std::string(kRLBotServerVersion) + "...")) {
        return false;
    }
    if (!VerifyRLBotFileSha256(tmpExe, kPinnedRLBotServerSha256, outError)) {
        std::error_code ec;
        std::filesystem::remove(tmpExe, ec);
        return false;
    }
    const auto destDir = local / L"RocketSwapRS" / L"Tools" / L"rlbot";
    std::error_code ec;
    std::filesystem::create_directories(destDir, ec);
    const auto destExe = destDir / L"RLBotServer.exe";
    if (!MoveFileExW(tmpExe.c_str(), destExe.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH)) {
        std::filesystem::remove(tmpExe, ec);
        outError = "Could not install RLBotServer.exe into %LOCALAPPDATA%\\RocketSwapRS\\Tools\\rlbot.";
        return false;
    }
    outExecutable = destExe;
    return true;
}

bool DownloadOfficialBotPack(std::string& outError,
                             const RLBotProgressCallback& onProgress,
                             const std::atomic<bool>* cancel) {
    outError.clear();
    const auto dest = DefaultRLBotPackDirectory();
    if (dest.empty()) {
        outError = "Could not locate %LOCALAPPDATA% for BotPack storage.";
        return false;
    }

    struct RepoPack { const char* repo; const char* label; };
    const RepoPack packs[] = {
        {"RLBot/botpack", "RLBotPack"},
        {"VirxEC/pytorch-archive", "PyTorch runtime"},
    };
    const auto stamp = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count());

    for (size_t i = 0; i < 2; ++i) {
        if (cancel && cancel->load()) { outError = "Download canceled."; return false; }
        std::string url;
        if (onProgress) onProgress({static_cast<float>(i) * 0.5f, std::string("Checking latest ") + packs[i].label + "..."});
        if (!FetchReleaseAssetUrl(packs[i].repo, "botpack_x86_64-windows.tar.xz", url, outError)) {
            return false;
        }
        const auto tmpArchive = std::filesystem::temp_directory_path() /
                                (L"rs-rlbot-pack-" + std::to_wstring(stamp) + L"-" + std::to_wstring(i) + L".tar.xz");
        auto subProgress = [&](const RLBotProgress& p) {
            if (onProgress) {
                onProgress({static_cast<float>(i) * 0.5f + p.fraction * 0.4f, p.stage});
            }
        };
        if (!DownloadHttpsToFile(Utf8ToWide(url), tmpArchive, 2ULL * 1024 * 1024 * 1024, outError,
                                 subProgress, std::string("Downloading ") + packs[i].label + "...", cancel)) {
            return false;
        }
        if (onProgress) onProgress({static_cast<float>(i) * 0.5f + 0.42f, std::string("Extracting ") + packs[i].label + "..."});
        const bool extracted = ExtractTarXzWithSystemTar(tmpArchive, dest, outError);
        std::error_code ec;
        std::filesystem::remove(tmpArchive, ec);
        if (!extracted) return false;
    }
    if (onProgress) onProgress({1.0f, "BotPack installed."});
    return true;
}

std::filesystem::path CustomRLBotPathsFile() {
    const auto local = LocalAppData();
    if (local.empty()) return {};
    return local / L"RocketSwapRS" / L"RLBot" / L"custom_paths.txt";
}

namespace {

std::string PathToUtf8(const std::filesystem::path& p) {
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::string NormalizePathKey(const std::filesystem::path& p) {
    std::error_code ec;
    auto norm = std::filesystem::weakly_canonical(p, ec);
    if (ec) norm = p.lexically_normal();
    std::string s = PathToUtf8(norm);
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    while (s.size() > 3 && (s.back() == '\\' || s.back() == '/')) s.pop_back();
    return s;
}

bool SaveCustomRLBotPathsTo(const std::filesystem::path& file,
                            const std::vector<std::filesystem::path>& paths) {
    if (file.empty()) return false;
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    for (const auto& p : paths) {
        out << PathToUtf8(p) << "\n";
    }
    return out.good();
}

}  // namespace

std::vector<std::filesystem::path> LoadCustomRLBotPaths(const std::filesystem::path& storeFile) {
    const auto file = storeFile.empty() ? CustomRLBotPathsFile() : storeFile;
    std::vector<std::filesystem::path> paths;
    if (file.empty()) return paths;
    std::ifstream in(file, std::ios::binary);
    if (!in) return paths;

    std::unordered_set<std::string> seen;
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) {
            line.pop_back();
        }
        size_t start = 0;
        while (start < line.size() && line[start] == ' ') ++start;
        if (start >= line.size()) continue;
        std::filesystem::path p(Utf8ToWide(line.substr(start)));
        const std::string key = NormalizePathKey(p);
        if (seen.insert(key).second) paths.push_back(std::move(p));
    }
    return paths;
}

bool AddCustomRLBotPath(const std::filesystem::path& path,
                        int& outBotsFound,
                        std::string& outError,
                        const std::filesystem::path& storeFile) {
    outBotsFound = 0;
    outError.clear();
    if (path.empty()) {
        outError = "Select a bot folder or bot.toml file.";
        return false;
    }
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        outError = "That path does not exist.";
        return false;
    }
    if (std::filesystem::is_regular_file(path, ec)) {
        RLBotBotEntry parsed;
        if (!ParseBotToml(path, parsed)) {
            outError = "The selected file is not a valid RLBot v5 bot.toml config.";
            return false;
        }
        outBotsFound = 1;
    } else if (std::filesystem::is_directory(path, ec)) {
        outBotsFound = static_cast<int>(ScanBotDirectory(path).size());
    } else {
        outError = "Unsupported path type.";
        return false;
    }

    const auto file = storeFile.empty() ? CustomRLBotPathsFile() : storeFile;
    auto paths = LoadCustomRLBotPaths(file);
    const std::string targetKey = NormalizePathKey(path);
    for (const auto& existing : paths) {
        if (NormalizePathKey(existing) == targetKey) {
            return true;  // Already saved
        }
    }
    paths.push_back(path);
    if (!SaveCustomRLBotPathsTo(file, paths)) {
        outError = "Could not save custom bot path.";
        return false;
    }
    return true;
}

bool RemoveCustomRLBotPath(const std::filesystem::path& path,
                           const std::filesystem::path& storeFile) {
    const auto file = storeFile.empty() ? CustomRLBotPathsFile() : storeFile;
    auto paths = LoadCustomRLBotPaths(file);
    const std::string targetKey = NormalizePathKey(path);
    const auto prevSize = paths.size();
    paths.erase(std::remove_if(paths.begin(), paths.end(), [&](const std::filesystem::path& p) {
                    return NormalizePathKey(p) == targetKey;
                }),
                paths.end());
    if (paths.size() == prevSize) return false;
    return SaveCustomRLBotPathsTo(file, paths);
}

std::vector<RLBotBotEntry> DiscoverInstalledBots(const std::filesystem::path& extraFolder) {
    std::vector<RLBotBotEntry> result;
    std::unordered_set<std::string> seen;

    auto appendBot = [&](RLBotBotEntry&& bot, bool isCustom) {
        bot.isCustom = isCustom;
        if (seen.insert(bot.id).second) {
            result.push_back(std::move(bot));
        }
    };

    // 1. User-added custom bot.toml files and folders first (so custom overrides win)
    for (const auto& customPath : LoadCustomRLBotPaths()) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(customPath, ec)) {
            RLBotBotEntry entry;
            if (ParseBotToml(customPath, entry)) {
                appendBot(std::move(entry), true);
            }
        } else if (std::filesystem::is_directory(customPath, ec)) {
            for (auto& bot : ScanBotDirectory(customPath)) {
                appendBot(std::move(bot), true);
            }
        }
    }

    // 2. Official BotPack + existing RLBot5 installation + optional extra folder
    std::vector<std::filesystem::path> roots;
    const auto packDir = DefaultRLBotPackDirectory();
    if (!packDir.empty()) roots.push_back(packDir);
    const auto local = LocalAppData();
    if (!local.empty()) roots.push_back(local / L"RLBot5" / L"bots");
    if (!extraFolder.empty()) roots.push_back(extraFolder);

    for (const auto& root : roots) {
        for (auto& bot : ScanBotDirectory(root)) {
            appendBot(std::move(bot), false);
        }
    }
    std::sort(result.begin(), result.end(), [](const RLBotBotEntry& a, const RLBotBotEntry& b) {
        return a.name < b.name;
    });
    return result;
}

RLBotRunner& RLBotRunner::Instance() {
    static RLBotRunner runner;
    return runner;
}

RLBotRunner::~RLBotRunner() {
    std::string ignored;
    StopMatch(ignored);
}

bool RLBotRunner::IsServerRunning() const {
    std::lock_guard lock(mutex_);
    if (!serverProcess_) return false;
    return WaitForSingleObject(static_cast<HANDLE>(serverProcess_), 0) == WAIT_TIMEOUT;
}

bool RLBotRunner::StartMatch(const RLBotMatchConfig& config, std::string& outError) {
    outError.clear();
    if (config.players.empty()) {
        outError = "Add at least one player or bot to Blue or Orange before starting.";
        return false;
    }
    const auto serverExe = FindRLBotServerExecutable();
    if (serverExe.empty()) {
        outError = "RLBotServer.exe is not installed yet. Click Install RLBot Engine first.";
        return false;
    }

    const auto rlbotDir = LocalAppData() / L"RocketSwapRS" / L"RLBot";
    std::error_code ec;
    std::filesystem::create_directories(rlbotDir, ec);
    const auto matchTomlPath = rlbotDir / L"current_match.toml";
    {
        std::ofstream out(matchTomlPath, std::ios::binary | std::ios::trunc);
        out << BuildMatchToml(config);
        out.flush();
        if (!out) {
            outError = "Could not write match configuration file.";
            return false;
        }
    }

    {
        std::lock_guard lock(mutex_);
        const bool alive = serverProcess_ &&
                           WaitForSingleObject(static_cast<HANDLE>(serverProcess_), 0) == WAIT_TIMEOUT;
        if (!alive) {
            if (serverProcess_) {
                CloseHandle(static_cast<HANDLE>(serverProcess_));
                serverProcess_ = nullptr;
            }
            std::wstring cmd = L"\"" + serverExe.wstring() + L"\" " + std::to_wstring(port_);
            STARTUPINFOW si{};
            si.cb = sizeof(si);
            si.dwFlags = STARTF_USESHOWWINDOW;
            si.wShowWindow = SW_HIDE;
            PROCESS_INFORMATION pi{};
            auto envBlock = BuildServerEnvironmentWithTorch();
            const DWORD flags = CREATE_NO_WINDOW | (envBlock.empty() ? 0u : CREATE_UNICODE_ENVIRONMENT);
            if (!CreateProcessW(serverExe.c_str(), cmd.data(), nullptr, nullptr, FALSE, flags,
                                envBlock.empty() ? nullptr : envBlock.data(),
                                serverExe.parent_path().c_str(), &si, &pi)) {
                outError = "Could not start RLBotServer.exe (Windows error " + std::to_string(GetLastError()) + ").";
                return false;
            }
            CloseHandle(pi.hThread);
            serverProcess_ = pi.hProcess;
        }
    }

    const auto u8Path = matchTomlPath.u8string();
    const auto frame = EncodeRLBotStartCommand(
        std::string(reinterpret_cast<const char*>(u8Path.data()), u8Path.size()));
    return SendTcpFrame(port_, frame, 10000, outError);
}

bool RLBotRunner::StopMatch(std::string& outError) {
    outError.clear();
    HANDLE proc = nullptr;
    {
        std::lock_guard lock(mutex_);
        proc = static_cast<HANDLE>(serverProcess_);
    }
    if (proc && WaitForSingleObject(proc, 0) == WAIT_TIMEOUT) {
        std::string ignored;
        SendTcpFrame(port_, EncodeRLBotStopCommand(true), 1500, ignored);
        if (WaitForSingleObject(proc, 3000) != WAIT_OBJECT_0) {
            TerminateProcess(proc, 0);
            WaitForSingleObject(proc, 2000);
        }
    }
    std::lock_guard lock(mutex_);
    if (serverProcess_) {
        CloseHandle(static_cast<HANDLE>(serverProcess_));
        serverProcess_ = nullptr;
    }
    return true;
}

}  // namespace rs::backend
