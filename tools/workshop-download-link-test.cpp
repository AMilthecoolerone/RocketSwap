#include "backend/WorkshopDownloadLink.h"

#include <iostream>
#include <stdexcept>
#include <string>

// Contracts for finding a map's archive on its BakkesPlugins page. The pages
// below are trimmed to the parts that matter; no network is used.
int main() {
    using rs::backend::workshop::FindArchiveUrl;
    const auto check = [](bool value, const char* what) {
        if (!value) throw std::runtime_error(std::string("Workshop download link contract failed: ") + what);
    };
    const auto find = [](const std::string& html) {
        std::wstring url;
        return FindArchiveUrl(html, url) ? url : std::wstring();
    };

    // bakkesplugins.com/maps/<id> redirects to modifyapp.com, which links the
    // archive through its file API (relative link, first one is the latest).
    const std::string modify =
        R"(<img src="https://cdn.modifyapp.com/mods/rocket-league/100137/media/banner.jpg">)"
        R"(<a href="/api/v2/files/xcbvjnsciymb/download" download="">Download 1.0.0</a>)"
        R"(<a href="/api/v2/files/olderfile123/download" download="Map_0.9.zip">Map_0.9.zip</a>)";
    check(find(modify) == L"https://modifyapp.com/api/v2/files/xcbvjnsciymb/download", "modify page");

    // The same link inside the page's escaped JSON data.
    check(find(R"(\"downloadUrl\",\"/api/v2/files/jd6axw8zfpqu/download\")") ==
              L"https://modifyapp.com/api/v2/files/jd6axw8zfpqu/download",
          "modify page data");

    // A file ID that is not plain letters and digits is never used.
    check(find(R"(<a href="/api/v2/files/abc&quot;x/download">)").empty(), "quoted file id");
    check(find(R"(<a href="/api/v2/files/../download">)").empty(), "path in file id");
    check(find(R"(<a href="/api/v2/files//download">)").empty(), "empty file id");
    check(find("/api/v2/files/" + std::string(65, 'a') + "/download").empty(), "long file id");
    check(find(R"(<a href="/api/v2/files/abc123/other">)").empty(), "not a download");
    // A bad link is skipped, and a good one after it is still found.
    check(find(R"(<a href="/api/v2/files/a-b/download"></a><a href="/api/v2/files/good1/download">)") ==
              L"https://modifyapp.com/api/v2/files/good1/download",
          "skips bad link");

    // Older BakkesPlugins pages: previews first, then the archive on the CDN.
    const std::string legacy =
        R"(<img src="https://cdn.bakkesplugins.com/uploads/preview.png">)"
        R"(<a href="https://cdn.bakkesplugins.com/uploads/IceRings.zip?v=1&amp;x=2">Download</a>)";
    check(find(legacy) == L"https://cdn.bakkesplugins.com/uploads/IceRings.zip?v=1&x=2", "legacy page");

    // Pages without an archive, such as a Cloudflare challenge.
    check(find("<html><title>Just a moment...</title></html>").empty(), "challenge page");
    check(find(R"(<img src="https://cdn.bakkesplugins.com/uploads/preview.png">)").empty(), "images only");
    check(find("").empty(), "empty page");

    std::cout << "Workshop download link contracts passed.\n";
    return 0;
}
