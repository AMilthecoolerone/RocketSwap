#include "app/SpecialTitles.h"
#include "app/ProjectLinks.h"
#include "app/SpecialTitleRoster.h"
#include "app/UpdateService.h"
#include "update/UpdateSignature.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <dpapi.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <winhttp.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

namespace rs::app {
namespace {

using Json = nlohmann::json;

std::filesystem::path Root() {
    wchar_t local[32768]{};
    const DWORD size = GetEnvironmentVariableW(L"LOCALAPPDATA", local, 32768);
    if (!size || size >= 32768) throw std::runtime_error("Local settings unavailable");
    return std::filesystem::path(local) / L"RocketSwapRS" / L"DeveloperTitles";
}

long long NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

void WriteAtomic(const std::filesystem::path& path, const std::string& bytes) {
    std::filesystem::create_directories(path.parent_path());
    auto stage = path;
    stage += L".stage";
    {
        std::ofstream out(stage, std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        out.close();
        if (!out) throw std::runtime_error("Settings write failed");
    }
    for (int attempt = 0; !MoveFileExW(stage.c_str(), path.c_str(),
                                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH); ++attempt) {
        const DWORD err = GetLastError();
        if (attempt >= 50 || (err != ERROR_SHARING_VIOLATION && err != ERROR_ACCESS_DENIED && err != ERROR_LOCK_VIOLATION)) {
            std::error_code ignored;
            std::filesystem::remove(stage, ignored);
            throw std::runtime_error("Settings publish failed");
        }
        Sleep(10);
    }
}

void WriteJson(const std::filesystem::path& path, const Json& value) {
    WriteAtomic(path, value.dump());
}

void SaveChoice(const SpecialTitleChoice& choice) {
    WriteJson(Root() / L"selection.json", Json{{"selectedTitle", choice.selected}, {"wornKey", choice.worn}});
}

Json ReadJson(const std::filesystem::path& path) {
    std::error_code ec;
    if (std::filesystem::file_size(path, ec) > 131072 || ec) return Json::object();
    std::ifstream in(path, std::ios::binary);
    return Json::parse(in);
}

// A full title list is about 1 MB, or 2 MB with the longest titles.
constexpr size_t kMaxReplyBytes = 4 * 1024 * 1024;

// Every request to the server is billed, so a game reads the list from a plain
// file and asks the server rarely. The server lists a shown title for 10 minutes,
// which outlasts two of these plus the age of the file.
constexpr long long kListEveryMs = 3 * 60 * 1000;
constexpr long long kRenewTitleEveryMs = 3 * 60 * 1000;
constexpr long long kLookForWebsiteChoiceEveryMs = 5 * 60 * 1000;
constexpr long long kRetryMs = 60 * 1000;

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

bool SaveProtectedToken(const std::string& token) {
    try {
        if (token.empty()) {
            std::error_code ec;
            std::filesystem::remove(Root() / L"role-sync.bin", ec);
            return true;
        }
        DATA_BLOB input{static_cast<DWORD>(token.size()),
                        reinterpret_cast<BYTE*>(const_cast<char*>(token.data()))};
        DATA_BLOB output{};
        if (!CryptProtectData(&input, L"RocketSwap role sync", nullptr, nullptr, nullptr,
                              CRYPTPROTECT_UI_FORBIDDEN, &output)) {
            return false;
        }
        std::string encrypted(reinterpret_cast<const char*>(output.pbData), output.cbData);
        LocalFree(output.pbData);
        WriteAtomic(Root() / L"role-sync.bin", encrypted);
        return true;
    } catch (...) {
        return false;
    }
}

std::string LoadProtectedToken() {
    try {
        const auto path = Root() / L"role-sync.bin";
        std::error_code ec;
        const auto size = std::filesystem::file_size(path, ec);
        if (ec || size == 0 || size > 16384) return {};
        std::ifstream in(path, std::ios::binary);
        std::string encrypted(static_cast<size_t>(size), '\0');
        in.read(encrypted.data(), static_cast<std::streamsize>(size));
        if (!in) return {};
        DATA_BLOB input{static_cast<DWORD>(encrypted.size()),
                        reinterpret_cast<BYTE*>(encrypted.data())};
        DATA_BLOB output{};
        if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr,
                                CRYPTPROTECT_UI_FORBIDDEN, &output)) {
            return {};
        }
        std::string token(reinterpret_cast<const char*>(output.pbData), output.cbData);
        SecureZeroMemory(output.pbData, output.cbData);
        LocalFree(output.pbData);
        return token;
    } catch (...) {
        return {};
    }
}

std::string RandomNonceHex() {
    std::array<unsigned char, 16> bytes{};
    if (BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()),
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) {
        return {};
    }
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(32, '0');
    for (size_t i = 0; i < bytes.size(); ++i) {
        out[2 * i] = kHex[bytes[i] >> 4];
        out[2 * i + 1] = kHex[bytes[i] & 0x0F];
    }
    return out;
}

