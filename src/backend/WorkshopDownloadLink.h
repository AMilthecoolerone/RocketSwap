#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>

namespace rs::backend::workshop {

// Finds the map archive link on a BakkesPlugins map page.
//
// bakkesplugins.com/maps/<id> now redirects to the map's page on modifyapp.com.
// That page links the archive as "/api/v2/files/<file id>/download", which
// redirects to the ZIP on cdn.modifyapp.com. Older pages linked the archive
// directly on cdn.bakkesplugins.com/uploads/, so that form is still accepted.
//
// Only a short alphanumeric file ID is taken from the page; the address itself
// is always built here, so the page cannot point the download anywhere else.
inline bool FindArchiveUrl(std::string_view html, std::wstring& url) {
    const auto lower = [](std::string_view text) {
        std::string out(text);
        std::transform(out.begin(), out.end(), out.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return out;
    };
    const std::string lowerHtml = lower(html);

    // Current page: the first file link is the latest version's Download button.
    constexpr std::string_view filesPrefix = "/api/v2/files/";
    constexpr std::string_view filesSuffix = "/download";
    constexpr std::size_t maxFileId = 64;
    for (std::size_t at = html.find(filesPrefix); at != std::string_view::npos;
         at = html.find(filesPrefix, at + 1)) {
        const std::size_t idBegin = at + filesPrefix.size();
        std::size_t idEnd = idBegin;
        while (idEnd < html.size() && idEnd - idBegin <= maxFileId &&
               std::isalnum(static_cast<unsigned char>(html[idEnd])))
            ++idEnd;
        const std::size_t idLength = idEnd - idBegin;
        if (idLength == 0 || idLength > maxFileId) continue;
        if (html.substr(idEnd, filesSuffix.size()) != filesSuffix) continue;
        const std::string_view id = html.substr(idBegin, idLength);
        url = L"https://modifyapp.com/api/v2/files/" + std::wstring(id.begin(), id.end()) + L"/download";
        return true;
    }

    // Older page: a direct archive link on the BakkesPlugins CDN. Preview images
    // use the same folder, so each CDN address is checked on its own.
    constexpr std::string_view host = "cdn.bakkesplugins.com/uploads/";
    const auto endsWith = [](const std::string& value, std::string_view suffix) {
        return value.size() >= suffix.size() &&
               value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
    };
    std::size_t cursor = 0;
    while (cursor < lowerHtml.size()) {
        const std::size_t begin = lowerHtml.find(host, cursor);
        if (begin == std::string::npos) return false;
        cursor = begin + host.size();

        const std::size_t end = html.find_first_of("\"'<>\\ \r\n\t", begin);
        const std::size_t length = (end == std::string_view::npos ? html.size() : end) - begin;
        if (length > 2048) continue;
        std::string address = "https://" + std::string(html.substr(begin, length));
        const std::string filePart = lower(address.substr(0, address.find('?')));
        if (!endsWith(filePart, ".zip") && !endsWith(filePart, ".udk") && !endsWith(filePart, ".upk"))
            continue;
        for (std::size_t amp = address.find("&amp;"); amp != std::string::npos; amp = address.find("&amp;"))
            address.replace(amp, 5, "&");
        const bool safe = std::all_of(address.begin(), address.end(), [](unsigned char c) {
            return std::isalnum(c) || c == ':' || c == '/' || c == '.' || c == '-' || c == '_' ||
                   c == '%' || c == '~' || c == '+' || c == '?' || c == '=' || c == '&';
        });
        if (!safe) continue;
        url.assign(address.begin(), address.end());
        return true;
    }
    return false;
}

}  // namespace rs::backend::workshop
