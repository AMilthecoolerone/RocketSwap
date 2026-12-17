#include "backend/AlphaConsoleDownload.h"

#include "backend/AlphaConsoleCatalog.h"

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <cwctype>
#include <fstream>
#include <vector>

namespace rs::backend::alphaconsole {
namespace {

struct Handle {
    HINTERNET value = nullptr;
    Handle() = default;
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() {
        if (value) WinHttpCloseHandle(value);
    }
};

std::string WindowsError(const char* action) {
    return std::string(action) + " (Windows error " + std::to_string(GetLastError()) + ").";
}

}  // namespace

bool DownloadFile(const std::wstring& url, const std::filesystem::path& output,
                  std::uint64_t maxBytes, std::string& error,
                  const std::function<void(std::uint64_t, std::uint64_t)>& progress) {
    URL_COMPONENTS parts{sizeof(parts)};
    wchar_t host[256]{};
    wchar_t path[2048]{};
    parts.lpszHostName = host;
    parts.dwHostNameLength = static_cast<DWORD>(std::size(host));
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = static_cast<DWORD>(std::size(path));
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) {
        error = "The AlphaConsole download address is invalid.";
        return false;
    }
    std::wstring hostName(parts.lpszHostName, parts.dwHostNameLength);
    std::transform(hostName.begin(), hostName.end(), hostName.begin(), towlower);
    if (parts.nScheme != INTERNET_SCHEME_HTTPS || hostName != kFileHost) {
        error = "RocketSwap blocked a download from an address that is not AlphaConsole's.";
        return false;
    }
    std::wstring requestPath(parts.lpszUrlPath, parts.dwUrlPathLength);
    if (parts.dwExtraInfoLength) requestPath.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);

    Handle session;
    session.value = WinHttpOpen(L"RocketSwap/2.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.value) {
        error = WindowsError("Could not start the AlphaConsole download");
        return false;
    }
    WinHttpSetTimeouts(session.value, 15000, 15000, 30000, 60000);
    Handle connection;
    connection.value = WinHttpConnect(session.value, hostName.c_str(), parts.nPort, 0);
    if (!connection.value) {
        error = WindowsError("Could not connect to AlphaConsole");
        return false;
    }
    Handle request;
    request.value = WinHttpOpenRequest(connection.value, L"GET", requestPath.c_str(), nullptr,
                                       WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                       WINHTTP_FLAG_SECURE);
    // Redirects stay off: the file must come from kFileHost itself.
    DWORD noRedirects = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    if (request.value)
        WinHttpSetOption(request.value, WINHTTP_OPTION_REDIRECT_POLICY, &noRedirects,
                         sizeof(noRedirects));
    if (!request.value ||
        !WinHttpSendRequest(request.value, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.value, nullptr)) {
        error = WindowsError("The AlphaConsole download failed");
        return false;
    }
    DWORD status = 0;
    DWORD size = sizeof(status);
    if (!WinHttpQueryHeaders(request.value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &size,
                             WINHTTP_NO_HEADER_INDEX) ||
        status != 200) {
        error = status == 404 ? "AlphaConsole no longer has this item."
                              : "AlphaConsole returned download error " + std::to_string(status) + ".";
        return false;
    }
    std::uint64_t total = 0;
    {
        wchar_t length[32]{};
        DWORD lengthSize = sizeof(length);
        if (WinHttpQueryHeaders(request.value, WINHTTP_QUERY_CONTENT_LENGTH,
                                WINHTTP_HEADER_NAME_BY_INDEX, length, &lengthSize,
                                WINHTTP_NO_HEADER_INDEX))
            total = std::wcstoull(length, nullptr, 10);
    }
    if (total > maxBytes) {
        error = "The AlphaConsole download is larger than RocketSwap's safety limit.";
        return false;
    }

    std::error_code ec;
    std::filesystem::create_directories(output.parent_path(), ec);
    auto partial = output;
    partial += L".part";
    std::uint64_t received = 0;
    {
        std::ofstream file(partial, std::ios::binary | std::ios::trunc);
        if (!file) {
            error = "RocketSwap could not save the AlphaConsole download.";
            return false;
        }
        std::vector<char> buffer(64 * 1024);
        for (;;) {
            DWORD read = 0;
            if (!WinHttpReadData(request.value, buffer.data(), static_cast<DWORD>(buffer.size()),
                                 &read)) {
                error = WindowsError("The AlphaConsole download was interrupted");
                break;
            }
            if (read == 0) break;
            received += read;
            if (received > maxBytes) {
                error = "The AlphaConsole download is larger than RocketSwap's safety limit.";
                break;
            }
            file.write(buffer.data(), read);
            if (!file) {
                error = "RocketSwap could not save the AlphaConsole download.";
                break;
            }
            if (progress) progress(received, total);
        }
    }
    if (error.empty() && (received == 0 || (total != 0 && received != total)))
        error = "The AlphaConsole download was incomplete. Try again.";
    if (!error.empty()) {
        std::filesystem::remove(partial, ec);
        return false;
    }
    if (!MoveFileExW(partial.c_str(), output.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error = WindowsError("RocketSwap could not save the AlphaConsole download");
        std::filesystem::remove(partial, ec);
        return false;
    }
    return true;
}

}  // namespace rs::backend::alphaconsole
