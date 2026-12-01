#include "GameKeys.h"
#include "UpdateSignature.h"

#include <windows.h>
#include <winhttp.h>

#include <array>
#include <fstream>
#include <mutex>
#include <sstream>
#include <vector>

#pragma comment(lib, "winhttp.lib")

// Where the signed keys are published. Override at configure time if needed.
#ifndef ROCKETSWAP_KEYS_HOST
#define ROCKETSWAP_KEYS_HOST L"data.rocketswap.dev"
#endif
#ifndef ROCKETSWAP_KEYS_PATH
#define ROCKETSWAP_KEYS_PATH L"/keys/v1/"
#endif

namespace rs::update {
namespace {

namespace fs = std::filesystem;

constexpr std::size_t kMaxKeysBytes = 1024 * 1024;  // keys.txt is about 50 KB.
constexpr ULONGLONG kRecheckMs = 30ull * 60 * 1000;

// Every place a helper reads the package keys from, relative to assets/.
constexpr const wchar_t* kTargets[] = {
    L"tools/custom-textures/keys.txt",
    L"tools/rank/backend/keys.txt",
    L"tools/swapper/keys.txt",
    L"tools/swapper/Resources/keys.txt",
    L"tools/rocketswap-textures/assets/upk_keys.txt",
    L"tools/rocketswap-textures/win-x64/assets/upk_keys.txt",
};

struct InternetHandle {
    HINTERNET value = nullptr;
    ~InternetHandle() { if (value) WinHttpCloseHandle(value); }
};

fs::path KeysFolder() {
    wchar_t local[MAX_PATH]{};
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return {};
    return fs::path(local) / L"RocketSwapRS" / L"Keys";
}

// GET https://ROCKETSWAP_KEYS_HOST + path. Returns false on any network error,
// non-200 status or a body larger than |limit|.
bool Get(const std::wstring& path, std::size_t limit, std::string& body) {
    body.clear();
    InternetHandle session{WinHttpOpen(L"RocketSwap Keys/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                       WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.value) return false;
    WinHttpSetTimeouts(session.value, 10000, 10000, 15000, 15000);
    InternetHandle connection{WinHttpConnect(session.value, ROCKETSWAP_KEYS_HOST, INTERNET_DEFAULT_HTTPS_PORT, 0)};
    InternetHandle request{connection.value ? WinHttpOpenRequest(connection.value, L"GET", path.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr};
    if (!request.value) return false;
    DWORD redirects = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    WinHttpSetOption(request.value, WINHTTP_OPTION_REDIRECT_POLICY, &redirects, sizeof(redirects));
    if (!WinHttpSendRequest(request.value, L"Cache-Control: no-cache\r\n", static_cast<DWORD>(-1L),
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.value, nullptr))
        return false;
    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(request.value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
    if (status != 200) return false;
    std::array<char, 16384> buffer{};
    for (;;) {
        DWORD read = 0;
        if (!WinHttpReadData(request.value, buffer.data(), static_cast<DWORD>(buffer.size()), &read)) return false;
        if (read == 0) return true;
        if (body.size() + read > limit) return false;
        body.append(buffer.data(), read);
    }
}

std::string ReadText(const fs::path& path, std::size_t limit) {
    std::error_code error;
    const auto size = fs::file_size(path, error);
    if (error || size > limit) return {};
    std::ifstream input(path, std::ios::binary);
    std::ostringstream text;
    text << input.rdbuf();
    return input ? text.str() : std::string{};
}

// Writes through a temporary file so readers never see a partial file.
bool WriteAtomically(const fs::path& path, const std::string& bytes) {
    std::error_code error;
    fs::create_directories(path.parent_path(), error);
    const fs::path temporary = path.wstring() + L".rs-new";
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!output) { fs::remove(temporary, error); return false; }
    }
    if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        fs::remove(temporary, error);
        return false;
    }
    return true;
}

// The verified local copy, re-checked against its signature on every use.
bool LoadVerifiedCopy(const fs::path& folder, std::string& version, std::string& sha256) {
    const fs::path keys = folder / L"keys.txt";
    const std::string signature = ReadText(folder / L"keys.txt.sig", kMaxSignatureBytes);
    if (signature.empty() || !fs::exists(keys)) return false;
    const auto check = VerifySignedFile(kGameKeysFormat, keys, signature, EmbeddedPublicKeys());
    if (!check.valid) return false;
    std::string claimed;
    if (!ReadSignedVersion(kGameKeysFormat, signature, claimed, sha256)) return false;
    version = check.version;
    return true;
}

// Downloads keys.txt for |signature| and keeps it only if the signature holds.
bool DownloadVerified(const fs::path& folder, const std::string& signature) {
    std::string body;
    if (!Get(std::wstring(ROCKETSWAP_KEYS_PATH) + L"keys.txt", kMaxKeysBytes, body)) return false;
    std::error_code error;
    fs::create_directories(folder, error);
    const fs::path candidate = folder / L"keys.txt.download";
    if (!WriteAtomically(candidate, body)) return false;
    const auto check = VerifySignedFile(kGameKeysFormat, candidate, signature, EmbeddedPublicKeys());
    if (!check.valid) { fs::remove(candidate, error); return false; }
    if (!WriteAtomically(folder / L"keys.txt.sig", signature)) return false;
    return MoveFileExW(candidate.c_str(), (folder / L"keys.txt").c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
}

// Copies the verified keys to every helper location that exists in this install.
void InstallForHelpers(const fs::path& assets, const fs::path& folder, const std::string& sha256) {
    std::string bytes;
    for (const wchar_t* relative : kTargets) {
        const fs::path target = assets / relative;
        std::error_code error;
        if (!fs::is_directory(target.parent_path(), error)) continue;  // Helper not installed.
        if (Sha256FileHex(target) == sha256) continue;
        if (bytes.empty()) bytes = ReadText(folder / L"keys.txt", kMaxKeysBytes);
        if (!bytes.empty()) WriteAtomically(target, bytes);  // A helper holding it open retries next time.
    }
}

}  // namespace

bool HaveGameKeys(const fs::path& assets) {
    std::error_code error;
    return fs::is_regular_file(assets / kTargets[0], error);
}

GameKeysResult EnsureGameKeys(const fs::path& assets) {
    static std::mutex mutex;
    static ULONGLONG lastCheck = 0;
    std::lock_guard lock(mutex);

    const fs::path folder = KeysFolder();
    if (folder.empty()) return {false, "RocketSwap could not find your Windows profile folder for the game keys."};

    std::string version, sha256;
    bool verified = LoadVerifiedCopy(folder, version, sha256);
    const ULONGLONG now = GetTickCount64();
    if (!verified || lastCheck == 0 || now - lastCheck >= kRecheckMs) {
        std::string signature, remoteVersion, remoteSha;
        if (Get(std::wstring(ROCKETSWAP_KEYS_PATH) + L"keys.txt.sig", kMaxSignatureBytes, signature) &&
            ReadSignedVersion(kGameKeysFormat, signature, remoteVersion, remoteSha)) {
            lastCheck = now;
            // Never move back to older keys, and skip the download when unchanged.
            const bool newer = !verified || CompareVersions(remoteVersion, version) > 0;
            const bool sameButDifferent = verified && CompareVersions(remoteVersion, version) == 0 && remoteSha != sha256;
            if ((newer || sameButDifferent) && DownloadVerified(folder, signature))
                verified = LoadVerifiedCopy(folder, version, sha256);
        }
    }

    if (verified) {
        InstallForHelpers(assets, folder, sha256);
        return {true, "Game keys " + version};
    }
    // No downloaded keys yet. Installs that still ship keys keep working.
    std::error_code error;
    if (fs::is_regular_file(assets / kTargets[0], error))
        return {true, "Game keys from this install"};
    return {false, "RocketSwap needs to download the game keys once. Check your internet connection and try again."};
}

}  // namespace rs::update