std::string UrlDecode(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size()) {
            auto hex = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            const int hi = hex(text[i + 1]);
            const int lo = hex(text[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(text[i] == '+' ? ' ' : text[i]);
    }
    return out;
}

std::string QueryParam(std::string_view query, std::string_view name) {
    size_t pos = 0;
    while (pos < query.size()) {
        const size_t amp = query.find('&', pos);
        const std::string_view pair = query.substr(pos, amp == std::string_view::npos ? std::string_view::npos : amp - pos);
        const size_t eq = pair.find('=');
        if (eq != std::string_view::npos && pair.substr(0, eq) == name) {
            return UrlDecode(pair.substr(eq + 1));
        }
        if (amp == std::string_view::npos) break;
        pos = amp + 1;
    }
    return {};
}

struct HttpResponse {
    int status = 0;
    std::string body;
    long long dateMs = 0;  // The reply's Date header, or 0.
};

long long ReplyDateMs(HINTERNET request) {
    SYSTEMTIME date{};
    DWORD size = sizeof(date);
    FILETIME file{};
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_DATE | WINHTTP_QUERY_FLAG_SYSTEMTIME, WINHTTP_HEADER_NAME_BY_INDEX,
                             &date, &size, WINHTTP_NO_HEADER_INDEX) || !SystemTimeToFileTime(&date, &file)) {
        return 0;
    }
    const auto ticks = (static_cast<long long>(file.dwHighDateTime) << 32) | file.dwLowDateTime;
    return ticks / 10000 - 11644473600000LL;  // From 1601 to 1970.
}

HttpResponse SendTo(const char* address, const wchar_t* method, const std::wstring& path,
                    const std::string& body, const std::string& bearer) {
    HttpResponse res;
    const std::wstring baseUrl = Utf8ToWide(address);
    URL_COMPONENTSW parts{};
    parts.dwStructSize = sizeof(parts);
    wchar_t host[256]{};
    parts.lpszHostName = host;
    parts.dwHostNameLength = 256;
    if (!WinHttpCrackUrl(baseUrl.c_str(), 0, 0, &parts)) return res;

    // The real version, so the server can tell which titles this app knows.
    const std::wstring agent = L"RocketSwap/" + Utf8ToWide(UpdateService::CurrentVersion());
    HINTERNET session = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) return res;
    WinHttpSetTimeouts(session, 8000, 8000, 10000, 10000);
    // Makes a long title list about 6 times smaller to download.
    DWORD unpack = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(session, WINHTTP_OPTION_DECOMPRESSION, &unpack, sizeof(unpack));
    HINTERNET conn = WinHttpConnect(session, host, parts.nPort, 0);
    if (!conn) { WinHttpCloseHandle(session); return res; }
    const DWORD flags = parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET req = WinHttpOpenRequest(conn, method, path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!req) { WinHttpCloseHandle(conn); WinHttpCloseHandle(session); return res; }

    std::wstring headers;
    if (!body.empty()) headers += L"Content-Type: application/json; charset=utf-8\r\n";
    if (!bearer.empty()) headers += L"Authorization: Bearer " + Utf8ToWide(bearer) + L"\r\n";

    BOOL ok = WinHttpSendRequest(
        req,
        headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
        headers.empty() ? 0 : static_cast<DWORD>(headers.size()),
        body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
        static_cast<DWORD>(body.size()),
        static_cast<DWORD>(body.size()),
        0);
    if (ok && WinHttpReceiveResponse(req, nullptr)) {
        DWORD code = 0, codeSize = sizeof(code);
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &code, &codeSize, WINHTTP_NO_HEADER_INDEX)) {
            res.status = static_cast<int>(code);
        }
        res.dateMs = ReplyDateMs(req);
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(req, &avail) && avail > 0 && res.body.size() < kMaxReplyBytes) {
            const DWORD chunk = std::min<DWORD>(avail, 16384);
            const size_t prev = res.body.size();
            res.body.resize(prev + chunk);
            DWORD read = 0;
            if (!WinHttpReadData(req, res.body.data() + prev, chunk, &read)) break;
            res.body.resize(prev + read);
        }
    }
    WinHttpCloseHandle(req);
    WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session);
    return res;
}

