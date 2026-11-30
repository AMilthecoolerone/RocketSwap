#pragma once

#include <string>
#include <vector>

namespace rs::app {

struct ChangelogLine {
    std::string text;
    bool note = false;
};

struct ChangelogEntry {
    std::string version;
    std::string title;
    std::string badge;
    std::string date;
    std::string summary;
    std::vector<ChangelogLine> lines;
};

struct ChangelogResult {
    bool success = false;
    std::string updatedAt;
    std::vector<ChangelogEntry> entries;
    std::string error;
};

// Downloads the public plain-text changelog from GitHub (ROCKETSWAP_CHANGELOG_URL).
// Nothing about the user is sent.
ChangelogResult FetchPublishedChangelog();

// Parses "vX.Y.Z - Title - Date" headings, an optional "----" rule and
// "* " / "- " / "+ " bullet lines ("> " lines are notes). Newest first.
std::vector<ChangelogEntry> ParseChangelogText(const std::string& text);

}  // namespace rs::app
