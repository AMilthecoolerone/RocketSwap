#pragma once

// Every public address RocketSwap talks to. There is no RocketSwap server:
// updates, the changelog and issue reports all live on GitHub. Override these
// at configure time (see CMakeLists.txt) when the repositories move.

// "owner/name" of the repository whose GitHub Releases carry rocketswap.zip.
#ifndef ROCKETSWAP_RELEASES_REPO
#define ROCKETSWAP_RELEASES_REPO "AC-Storm-YT/RocketSwap_data"
#endif

// Plain-text changelog (the "vX.Y.Z - Title - Date" format) served raw.
#ifndef ROCKETSWAP_CHANGELOG_URL
#define ROCKETSWAP_CHANGELOG_URL "https://raw.githubusercontent.com/AC-Storm-YT/RocketSwap_data/main/changelog.txt"
#endif

// Page where users open a new issue with a copied error report.
#ifndef ROCKETSWAP_ISSUES_URL
#define ROCKETSWAP_ISSUES_URL "https://github.com/RocketSwapDev/RocketSwap/issues/new"
#endif

// Public endpoint for optional Discord sign-in and signed special title rosters.
#ifndef ROCKETSWAP_TITLES_API_URL
#define ROCKETSWAP_TITLES_API_URL "https://rocket-swap-auth.alphymods.workers.dev"
#endif

// The same signed roster as a plain file, which the server above writes every minute.
#ifndef ROCKETSWAP_TITLES_FILE_URL
#define ROCKETSWAP_TITLES_FILE_URL "https://updates.rocketswap.dev/titles/roster-v4.json"
#endif

// Public Discord Developer Application ID and invite URL used for local Discord Rich Presence.
#ifndef ROCKETSWAP_DISCORD_CLIENT_ID
#define ROCKETSWAP_DISCORD_CLIENT_ID "1519516927377145986"
#endif

#ifndef ROCKETSWAP_DISCORD_INVITE_URL
#define ROCKETSWAP_DISCORD_INVITE_URL "https://discord.gg/Gfdvwjdwz4"
#endif