HttpResponse HttpRequest(const wchar_t* method, const std::wstring& path,
                         const std::string& body = {}, const std::string& bearer = {}) {
    return SendTo(ROCKETSWAP_TITLES_API_URL, method, path, body, bearer);
}

// Takes no sign-in token, so none can ever reach the address of the file.
HttpResponse DownloadTitleFile() {
    static constexpr std::string_view url = ROCKETSWAP_TITLES_FILE_URL;
    static constexpr size_t path = url.find('/', url.find("://") + 3);
    static_assert(path != std::string_view::npos);
    return SendTo(ROCKETSWAP_TITLES_FILE_URL, L"GET", Utf8ToWide(std::string(url.substr(path))), {}, {});
}

std::string BridgeProblem() {
    try {
        const auto prepared = ReadJson(Root() / L"prepare-status.json");
        if (prepared.is_object() && !prepared.value("supported", true)) {
            const auto pkg = prepared.value("package", std::string{});
            if (pkg.size() <= 64 && pkg.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.") == std::string::npos) {
                return "Special titles are unavailable for this Rocket League version (" +
                       (pkg.empty() ? std::string{"unsupported package"} : pkg) + ").";
            }
        }
    } catch (...) {}
    try {
        const auto value = ReadJson(Root() / L"bridge-status.json");
        if (!value.is_object() || value.value("listenerReady", true)) return {};
        const auto observed = value.value("observedAtMs", 0LL);
        if (observed > NowMs() + 1000 || NowMs() - observed > 30000) return {};
        const int code = value.value("winerror", 0) ? value.value("winerror", 0) : value.value("errno", 0);
        const auto port = std::to_string(value.value("port", 0));
        if (code == 10013) return "Special titles could not start: Windows reserved local port " + port + " (error 10013).";
        if (code == 10048) return "Special titles could not start: another app is using local port " + port + " (error 10048).";
        return "Special titles could not start on local port " + port + " (error " + std::to_string(code) + ").";
    } catch (...) {
        return {};
    }
}

std::string ConnectedGame() {
    try {
        const auto value = ReadJson(Root() / L"connected-game.json");
        const auto observed = value.value("observedAtMs", 0LL);
        if (observed > NowMs() + 1000 || NowMs() - observed > 15000) return {};
        const DWORD pid = value.value("gameProcessId", 0u);
        if (!pid) return {};
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE) return {};
        PROCESSENTRY32W entry{sizeof(entry)};
        bool found = false;
        if (Process32FirstW(snap, &entry)) {
            do {
                if (entry.th32ProcessID == pid && _wcsicmp(entry.szExeFile, L"RocketLeague.exe") == 0) {
                    found = true;
                    break;
                }
            } while (Process32NextW(snap, &entry));
        }
        CloseHandle(snap);
        return found ? NormalizePrimaryId(value.value("primaryId", std::string{})) : std::string{};
    } catch (...) {
        return {};
    }
}

enum class ListSource { File, Server };
enum class ListResult { Failed, Older, Saved };

