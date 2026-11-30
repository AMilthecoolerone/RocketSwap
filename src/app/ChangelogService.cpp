#include "app/ChangelogService.h"
#include "app/ProjectLinks.h"

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <string>
#include <vector>

namespace rs::app {
namespace {

constexpr size_t kMaximumBytes = 4u * 1024u * 1024u;
constexpr size_t kMaximumEntries = 30;
constexpr size_t kMaximumLines = 60;

struct InternetHandle {
    HINTERNET value = nullptr;
    ~InternetHandle() { if (value) WinHttpCloseHandle(value); }
};

std::string Trim(std::string text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    text.erase(0, first);
    text.erase(text.find_last_not_of(" \t\r\n") + 1);
    return text;
}

// Control characters become spaces and runs of whitespace collapse, so a
// malformed changelog can never inject layout or terminal sequences.
std::string Clean(const std::string& value, size_t limit) {
    std::string text;
    text.reserve(value.size());
    bool space = false;
    for (const unsigned char c : value) {
        if (c < 0x20 || c == 0x7f || c == ' ') { space = !text.empty(); continue; }
        if (space) { text += ' '; space = false; }
        text += static_cast<char>(c);
    }
    if (text.size() > limit) text.resize(limit);
    return text;
}

bool ContainsInsensitive(const std::string& value, const std::string& needle) {
    std::string haystack = value;
    std::string lowered = needle;
    std::transform(haystack.begin(), haystack.end(), haystack.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::transform(lowered.begin(), lowered.end(), lowered.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return haystack.find(lowered) != std::string::npos;
}

// "v1.2.3" at the start of a line (optionally indented) begins a release.
bool IsHeading(const std::string& line) {
    size_t i = line.find_first_not_of(" \t");
    if (i == std::string::npos || (line[i] != 'v' && line[i] != 'V')) return false;
    ++i;
    for (int part = 0; part < 3; ++part) {
        const size_t start = i;
        while (i < line.size() && std::isdigit(static_cast<unsigned char>(line[i]))) ++i;
        if (i == start) return false;
        if (part < 2) {
            if (i >= line.size() || line[i] != '.') return false;
            ++i;
        }
    }
    return i == line.size() || !std::isalnum(static_cast<unsigned char>(line[i]));
}

bool IsRule(const std::string& line) {
    const std::string trimmed = Trim(line);
    return trimmed.size() >= 3 && std::all_of(trimmed.begin(), trimmed.end(), [](char c) { return c == '-'; });
}

// "v1.2.3 - Title - Date": the last part is the date when there are three or more.
void ParseHeading(const std::string& heading, ChangelogEntry& entry) {
    std::vector<std::string> parts;
    size_t start = 0;
    for (;;) {
        const size_t separator = heading.find(" - ", start);
        const std::string part = Trim(heading.substr(start, separator == std::string::npos ? std::string::npos : separator - start));
        if (!part.empty()) parts.push_back(part);
        if (separator == std::string::npos) break;
        start = separator + 3;
    }
    if (parts.empty()) return;
    entry.version = Clean(parts.front(), 40);
    if (parts.size() >= 3) {
        std::string title;
        for (size_t i = 1; i + 1 < parts.size(); ++i) title += (title.empty() ? "" : " - ") + parts[i];
        entry.title = Clean(title, 160);
        entry.date = Clean(parts.back(), 80);
    } else if (parts.size() == 2) {
        entry.title = Clean(parts[1], 160);
    }
}

ChangelogLine ParseLine(const std::string& raw) {
    std::string text = Trim(raw);
    ChangelogLine line;
    if (text.size() >= 2 && text[0] == '>') {
        line.note = true;
        text = Trim(text.substr(1));
    } else if (text.size() >= 2 && (text[0] == '*' || text[0] == '-' || text[0] == '+') && text[1] == ' ') {
        text = Trim(text.substr(2));
    } else if (text.rfind("\xE2\x80\xA2 ", 0) == 0) {  // "• "
        text = Trim(text.substr(4));
    }
    line.text = Clean(text, 2000);
    return line;
}

bool Download(std::string& body, std::string& error) {
    const std::wstring url(ROCKETSWAP_CHANGELOG_URL, ROCKETSWAP_CHANGELOG_URL + sizeof(ROCKETSWAP_CHANGELOG_URL) - 1);
    URL_COMPONENTSW parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = static_cast<DWORD>(-1);
    parts.dwUrlPathLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS) {
        error = "The changelog address is not a secure HTTPS address.";
        return false;
    }
    const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    const std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength);
    InternetHandle session{WinHttpOpen(L"RocketSwap Changelog/2.0",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.value) {
        error = "Windows could not start a changelog HTTPS session.";
        return false;
    }
    WinHttpSetTimeouts(session.value, 10000, 10000, 20000, 20000);
    InternetHandle connection{WinHttpConnect(session.value, host.c_str(), parts.nPort, 0)};
    InternetHandle request{connection.value ? WinHttpOpenRequest(connection.value, L"GET", path.c_str(),
        nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr};
    if (!request.value ||
        !WinHttpSendRequest(request.value, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.value, nullptr)) {
        error = "Could not reach GitHub to load the changelog.";
        return false;
    }
    DWORD status = 0;
    DWORD statusBytes = sizeof(status);
    WinHttpQueryHeaders(request.value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusBytes,
                        WINHTTP_NO_HEADER_INDEX);
    if (status != 200) {
        error = "GitHub returned HTTP " + std::to_string(status) + " for the changelog.";
        return false;
    }
    std::array<char, 32 * 1024> buffer{};
    for (;;) {
        DWORD read = 0;
        if (!WinHttpReadData(request.value, buffer.data(), static_cast<DWORD>(buffer.size()), &read)) {
            error = "The changelog download was interrupted.";
            return false;
        }
        if (read == 0) break;
        if (body.size() + read > kMaximumBytes) {
            error = "The published changelog was unexpectedly large.";
            return false;
        }
        body.append(buffer.data(), read);
    }
    return true;
}

}  // namespace

std::vector<ChangelogEntry> ParseChangelogText(const std::string& text) {
    std::vector<std::string> lines;
    size_t start = text.rfind("\xEF\xBB\xBF", 0) == 0 ? 3 : 0;  // UTF-8 BOM
    while (start <= text.size()) {
        const size_t end = text.find('\n', start);
        std::string line = text.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(std::move(line));
        if (end == std::string::npos) break;
        start = end + 1;
    }
    std::vector<ChangelogEntry> entries;
    for (size_t i = 0; i < lines.size() && entries.size() < kMaximumEntries; ++i) {
        if (!IsHeading(lines[i])) continue;
        ChangelogEntry entry;
        ParseHeading(lines[i], entry);
        size_t body = i + 1;
        if (body < lines.size() && IsRule(lines[body])) ++body;
        for (; body < lines.size() && !IsHeading(lines[body]); ++body) {
            if (entry.lines.size() >= kMaximumLines) continue;
            ChangelogLine line = ParseLine(lines[body]);
            if (!line.text.empty()) entry.lines.push_back(std::move(line));
        }
        i = body - 1;
        const bool beta = entry.version == "v1.0.0" || entry.version == "V1.0.0" ||
                          ContainsInsensitive(entry.title, "initial beta");
        entry.badge = beta ? "BETA RELEASE" : entries.empty() ? "LATEST" : "UPDATE";
        if (entry.title.empty())
            entry.title = entry.version.empty() ? "Rocket Swap update" : "Rocket Swap " + entry.version;
        else if (!entry.version.empty() && !ContainsInsensitive(entry.title, entry.version))
            entry.title = entry.version + " - " + entry.title;
        if (!entry.lines.empty()) entry.summary = Clean(entry.lines.front().text, 500);
        entries.push_back(std::move(entry));
    }
    return entries;
}

ChangelogResult FetchPublishedChangelog() {
    ChangelogResult result;
    std::string body;
    if (!Download(body, result.error)) return result;
    result.entries = ParseChangelogText(body);
    if (result.entries.empty()) {
        result.error = "The published changelog does not contain any updates.";
        return result;
    }
    result.success = true;
    return result;
}

}  // namespace rs::app