// Downloads the signed list and saves it for the game, unless the game already
// has a newer one. listSignedAtMs is when the server signed the list the game has.
ListResult ReadTitleList(ListSource source, long long& listSignedAtMs, Json& roster) {
    try {
        const auto res = source == ListSource::File ? DownloadTitleFile() : HttpRequest(L"GET", L"/titles/roster/v4");
        if (res.status != 200) return ListResult::Failed;
        const auto envelope = Json::parse(res.body);
        if (!envelope.value("success", false)) return ListResult::Failed;
        const auto payload = envelope.value("payload", std::string{});
        const auto signature = envelope.value("signature", std::string{});
        if (payload.empty() || signature.empty()) return ListResult::Failed;

        const auto verification = update::VerifySignedBytes(
            update::kSpecialTitlesRosterFormat, payload, signature, update::EmbeddedRosterPublicKeys());
        if (!verification.valid) return ListResult::Failed;

        const auto document = Json::parse(payload);
        const auto signedAt = document.value("fetchedAtMs", 0LL);
        const auto age = source == ListSource::File ? TitleFileAgeMs(res.dateMs, signedAt) : std::optional{0LL};
        if (!age) return ListResult::Failed;
        const auto fetched = NowMs();
        auto entries = ReadSpecialTitleRoster(document, fetched, *age);
        if (!entries) return ListResult::Failed;
        if (signedAt < listSignedAtMs) return ListResult::Older;
        // The game's helper compares fetchedAtMs with this PC's clock, so it is never the server's time.
        WriteJson(Root() / L"roster.json", Json{{"protocol", document.at("protocol")}, {"fetchedAtMs", fetched}, {"roster", *entries}});
        listSignedAtMs = signedAt;
        roster = std::move(*entries);
        return ListResult::Saved;
    } catch (...) {
        return ListResult::Failed;
    }
}

}  // namespace

SpecialTitles& SpecialTitles::Instance() {
    static SpecialTitles service;
    return service;
}

SpecialTitles::~SpecialTitles() { Stop(); }

void SpecialTitles::Start() {
    Stop();
    {
        std::lock_guard lock(mutex_);
        stopping_ = false;
        token_ = LoadProtectedToken();
        status_ = {};
        status_.synced = !token_.empty();
        choice_ = {};
        try {
            const auto saved = ReadJson(Root() / L"selection.json");
            if (saved.is_object() && saved.contains("selectedTitle")) {
                choice_.saved = true;
                const auto selected = saved.value("selectedTitle", std::string{});
                const auto worn = saved.value("wornKey", std::string{});
                // The first sync drops it if the player doesn't own it anymore.
                if (ValidTitleKey(selected)) choice_.selected = selected;
                if (ValidTitleKey(worn)) choice_.worn = worn;
            }
        } catch (...) {}
        status_.selectedTitle = choice_.selected;
        refreshRequested_ = !token_.empty();
        changed_ = true;
    }
    worker_ = std::thread(&SpecialTitles::Run, this);
}

void SpecialTitles::Stop() {
    CancelDiscordSync();
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
        wake_.notify_all();
    }
    if (worker_.joinable()) worker_.join();
}

SpecialTitlesStatus SpecialTitles::Status() {
    std::lock_guard lock(mutex_);
    return status_;
}

bool SpecialTitles::BeginDiscordSync() {
    CancelDiscordSync();
    const std::string nonce = RandomNonceHex();
    if (nonce.empty()) return false;

    SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == INVALID_SOCKET) return false;

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || listen(sock, 2) != 0) {
        closesocket(sock);
        return false;
    }
    int addrLen = sizeof(addr);
    if (getsockname(sock, reinterpret_cast<sockaddr*>(&addr), &addrLen) != 0) {
        closesocket(sock);
        return false;
    }
    const unsigned short port = ntohs(addr.sin_port);

    const std::string url = std::string(ROCKETSWAP_TITLES_API_URL) +
                            "/titles/auth/start?port=" + std::to_string(port) + "&nonce=" + nonce;
    const auto opened = reinterpret_cast<INT_PTR>(ShellExecuteW(
        nullptr, L"open", Utf8ToWide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    if (opened <= 32) {
        closesocket(sock);
        std::lock_guard lock(mutex_);
        status_.message = "Could not open your browser for Discord sign-in.";
        return false;
    }

    oauthCancel_.store(false);
    {
        std::lock_guard lock(mutex_);
        status_.syncing = true;
        status_.message = "Finish signing in with Discord in your browser...";
    }
    oauthThread_ = std::thread(&SpecialTitles::RunOAuthLoopback, this, port, nonce,
                               static_cast<uintptr_t>(sock));
    return true;
}

void SpecialTitles::CancelDiscordSync() {
    oauthCancel_.store(true);
    if (oauthThread_.joinable()) oauthThread_.join();
    std::lock_guard lock(mutex_);
    if (status_.syncing) {
        status_.syncing = false;
        status_.message.clear();
    }
}

void SpecialTitles::RunOAuthLoopback(unsigned short /*port*/, std::string nonce, uintptr_t listenSocket) {
    SOCKET sock = static_cast<SOCKET>(listenSocket);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(3);
    std::string receivedToken;

    while (!oauthCancel_.load() && std::chrono::steady_clock::now() < deadline) {
        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(sock, &readSet);
        timeval tv{0, 250000};
        const int ready = select(0, &readSet, nullptr, nullptr, &tv);
        if (ready <= 0) continue;

        SOCKET client = accept(sock, nullptr, nullptr);
        if (client == INVALID_SOCKET) continue;
        DWORD timeoutMs = 2000;
        setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));

        char buf[4096]{};
        const int n = recv(client, buf, sizeof(buf) - 1, 0);
        bool ok = false;
        if (n > 0) {
            std::string_view req(buf, static_cast<size_t>(n));
            const size_t sp1 = req.find(' ');
            const size_t sp2 = sp1 == std::string_view::npos ? std::string_view::npos : req.find(' ', sp1 + 1);
            if (sp1 != std::string_view::npos && sp2 != std::string_view::npos) {
                const std::string_view target = req.substr(sp1 + 1, sp2 - sp1 - 1);
                const size_t q = target.find('?');
                if (target.starts_with("/callback") && q != std::string_view::npos) {
                    const std::string_view query = target.substr(q + 1);
                    const std::string gotNonce = QueryParam(query, "nonce");
                    const std::string gotToken = QueryParam(query, "token");
                    if (gotNonce == nonce && !gotToken.empty() && gotToken.size() <= 4096) {
                        receivedToken = gotToken;
                        ok = true;
                    }
                }
            }
        }
        const std::string html = ok
            ? "<!doctype html><html><body style='font-family:Segoe UI,sans-serif;background:#0e1117;color:#f1f5f9;display:flex;align-items:center;justify-content:center;height:100vh;margin:0'><div style='text-align:center'><h2>Discord connected</h2><p>You can close this tab and return to RocketSwap.</p></div></body></html>"
            : "<!doctype html><html><body style='font-family:Segoe UI,sans-serif;background:#0e1117;color:#f1f5f9;display:flex;align-items:center;justify-content:center;height:100vh;margin:0'><div style='text-align:center'><h2>Discord did not connect</h2><p>Return to RocketSwap and try again.</p></div></body></html>";
        const std::string resp = "HTTP/1.1 " + std::string(ok ? "200 OK" : "400 Bad Request") +
                                 "\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\nContent-Length: " +
                                 std::to_string(html.size()) + "\r\n\r\n" + html;
        send(client, resp.data(), static_cast<int>(resp.size()), 0);
        closesocket(client);
        if (ok) break;
    }
    closesocket(sock);

    std::lock_guard lock(mutex_);
    status_.syncing = false;
    if (!receivedToken.empty()) {
        SaveProtectedToken(receivedToken);
        token_ = std::move(receivedToken);
        status_.synced = true;
        status_.message = "Checking your titles...";
        refreshRequested_ = true;
        changed_ = true;
        wake_.notify_all();
    } else if (!oauthCancel_.load()) {
        status_.message = "Discord sign-in timed out. Try again.";
    }
}

void SpecialTitles::RefreshRoles() {
    std::lock_guard lock(mutex_);
    if (token_.empty()) return;
    refreshRequested_ = true;
    changed_ = true;
    wake_.notify_all();
}

bool SpecialTitles::SelectTitle(const std::string& key) {
    std::lock_guard lock(mutex_);
    if (!key.empty() && std::none_of(status_.titles.begin(), status_.titles.end(),
                                     [&](const auto& t) { return t.key == key; })) {
        return false;
    }
    auto next = choice_;
    next.selected = key;
    next.saved = true;
    next.picked = key;
    try {
        SaveChoice(next);
    } catch (...) {
        status_.message = "Could not save your title choice.";
        return false;
    }
    choice_ = std::move(next);
    status_.selectedTitle = key;
    status_.active = false;
    changed_ = true;
    wake_.notify_all();
    return true;
}

void SpecialTitles::Disconnect() {
    CancelDiscordSync();
    std::string oldToken;
    {
        std::lock_guard lock(mutex_);
        oldToken = token_;
        token_.clear();
        status_.synced = false;
        status_.discordId.clear();
        status_.username.clear();
        status_.titles.clear();
        status_.selectedTitle.clear();
        status_.active = false;
        status_.message = "Discord disconnected.";
        choice_ = {};
        changed_ = true;
        wake_.notify_all();
    }
    SaveProtectedToken({});
    try {
        std::error_code ec;
        std::filesystem::remove(Root() / L"selection.json", ec);
    } catch (...) {}
    if (!oldToken.empty()) {
        std::thread([t = std::move(oldToken)] {
            HttpRequest(L"POST", L"/titles/sync",
                        Json{{"action", "sync"}, {"enabled", false}}.dump(), t);
        }).detach();
    }
}

void SpecialTitles::Run() {
    auto clearRoster = [] {
        try {
            WriteJson(Root() / L"roster.json",
                      Json{{"protocol", 2}, {"fetchedAtMs", NowMs()}, {"roster", Json::array()}});
        } catch (...) {}
    };

    long long nextRosterTick = 0;
    long long nextSyncTick = 0;
    long long nextBridgeTick = 0;
    std::string previousGame;
    bool published = false;
    std::string publishedToken;
    std::string shownTitle;       // The player's own title as last sent to the server.
    int ownTitleChecks = 0;       // How often to ask the server until its list agrees.
    long long listSignedAtMs = 0; // When the server signed the list the game has.

    for (;;) {
        bool stop = false, changed = false, refresh = false;
        std::string token, selected;
        std::optional<std::string> picked;
        {
            std::unique_lock lock(mutex_);
            wake_.wait_for(lock, std::chrono::seconds(1),
                           [&] { return stopping_ || changed_ || refreshRequested_; });
            stop = stopping_;
            changed = changed_;
            refresh = refreshRequested_;
            changed_ = false;
            refreshRequested_ = false;
            token = token_;
            selected = status_.selectedTitle;
            picked = choice_.picked;
        }

        const long long tick = static_cast<long long>(GetTickCount64());
        if (!stop && tick >= nextBridgeTick) {
            nextBridgeTick = tick + 5000;
            auto problem = BridgeProblem();
            std::lock_guard lock(mutex_);
            status_.bridgeProblem = std::move(problem);
        }

        const std::string gameId = stop ? std::string{} : ConnectedGame();
        const bool gameChanged = gameId != previousGame;
        if (gameChanged) {
            previousGame = gameId;
            nextRosterTick = 0;
            nextSyncTick = 0;
            shownTitle.clear();
            ownTitleChecks = 0;
            if (gameId.empty()) {
                clearRoster();
                listSignedAtMs = 0;
            }
        }

        // 1. Optional publisher heartbeat / title refresh (only when Discord is connected).
        const bool wantPublish = !stop && !token.empty() && !gameId.empty() && !selected.empty();
        const bool needWithdraw = published && !wantPublish && !publishedToken.empty();
        const bool needSync = refresh || needWithdraw ||
                              (!stop && !token.empty() && (changed || gameChanged ||
                                  ((!gameId.empty() || picked) && tick >= nextSyncTick)));

        if (needSync) {
            const std::string useToken = needWithdraw && token.empty() ? publishedToken : token;
            if (!useToken.empty()) {
                Json req;
                if (wantPublish || needWithdraw) {
                    req = {{"action", "sync"}, {"enabled", wantPublish}, {"titleKey", selected}};
                    if (wantPublish) {
                        req["primaryId"] = gameId;
                        req["autoRegister"] = true;
                    }
                    published = wantPublish;
                    publishedToken = wantPublish ? useToken : std::string{};
                } else {
                    req = {{"action", "status"}};
                }
                // Protocol 4: title text, and titles that need no Discord role.
                req["protocol"] = 4;
                req["refresh"] = refresh;
                if (token.empty()) picked.reset();
                if (picked) req["picked"] = *picked;
                // While Off, only look now and then for a title chosen on the website.
                nextSyncTick = tick + (wantPublish ? kRenewTitleEveryMs : kLookForWebsiteChoiceEveryMs);
                const auto res = HttpRequest(L"POST", L"/titles/sync", req.dump(), useToken);
                // Not answered.
                if (res.status == 0 || res.status == 429 || res.status >= 500) nextSyncTick = tick + kRetryMs;
                if (res.status == 401) {
                    SaveProtectedToken({});
                    std::lock_guard lock(mutex_);
                    if (token_ == useToken) {
                        token_.clear();
                        status_.synced = false;
                        status_.titles.clear();
                        status_.active = false;
                        status_.message = "Your Discord sign-in expired. Connect Discord again.";
                    }
                } else if (res.status == 409) {
                    std::lock_guard lock(mutex_);
                    if (token_ == useToken) {
                        if (choice_.picked == picked) choice_.picked.reset();
                        status_.active = false;
                        status_.message = "This game account is linked to another Discord account, so your title can't be shown. Contact support to move it.";
                    }
                } else if (res.status == 200) {
                    try {
                        const auto body = Json::parse(res.body);
                        if (body.value("success", false)) {
                            // Read the list now only when the player's own title changed.
                            const std::string shown = wantPublish && body.value("active", false) ? selected : std::string{};
                            if (shown != shownTitle) {
                                shownTitle = shown;
                                ownTitleChecks = 3;
                                nextRosterTick = 0;
                            }
                            std::lock_guard lock(mutex_);
                            if (token_ == useToken) {
                                status_.discordId = body.value("discordId", std::string{});
                                status_.username = body.value("username", std::string{});
                                status_.active = body.value("active", false);

                                const auto before = choice_;
                                ApplyTitleReply(choice_, status_.titles, body, picked);
                                if (choice_.picked) nextSyncTick = tick + kRetryMs;
                                status_.selectedTitle = choice_.selected;
                                if (choice_.selected != before.selected) {
                                    status_.active = false;
                                    if (!gameId.empty()) { changed_ = true; wake_.notify_all(); }
                                }
                                if (choice_.selected != before.selected || choice_.worn != before.worn) {
                                    try { SaveChoice(choice_); } catch (...) {}
                                }
                                if (status_.titles.empty()) {
                                    status_.message = "You don't have any titles yet.";
                                } else if (status_.selectedTitle.empty()) {
                                    status_.message = "Your title is off. Your equipped game title is shown.";
                                } else if (status_.active) {
                                    status_.message = "Your title is on and visible to other RocketSwap users.";
                                } else {
                                    status_.message = "Launch Rocket League through RocketSwap to show your title.";
                                }
                            }
                        }
                    } catch (...) {}
                }
            }
        }

        if (stop) break;

        // 2. Always-on signed public roster fetch (while Rocket League is running).
        if (!gameId.empty() && tick >= nextRosterTick) {
            // The file is free to read but can be 2 minutes old, so right after the player's own
            // title changed, ask the server. Each is the backup of the other.
            const bool checkOwnTitle = ownTitleChecks > 0;
            const auto first = checkOwnTitle ? ListSource::Server : ListSource::File;
            Json roster;
            auto result = ReadTitleList(first, listSignedAtMs, roster);
            if (result == ListResult::Failed) {
                result = ReadTitleList(checkOwnTitle ? ListSource::File : ListSource::Server, listSignedAtMs, roster);
            }
            nextRosterTick = tick + (result == ListResult::Failed ? kRetryMs : kListEveryMs);
            if (checkOwnTitle && result != ListResult::Failed) {
                --ownTitleChecks;
                // The server may answer with a list that is a few seconds old.
                if (result == ListResult::Saved && ListedTitleKey(roster, gameId) == shownTitle) ownTitleChecks = 0;
                else if (ownTitleChecks > 0) nextRosterTick = tick + 15000;
            }
        }
    }

    clearRoster();
}

}  // namespace rs::app
