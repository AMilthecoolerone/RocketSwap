# Unreleased

- RocketSwap now reads who is wearing a title from a file instead of asking its server each time, which means much less server traffic. Your own title still changes right away. Another player's title can take about 1.5 minutes longer to appear, change or disappear.
- Fixed **Restore** and the next launch putting an older `TAGame.upk` back over the new one when a December Rocket League update installed while item swaps were still active, for example after a crash.
- Error reports for a skipped start screen (`RS-L02`) now include the reason, so we can find the cause.
- Fixed RocketSwap refusing every launch with "A Rocket League WebCache file changed unexpectedly" after Rocket League downloaded a new start-screen picture. The game's new picture is now kept.
- Fixed an Octane **No Decal** custom texture with its own chassis picture blocking the launch while **Profile Pictures** is on. If you already use one, restore it and apply it again once.
- Fixed `RS-S02` refusing the game save of players who have used split-screen. It also always uses the main player's garage now.
- Fixed spawned items missing after restarting Rocket League on slower PCs or connections. RocketSwap now sends them once the game has loaded its official inventory, and sends them again if the game reloads it.
- Added 17 RLCS team decals to Item Swapping. Search for **Club Championship** to find them.
- Search (**Ctrl + K**) now finds **Fake Credits**, **Fake Drops** and every item category, such as **Wheels** or **Toppers**. Fixed the **Credits** tab in **Items** opening **All** on wide windows.

# RocketSwap v2.9.0

Crates, New Year Branding, Fake Credits & Drops, Graphics Presets, Uninstaller & Launch Fixes - December 26, 2026.

- Added a **Crates** page and a one-time 10-second popup for the free crates on [rocketswap.dev/crates](https://rocketswap.dev/crates), with free keys every day and special event crates. Titles you win there have their own **Titles -> Crates titles** tab next to **Special titles**, can be equipped in Rocket League, and all other RocketSwap users will see them.
- Added opt-in **New Year Branding** (active **Dec 26 - Jan 2**, automatically reverts on **Jan 3**): New Year 2027 app logo, taskbar icon and Rocket League start screen, with or without the **Forbidden Temple** lobby (`Day`, `Night`, or `Real time`, which picks day or night from your clock when you start Rocket League). Choose it from the one-time popup, the top banner or **Settings -> Appearance**.
- Added a **Forbidden Temple New Year banner** (Dec 26 - Jan 2) with lanterns, fireworks and a countdown to your local midnight. The Holiday '26 event stays one click away, and its own banner is back from Jan 3 to Jan 5.
- **Christmas Branding** now runs from Dec 1 to Dec 25 and hands over to New Year Branding on Dec 26.
- Updated the **Holiday '26** window, banner and **Donate** page with the current event rewards, and fixed the window being cut off when the app is small.
- Added **Fake Credits** (experimental, **Miscellaneous -> Fake Credits**): Credits and Tournament Credits that only you can see, to buy from the Item Shop and Tournament Cups on your own PC. Real purchases (credits, Rocket Pass, blueprints) are blocked while it is on. You have to accept a notice first, and we recommend using it on an account with no real credits.
- Added **Fake Drops** (**Miscellaneous -> Fake Drops**): spawn up to 100 drops from all 6 tiers (Sport to Black Market) and open them in-game. Only you can see them.
- Added **Settings -> Performance**: 4 graphics presets (`Potato`, `Competitive`, `Balanced`, `Ultra`), 13 individual graphics settings, automatic backup and restore, and a timed before/after FPS comparison.
- Added **Search features** in the title bar (`Ctrl+K`) to jump to any page, plugin or settings tab, plus a search box and categories (Visuals, Gameplay, Utility) in **Miscellaneous**.
- Added custom app fonts: pick any `.ttf` or `.otf` file in **Settings -> Appearance**, with a **Reset** button to go back to the default font.
- Improved **Repair** (**Settings -> General**): it now checks and fixes 7 things step by step (install location, helper files, game keys, Rocket League folder, saved state files, local ports, and the item & title connection) and names the file or program causing the problem.
- Added **Copy error**, **Repair** and **Discord** buttons to error notifications. When a launch fails, RocketSwap now comes to the front and shows the last launch error on the Launch page.
- Improved **RocketSwap Setup**: choose your install folder or drive (remembered for next time), see when RocketSwap is already installed with **Launch** and **Update / Reinstall** buttons, and clean up damaged setup backups automatically.
- Added a standalone **Uninstall.exe**, also opened by the Uninstall button in Settings. Remove only the app, or the app and all its data. Both options also remove RocketSwap's local certificate for the current Windows user.
- Improved titles shown to other RocketSwap users: the shared list now holds **5,000 players** instead of 256, new titles appear without an app update, and one title your version doesn't know no longer hides everyone else's. RocketSwap also asks the server about 9 times less often, so a title someone just turned on can take up to 3 minutes to show for other players.
- Sped up launch preparation by skipping 183 car body files when **Wheel Camber** is off and preparing independent game files at the same time. To adjust Wheel Camber live, turn it on before launching.
- **Decal Studio** now saves and exports to the decal you picked instead of always using No Decal, and no longer swaps red and blue in saved pictures and decals. Save decals made in earlier versions again to correct their colors.
- Fixed RocketSwap closing before its window opened when its folder name has non-English letters, such as an accented, Cyrillic or Japanese Windows user name.
- Fixed game files blocking every launch: recovery no longer gets stuck (`RS-R02`) when the official file is already back, and an unsupported lobby menu file or an unreadable game file with **Credits** on now skips only those features with a notice (`RS-P05`).
- Fixed **Name Spoofing** and **Fake Friends** timing out while Windows was still asking to approve the certificate. The prompt now has its own 60 seconds, and errors say what really went wrong (`RS-H12`, `RS-H13`).
- Fixed **Custom Textures** failing every time with "Private No Decal files already exist", losing the backup of a changed car when switching between Epic and Steam, hanging on a stuck texture conversion, and flashing console windows.
- Fixed **Season Rewards** failing when their backup folder was missing, and **Input Overlay** slowly using up Windows handles while running.
- Fixed the installation check asking to reinstall because of a file that is not part of RocketSwap (`RS-D06`).
- Clearer error messages: when Windows blocks the Rocket League save folder (`RS-S09`), when an item can't be added while the game is open (`RS-I02`), when an antivirus blocks the connection (`RS-H11`), and when Rocket League has to be closed before files are restored.
- Security: the local certificate for Name Spoofing and Fake Friends now only works for Epic's websites and is replaced every 90 days instead of every 10 years. Old certificates are removed automatically, and Windows may ask you to approve the new one. The **Tracker** and the local item connection now refuse requests from websites open in your browser.
- Behind the scenes: the Input Overlay helper is now rebuilt for every release, so its fixes always reach you, and launch recovery records its watcher process for error reports.

# RocketSwap v2.8.5

Christmas Branding, Special Titles Tab, New Roles, Season 25 Start Logo & Performance/Reliability Fixes - December 21, 2026.

- Added opt-in **Christmas Branding** (active **Dec 1 - Jan 5**, automatically reverts on **Jan 6**): includes a one-time 10-second launch choice popup (`No, thanks`, `Intro branding only`, or `Intro branding + Lobby`), a 1-click toggle pill in the festive top bar, and a year-round selector in **Settings -> Theme**. Supports festive app logos, taskbar/tray icon, Christmas Snow background, snowy Rocket League start-screen logo, and **Utopia Coliseum (Snowy)** lobby with zero extra launch time (locks the Miscellaneous lobby picker while active, with a 1-click unlock button).
- Moved Discord Role Sync and special in-game titles into a dedicated **Titles -> Special titles** tab with live glowing title preview, owned-role highlighting, and a full Staff & Contributors / Supporter / Holiday '26 showcase (plus an **Open Special titles** shortcut card on the **Donate** tab).
- Added **`RS COMMUNITY MANAGER`** (`#44002D` / `#FF86D5`) and **`RS CORE CONTRIBUTOR`** (`#4CB81E` / `#00996B`) special Discord role titles.
- Fixed the Season 25 Rocket League start-screen logo still showing **Season 25** by rebuilding `intro_logo_patcher.exe` directly during release packaging.
- Sped up Rocket League launch preparation by switching native package SHA-256 verification to C-level `hashlib.file_digest`, reusing a single I/O thread pool in `native_underglow.py`, hashing `Core.upk` and `Engine.upk` in parallel, skipping duplicate pre-install hashes when file size/mtime is unchanged, and raising cold car-body rebuild workers (`4` -> `8`).
- Fixed **Rank Spoofing** stale backups (`GFX_PlayMenuV4_SF.upk.orig` now refreshes per clean session and cleans up after restore so game updates are never downgraded) and fixed `restore all` clearing Season Reward fields.
- Fixed **Titles Proxy** cleanup (`IsManagedTrustedRoot` now recognizes current `CN=config.psynet.gg` managed root certificates), aligned `StartTitleProxy` startup timeout (`45s`) with the loopback TLS check, and removed a duplicate `CleanupStale` pass on startup.
- Fixed **Launch Recovery** guarding missing backup files before hashing in reward-layer recovery, **Input Overlay** left/right modifier detection (`VK_SHIFT` / `VK_CONTROL` / `VK_MENU`), **Fake Friends** skipping `/settings` and non-friends JSON objects, and **Tracker** directory-boundary path validation, split multi-byte UTF-8 packet framing, and a native `Process` handle leak.

# RocketSwap v2.8.4

Painted Default Items, Multi-Playlist Rank Spoofing, Season 25 Menu/Logo & Recovery Fixes - December 20, 2026.

- Fixed spawned painted default items (such as Black Standard boost and painted OEM wheels) reverting to stock paint after goals/respawns in online matches (`PRI_TA.ValidateReplicatedLoadout`).
- Fixed **Rank Spoofing** only applying the last saved playlist: reworked the Rank Spoofing page to manage all 8 playlists side-by-side (`rank_spoofs.json`) with per-playlist Save/Update, Reset playlist, Apply to all, and Restore all.
- Fixed **Native Profile Pictures** blocking launch when **Rank Spoofing** is also enabled (Profile Pictures now skips `GFX_PlayMenuV4_SF.upk` when Rank Spoofing is active while still showing everywhere else).
- Fixed menu ticker text and start-screen logo after the Season 25 Rocket League update (`GFxShell_SF.update62.upk`, `UPDATE62_SHELL` recovery registration, and `mainmenulogo` cache matching).
- Fixed stale recovery blocks after Rocket League updates across `NativeAvatar` / `RankSpoofing` reward-layer (`GFxShell_SF.upk`), `NativeMatchMap` (116 verified stock arenas including `ARC_Darc_P.upk`), `BodySwapStore` (`Body_*.upk`), Custom Decals `No Decal` (`Startup.upk` & `Body_*.upk`), and `MENU_Main_p.upk`.
- Expanded **Heroic Games Launcher** detection on Windows to check `Program Files`, `Program Files (x86)`, and the `heroic://` registry protocol handler in addition to `%LOCALAPPDATA%\Programs\heroic\Heroic.exe`.
- Clarified the error message when two Item Swapping entries share the same painted donor package (`RS-I05` instead of generic `RS-E01`), and added underlying restore-error details to `RS-L04` diagnostic reports.

# RocketSwap v2.8.3

Holiday '26 Event Banner, Launch Popup & Official Role Icons - December 18, 2026.

- Added the persistent Christmas-themed **Holiday '26 Event** top banner (active Dec 18, 2026 – Jan 5, 2027) that opens the full event details modal when clicked.
- Added the automatic **Holiday '26 Roles & Reindeer Wheel** launch popup (shown once per user during Dec 18, 2026 – Jan 5, 2027 with a 10-second countdown before closing, plus spin tiers, all 3 Holiday '26 Tier Roles, all 9 Reindeer '26 Wheel roles, pity spin / rebate details, and a direct link to `rocketswap.dev/donate`).
- Bundled all 12 official **Holiday '26** role icons (`assets/images/holiday-roles/`) and displayed them next to every Holiday '26 role in the event popup, top banner, and **Donate** page.

# RocketSwap v2.8.2

Holiday '26 Roles & Titles, Car Colors Recovery, Textures, Tracker & Controller Fixes - December 18, 2026.

- Added the 12 limited-time **Holiday '26** Discord roles (3 Tier Roles: Santa's Helper '26, Head Toymaker '26, Holiday Hero '26; and 9 Reindeer '26 Wheel Roles: Dasher, Dancer, Prancer, Vixen, Donner, Cupid, Comet, Blitzen, Rudolph) to the **Donate** page with two-tone color swatches and selectable in-game RocketSwap special titles (visible to other RocketSwap users), plus multi-row wrapping for the synced title selector.
- Fixed **Car Colors** recovery blocking launches after recent Rocket League updates by recognizing the latest stock `TAGame.upk` hashes (including the December 17, 2026 update).
- Fixed **Custom Textures** failing when cloning material instance exports (`MIC`) that have no native quality-resource tail.
- Fixed **Overlays** not detecting DualShock 4 v1 USB controllers by correcting the Sony USB product ID (`0x05C4`).
- Fixed **Tracker** in-flight rank lookups sharing a single mutable JSON object across concurrent callers.

# RocketSwap v2.8.1

AlphaConsole Textures, Workshop Rework, Map Merge & Update Fixes - December 18, 2026.

- Added **AlphaConsole Textures** browser inside **Custom Textures**: browse, search, sort, preview, and 1-click download & apply 598 community decals, balls, and boost meters from alphaconsole.io (over HTTPS with strict host & size limits), with creator attribution, improved ball pack JSON image detection, and a fix for `RS-R02` launch errors after applying custom decals.
- Reworked **Workshop Maps & In-Game Switcher (`F9`)**: fixed broken BakkesPlugins map downloads by supporting the new `modifyapp.com` download links, refreshed the 335-map catalog with real authors, ratings, download counts, sizes, and update dates, added sorting and install progress bars, and added full keyboard/controller navigation to the `F9` switcher.
- Added December 17, 2026 Rocket League game update package compatibility (`ProjectX.upk`, `TAGame.upk`, `MENU_Main_p.upk`, `Engine.upk`, `Startup.upk`, `GFxShell_SF.upk`).
- Fixed **Map Merge** failing on background arenas that use their own AES key (such as `Woods_Night_P`) by decrypting the source header with its own key before encrypting with `override_key`.
- Fixed stale `Appearance` / `Aerial Trainer` (`TAGame.upk`) and `NativeUnderglow` (`Body_*.upk`) recovery sessions blocking launches with `RS-R02` after Rocket League updates replace game files.
- Fixed **Presets** failing on saves with secondary/split-screen local profiles (now selects the primary `LocalId == 0` profile) and allowed reading/listing/exporting saves that already have more than 50 garage presets.

# RocketSwap v2.8.0

RLBot, Decal Studio, Workshop Menu, Aerial Trainer & Game Update - December 14, 2026.

- Updated RocketSwap for the December 14, 2026 Rocket League game update (build 261208) and fixed package header layout alignment across live lobby, menu, aerial trainer, wheel trim, and custom car patchers.
- Added **RLBot** tab: play offline matches against community RLBot v5 AI bots directly from RocketSwap with real bot icons, drag-and-drop team setup, custom `bot.toml` / folder support, `*.bot.toml` multi-variant detection (e.g. Ripple v1.0 & v1.1), collapsible match mutators, on-demand SHA-256 verified RLBotServer download, and RLBot attribution.
- Added **Decal Studio**: native Direct3D 11 3D car viewport, UV map, and split view with a tool rail (Orbit, Brush, Eraser, Fill, Image, Pick) and collapsible inspector. Import PNG/JPG images as movable, scalable, rotatable, tinted, and blendable layers with full undo/redo, save directly to Custom Decals or export ZIP/PNG packs, with support expanded to 212 of 219 cars and diffuse-style decals.
- Added **In-Game Workshop Map Switcher & Downloader**: pre-install multiple Workshop maps across Rocket League's Freeplay-supported `Labs_*_P` arenas, toggle a non-activating overlay in-game (`F9` or controller `LB + RB + Back`, configurable under Overlays -> Workshop menu) to switch & launch directly into Freeplay or search, download & live-install BakkesPlugins maps into unused Freeplay slots without closing Rocket League.
- Added **Map Merge** (Miscellaneous): play one arena's field inside another arena's surroundings (online matches included) via the Match Map pipeline, with arena preview pictures.
- Added **Aerial Trainer** (Miscellaneous): in-Freeplay aerial orientation trainer where your car is held mid-air while ghost cars (Octane, Fennec, or Dominus) approach from ahead; tracks score, accuracy, and combo over a 256-ghost run with a suggested-input stick guide, optional hitbox outlines, and Easy/Medium/Hard difficulty (concept by TKO).
- Added arena preview photos for **Lobby**, **Match Map**, and **Map Merge** in Miscellaneous, plus dedicated sidebar icons for RLBot, Fake Friends, and Decal Studio.
- Added win/loss streak calculation (`current_streak`, `max_win_streak`, `max_loss_streak`, `GET /api/streaks`) and a live streak badge (`3W` / `2L`) in the MMR overlay.
- Improved **Discord Rich Presence** with active match MMR across all online playlists, configurable Client ID / invite URL, and handshake error diagnostics.
- Fixed Auto-detect for Epic Games not finding Rocket League in the newer Epic Games Launcher's default folder (`C:\Users\<you>\Epic Games`), and fixed Name Spoofing's **Auto-fill** to read the signed-in account from the new Epic Games Launcher (`com.epicgames.eglv2`) as well as the old launcher.
- Fixed stale Wheel Trim recovery sessions over stock `TAGame.upk` blocking launch, and updated in-app issue reporting links to `RocketSwapDev/RocketSwap`.

# RocketSwap v2.7.2

Special Titles & Friends List Fix - December 1, 2026.

- Brought back special in-game titles for supporters and staff (Developer, Discord Admin, QA Tester, Senior/Tier 2/Tier 1 Support, VIP/Elite/Supporter). Everyone sees verified special titles automatically from a signed roster without signing in; role holders can optionally link Discord on the Donate page (Sync Discord role) to display their title.
- Fixed friends appearing offline in Rocket League while Name Spoofing or Fake Friends is active. The local proxy now relays WebSocket (HTTP 101) upgrades and bypasses decryption on Epic XMPP presence servers.

# RocketSwap v2.7.1

Game Keys & Update Fix - December 1, 2026.

- RocketSwap now downloads the Rocket League package keys it needs from data.rocketswap.dev instead of shipping them in the download. The keys are signed with the RocketSwap release key, and RocketSwap refuses any keys that aren't, or that are older than the ones it already has.
- New keys after a Rocket League update now reach you automatically: RocketSwap checks when it starts and before each launch, and keeps working offline with the keys it already has.
- Release downloads no longer include the keys.
- Settings > Feature checks shows a new Game keys row, and Custom Textures tells you when the keys haven't been downloaded yet instead of failing with a helper error.
- Fixed v2.7.0 not finding updates, the installer not downloading RocketSwap and this changelog not loading. Updates and the changelog come from the public RocketSwap_data releases again.
- Updating from v2.7.0: v2.7.0 can't find this update by itself. Download rocketswap.zip from this release, close RocketSwap and extract it into your RocketSwap folder, replacing all files. Updating from v2.6.x works normally.

# RocketSwap v2.7.0

Live Lobby & New Look - November 30, 2026.

- New look: a refreshed sidebar, a dashboard with Quick access, Settings in tabs, refreshed buttons, cards and icons, a new logo and a snowy animated background. Your accent color and background choice are now saved.
- Live lobby customization: wheel camber, arena colors, the lobby background, headlights and wheel trim now change in the lobby while Rocket League is open.
- Wheel camber is more customizable: -60 to 60 degrees, a separate rear camber, linked axles, and wheel size, width, offset and toe.
- The lobby changer now includes every map.
- Match Map: always play your matches on the arena you choose.
- Boost colors and car trim colors, both with a rainbow mode.
- Reset indicator colors, an option to remove demolition smoke, invite anyone by Epic ID, Auto GG, and live name changes in the lobby.
- Fixed custom quick chats not typing in game. They now use the real keys of your keyboard layout, and work while you hold Shift for Powerslide or Air Roll.
- Name Spoofing and Fake Friends now use RocketSwap's own local proxy instead of a third-party component, with the same results.
- Closing the game and the cleanup after it now run in the background, and opening RocketSwap while it's still closing now waits for it instead of doing nothing.
- RocketSwap redraws less while it isn't the focused window.
- Thanks to creeperr22 for the new look and the live lobby features.

# RocketSwap v2.6.7

Launch Check - November 15, 2026.

- [RS-L05] RocketSwap now checks that Rocket League actually starts after it hands the launch to Epic, Steam or Heroic. If the game has not started after 90 seconds, it tells you to start Rocket League from the launcher itself to see why, since the launcher can silently need you to sign in, install, update or verify the game. Before, the launch looked successful and nothing happened.
- Error reports for this case include the launcher and how long RocketSwap waited.
- Fixed RocketSwap telling you to verify game files (RS-P06) when the real problem was that Windows or a security app blocked one of RocketSwap's helpers from starting. It now gives the matching message, such as RS-H07 for Smart App Control or RS-H08 for access denied, and error reports include the Windows error code.
- [RS-H01] When another tool's hosts file entry redirects the game's connection, RocketSwap now says so before it tries to look up the address. Before, this showed a misleading "check your VPN or DNS" message.
- [RS-H01] When the game service address points back to your own PC, usually because of DNS filtering, an ad blocker or another game tool, RocketSwap now says that instead of saying the address could not be found.
- Error reports for unavailable player ratings now include the HTTP status, so a block can be told apart from a rate limit.

# RocketSwap v2.6.6

Game Update Launch Fixes - November 13, 2026.

- [RS-P05] Fixed launches failing with a generic RS-E01 error and "Restore other changes to these game files before enabling underglow", even for players who only use wheel camber. This happened when the game's TAGame.upk was a version RocketSwap does not recognize, usually because another tool changed it or the file is damaged. Underglow and wheel camber are now skipped for that launch with a warning to verify game files in your launcher, and everything else still launches. No game files are changed.
- If the garage menu file is a version RocketSwap does not support, only underglow is skipped and wheel camber still works.
- Fixed the warning for cars skipped by wheel camber showing the Profile Pictures and Instant Suite message instead of its own. Underglow and wheel camber warnings now use their own code, RS-P05.
- Error reports for skipped underglow and wheel camber files now include each file and its fingerprint, so a changed file can be told apart from a new game version.
- [RS-H11] When item and title swaps fail because their local connection was rejected, RocketSwap now says why instead of the generic RS-H01 message: another program such as antivirus HTTPS scanning, RocketSwap's local certificate being removed while the game was running, or Rocket League itself. Each case says what to do.
- Error reports for this case now include which kind of program made the connection (Rocket League, RocketSwap or another program, never its name), whether the local certificate was still trusted, its age and the Windows error code.
- [RS-R02] Fixed launches being blocked with "A game file changed outside this session" after the November 6 Rocket League update replaced the menu file while profile picture recovery was still pending and RocketSwap's menu changes were on. The updated file is a verified original, so recovery now finishes without writing anything.
- Fixed launches failing with a generic RS-E01 error ("Safe redirect blocked") after a Rocket League update replaced TAGame.upk under old item or title swaps, even with no features turned on. Verifying game files could not fix this. RocketSwap now adopts the verified updated file and clears the old swaps (equipped swaps are applied again), and no longer puts the pre-update file back during cleanup.
- [RS-R05] If TAGame.upk was changed by another program instead, item swaps now say so with their own message, and reports include the file fingerprints.
- Fixed items and titles failing on slower or ARM-based PCs because RocketSwap's local connection check gave up after 8 seconds. It now waits up to 30 seconds, and a timeout says so instead of asking you to check the date and time.
- Error reports no longer hide the name of the recovery session (for example NativeAvatar) as if it were a credential.
- [RS-P06] Fixed launches failing with a generic RS-E01 error when local scoreboard titles could not be prepared, for example because TAGame.upk could not be read. Titles are now skipped for that launch with a warning, everything else still launches, and reports include the file's fingerprint.
- [RS-S08] Fixed launches failing with "No Rocket League save was found" when you had saved spawned items but no save exists yet, such as after your Documents folder moved or was reset. The game now launches and creates its save, and your items are added on the next launch.

# RocketSwap v2.6.5

Moved Game Recovery & Wheel Camber Fix - November 11, 2026.

- [RS-F01] Fixed launches failing every time with "A required file is missing" after Rocket League was moved, reinstalled or partly removed while underglow, profile picture, ping or inventory changes were still waiting to be undone. RocketSwap now checks the game folder you use now: it restores its own changed files there, and if a file no longer exists anywhere there is nothing left to undo, so that part of the recovery is cleared and launch continues. Backups are always kept.
- If the game folder from the earlier session is on a drive that is not connected, recovery waits and tells you to reconnect the drive instead of clearing anything.
- Files changed by something other than RocketSwap are still never overwritten.
- Fixed underglow, wheel camber and headlights failing to prepare at launch when wheel camber was set to all cars. The November 6 Rocket League update changed one car's game files (body_berry_SF.upk), and RocketSwap refused to continue with a misleading "Restore other changes" error. That car is now supported for wheel camber again.
- If a future game update changes a car's files before RocketSwap supports the new version, wheel camber now skips just that car and shows an RS-P04 warning naming it. Other cars, underglow and headlights keep working, and no files are changed for the skipped car.

# RocketSwap v2.6.4

In-App Update Fix - November 11, 2026.

- Fixed in-app updates stopping with "RocketSwap update paused" even when nothing else was open. After RocketSwap closed, its title cleanup helper always waited 20 seconds to make sure Rocket League was closed, and the updater gave up after exactly 20 seconds. The helper now finishes within seconds when Rocket League did not run.
- The updater now waits up to a minute for RocketSwap's own cleanup to finish before asking you anything, and describes it as RocketSwap finishing up instead of a program you need to close.
- Error reports for profile pictures, underglow, ping, inventory and custom cars now include what actually failed: the step, the error type and code, and the name of a missing file (never its folder). Previously part of the report filter mistook RocketSwap's own details for private data and removed them, so some reports only said a file was missing.
- Updating from v2.6.2 or older: those versions use their own older updater, so the in-app update cannot finish. Close RocketSwap, wait 30 seconds, download rocketswap.zip from this release and extract it into your RocketSwap folder, replacing all files. Updating from v2.6.3: if "RocketSwap can't update yet" appears, wait a few seconds and select Retry. In-app updates work normally from v2.6.4.

# RocketSwap v2.6.3

Steam Launch, Repair Safety & Smarter Error Reports - November 11, 2026.

- Fixed profile pictures, underglow and other native appearance features failing to prepare on Steam installations without Epic Games. The cosmetics helper no longer looks for an Epic installation when it starts and uses the game folder selected in RocketSwap.
- [RS-R02] Fixed recovery blocking launch when the game launcher had already replaced a changed package with a verified stock revision. RocketSwap checks every file in the recovery record first, restores the files it changed, retires records for verified stock files, and keeps recovery for unknown files. Reports name the package, its hash and the recorded session.
- [RS-P04] Profile Pictures and Instant Suite now show a specific message when the installed game packages are a version they do not support yet, instead of a generic error. No game files are changed; reports include the package name and hash.
- [RS-I02] Item delivery failures now say whether the item was added or saved for the next launch, and reports include the failing step, the item runtime's own error and the Windows error code when its settings file cannot be saved, instead of a generic message.
- [RS-S07] RocketSwap detects a save helper left over from a different release, such as after an incomplete update, and refuses save changes with it so your saves are not modified by a mismatched helper. Recovery still runs. Settings diagnostics flag the mismatch, and save reports show the installed and expected helper fingerprints.
- Settings > Repair and Fix items and titles now check that the recovery files belong to this RocketSwap version before replacing anything, including repairs resumed after a restart. Recovery files from another version are refused with no files changed, and RocketSwap asks you to reinstall the complete update instead of rolling helpers back.
- Native appearance failures for profile pictures, underglow, ping and inventory now always report their recovery stage and the installed helper fingerprint.
- Fixed possible RocketSwap crashes or launch failures when the UI read the game status or checked for JoyToKey while launch preparation was updating them in the background.
- Fixed launch preparation mixing two installations when the launcher was switched, automatic launcher detection picked another launcher, or the Rocket League folder was changed mid-launch. The launcher, game folder and save profile now stay fixed until preparation finishes.
- Fixed exported preset codes showing the default Glossy finish instead of the car's equipped paint finish when the save still held an outdated paint record.
- Updating while Rocket League is running is now refused before the download, with a message to close the game first. RocketSwap's cleanup helpers stay open until the game closes, and the update needs to replace them.
- The updater now checks that every file it will replace is free, not only the save helper, and names the program or file that is in the way. You can Retry or Cancel; cancelling keeps your current version and reopens RocketSwap.
- If the updater fails, cannot start, or RocketSwap takes too long to close, a message now explains what happened and RocketSwap reopens, instead of closing silently. After a failed update it points to Settings > Repair.
- Rebuilt all bundled helpers from source, and the repair archive now records which RocketSwap version it belongs to so Settings > Repair restores only matching files.

# RocketSwap v2.6.2

Save Recovery, Helper Repair & Error Reporting - November 7, 2026.

- [RS-S05] Fixed cleanup getting stuck when a previously managed save folder was moved or removed. RocketSwap cleans reachable saves and keeps recovery records and backups for the missing saves. Recovery stays pending when the location cannot be verified.
- [RS-S06] Added specific guidance when save candidates belong to a different launcher. Reports show the selected launcher and which save types were found. RocketSwap keeps save preparation scoped to the selected launcher.
- [RS-H01] Items and titles startup retries temporary Windows hosts file locks, rereading the file to preserve unrelated entries. Persistent failures report the exact operation, Windows error code, and retry count.
- [RS-F04] Repair retries short Windows file locks and resumes blocked replacements on restart. Reports identify the affected helper and Windows error code.
- The save watchdog runs from a verified copy outside the install folder so it can continue recovery while the installed SaveDataBridge is replaced. The updater waits for running helpers from its own installation before replacing files.
- [RS-R02] Fixed stale inventory recovery blocking launch when the game launcher has already replaced ProjectX.upk with a verified stock revision. RocketSwap clears the old record without rewriting the stock file and keeps recovery for unknown files.
- Intro branding cleanup skips a WebCache entry when Windows confirms it is missing. Changed or locked files and invalid backups remain protected.
- Save reports keep the primary cause first, summarize skipped saves without filenames, and include the installed SaveDataBridge fingerprint. Inventory package rejections report the observed ProjectX.upk hash and installed helper fingerprint.
- Rebuilt the bundled save, title, inventory, and swap helpers and verified the repair archive so Settings > Repair restores the updated files.

# RocketSwap v2.6.1

Game Update Compatibility & Recovery Fixes - November 6, 2026.

- [RS-H05] Added compatibility with the verified Rocket League Update60.1 packages for item preparation and menu appearance. The updated menu retains preset support, and preparation/recovery recognizes the new inventory, menu, startup, ping and underglow packages while preserving their exact original files.
- Refreshed the game dumps: 2 new package keys and 2 title entries, plus corrected names or rarity for 7 existing items. No new item IDs were added; previous keys, legacy titles, item icons, unlock methods and paintability settings are retained.
- [RS-S02] Fixed supported game saves containing accented names or Unicode text being rejected during verification. Save text is read and written using the game's string format, while existing save validation and backup protections remain enforced.
- [RS-S05] Fixed session cleanup being blocked by a missing historical save file when its save folder is still accessible. Other saves can be cleaned normally; recovery records and backups are retained so a returning cloud or rotating save remains recoverable.
- [RS-H01] Improved items and titles startup reliability. lingering local connections are closed during shutdown, the required local port is reserved before preparation, and port failures distinguish a detected listening service from Windows restrictions. Startup now shows specific recovery advice instead of always asking users to restart.
- Refreshed the bundled save and title helpers and their verified repair archive so Settings > Repair restores the corrected files.

# RocketSwap v2.6.0

Wheel Camber & Instant Suite Update - Nov 2, 2026.

- Improved custom-car rendering by reapplying the model pack's authored materials after stock paint updates. Packs with HideWheels can hide the original visual wheels and clear their mesh resources; changes remain scoped to a successfully loaded local custom model, preserving vehicle handling and other players' cars.
- Added verified appearance-preparation caching for headlights and cosmetic credits. Repeat launches can reuse prepared edits when the game packages, keys and saved settings still match; changed or corrupt cached data is rebuilt.
- Added coordinated preparation and recovery for Custom Cars, Wheel Trim, Headlights and cosmetic credits. Original files are verified and restored after game exit, and interrupted-launch recovery restores the new visual layers before preparing another session.
- Added Custom Cars: import compatible ZIP model packs, choose a saved model, and apply it locally to Octane when launching through RocketSwap. Octane handling is preserved; disable Octane wheel camber before using a custom model.
- Added Wheel Trim with a custom color picker or animated rainbow mode, adjustable animation speed, and saved settings for the local car. Changes apply on the next launch through RocketSwap.
- Added Headlights with a custom headlight color picker and saved enable setting. The effect applies to the local car on the next RocketSwap launch; color support depends on the car body.
- Updated the app fonts: Arial for interface text and Segoe UI for page headings and large values. Fallback fonts keep the interface readable when the preferred Windows fonts are unavailable.
- Added Item Swapping > Credits with a local cosmetic credit amount and Spawn credits / Delete credits controls. The saved amount applies on the next RocketSwap launch and changes the display only; cosmetic credits cannot be spent.
- Fixed Car Colors palette persistence: removing a custom row now saves immediately and updates other palette views. Restore default saves an explicit default selection so old live palette rows do not return; failed writes retain the previous saved choice and restore the editor selection.
- Fixed Epic installations showing "Launcher not found" when Rocket League is registered in newer .egi / InstallHelper records without the old .item manifest folder. LauncherInstalled.dat and a valid manually saved game folder are also supported, while existing Epic and Steam detection remains available.
- Refined the dark theme, accent-button text contrast and selected-item highlights. Sliders now use a clearer vertical grip and wider value fields; the title bar has a cleaner layout.
- Refreshed the item, package-key and game-title catalogs : 94 additional products, 6 additional selectable titles, updated item metadata and paintability, and 23 additional valid package keys. Retained existing keys and legacy titles, synchronized all helper catalogs/key files, and added 48 locally recovered item icons.
- Added Wheel Camber in Miscellaneous: adjustable 0-45 degree inward wheel tilt, saved enable/angle settings, a searchable car selector, and selected-car or all-supported-car preparation. The effect applies to the local car; restart through RocketSwap after changing it. Verified per-car caches reduce repeat preparation and avoid rebuilding camber when underglow settings change.
- Added Instant Suite for post-match automation: automatically queue the previous mode, stay on results, enter Freeplay using the last arena, or return to the main menu, with a configurable 0-30 second delay. Casual and private matches can be included separately; private matches do not auto-queue.
- Added local import of BakkesPlugins/BakkesMod v2, v3 and v4 community car codes, plus a Browse cars shortcut. Existing RocketSwap RS1 and RS2 codes remain supported.
- Preset codes now save into Rocket League's real Garage preset list. Create a new slot or explicitly confirm replacement of a named existing slot, without changing the active in-game preset. Export reads the selected saved slot without requiring Customize Car to be open.
- Refreshed Preset codes with a compact Import/Export toolbar, searchable saved designs, thumbnails and focused Preview, Copy code and Save to game actions, including Blue/Orange team previews and improved narrow-window layouts.
- Fixed imported preset team colors and paint-finish serialization, including white/custom colors. Matching palette colors are reused, and unavailable new colors are rejected before saving instead of producing invalid color IDs.
- Fixed community codes with omitted optional items retaining an old decal or accessory. Empty optional slots are cleared, and replacing a Garage slot removes only that slot's stale replay choices so an old local decal does not return on the next launch.
- Improved automatic save detection and validation using the selected launcher, compatible profile families and active Steam account context when available. Unsupported unrelated or future-dated saves no longer outrank a compatible profile. Interrupted preset writes retain verified backups and refuse to overwrite externally changed saves.
- Fixed intermittent RocketSwap crashes from legacy-controller polling. Disabled Quick Chats and scoreboard overlays no longer sample controllers unnecessarily; unambiguous Xbox bindings use XInput, while legacy driver calls run in an isolated helper so a driver failure does not terminate the main app.
- Improved launch, cleanup and recovery handling: stopped false previous-session crash reports when logs are missing or stale, avoided starting a fresh item/title connection while the game is already running, and retained original preparation and cleanup failure details.
- Improved item/title settings reloads during temporary file locks and handling of disconnected or reset connections. Already-restored supported game files and missing disposable cache files are handled more reliably, while unknown file changes and invalid backups remain protected.
- Fixed special scoreboard titles becoming faded or hidden when Rocket League refreshes the scoreboard. Disabling a title or letting its presence expire restores the original title appearance.
- Improved recovery after interrupted launches with Rank Spoofer and custom season rewards, preserving title hooks and restoring verified game files in the correct order.

# RocketSwap v2.5.1

Offline Spawning & Launch Recovery Update - Unreleased. Changes from v2.5.0.

- Fixed save discovery on shared PCs: Launcher context and compatible-save validation now guide automatic detection, with the active Steam account used when available. Unsupported unrelated saves stay untouched, including future-dated older snapshots.
- Added bounded save validation and distinct save/recovery messages. Recovery records the exact files and local item ownership before writing, retains backups when a required save is unavailable, and keeps the original launch failure alongside cleanup details.
- Fixed local Epic display-helper startup when an encrypted certificate identity remains without its ownership marker, preserving the orphan for recovery and creating a fresh owned identity through the normal trust flow.
- Added a saved 0-200% underglow brightness slider in Miscellaneous. 100% keeps the previous brightness; changes apply to garage and match lighting on the next launch, and toggling underglow preserves the chosen value.
- Reworked items queued while Rocket League is closed to deliver automatically through the acknowledged local reward inbox after launching, using the same saved item IDs. Pending rewards are kept out of save pre-insertion and inventory refreshes until acknowledged so they can reach the NEW ITEM reveal.
- Improved queued-item replay with batched delivery, retries, same-session duplicate prevention, and restoration after a new game session or connection. Rejected or unacknowledged pending rewards retain their IDs for retry.
- Fixed repeated swap cleanup failing against an inactive journal's old baseline after a lower underglow or color layer had already been restored. Active recovery still verifies its original backup and preserves unrecognized external changes.
- Skipped unnecessary Alpha Boost color-helper startup when no color-recovery record exists. Pending recovery remains mandatory and keeps its records if its helper is unavailable.
- Corrected game-folder detection for nested Epic and Steam installations, preparation for the selected launcher, manual-folder fallback, and folder paths containing non-ASCII characters. Missing game folders are rejected before package preparation.
- Added menu banner and preset-bridge compatibility for the newer supported game-menu revision, including native profile-picture preparation and restoration of that revision's exact original menu.
- Replaced several generic RS-E01 failures with specific guidance for helper startup, Windows Application Control, missing files, recovery verification, and incompatible decal packs. Menu appearance warnings now distinguish unsupported game revisions from missing assets, backup, cleanup, and file-access failures.
- Added focused regression coverage for offline rewards, stable IDs, rotating saves, recovery ownership, game-folder selection, public error privacy, menu revisions, and underglow brightness. Targeted in-game QA is still required for affected users' launch/recovery cases, offline item reveals, and visual brightness.

# RocketSwap v2.5.0

Preset Sharing & Reliability Update - October 21, 2026.

- Added shareable car preset codes for both Blue and Orange designs, including equipped items, painted variants, paint finishes, colors, a preset name, and an optional creator. New exports use shorter RS2 codes; existing RS1 codes remain readable.
- Added a separate Preset codes tab with import previews and a persistent local design library. Saved designs support Copy code, Expand/Collapse, Delete, and Equip; collapse state is remembered and identical imports do not create duplicate entries.
- Added direct local spawning of custom title text, color, and glow, with a refreshed title editor, color wheels, HEX controls, previews, and separate Spawn and Swap actions.
- Added focused local developer-title diagnostics for missing scoreboard titles and RocketSwap crash investigations.
- Added a Close button on the Launch page to request normal Rocket League exit, wait for the game to stop, and then restore the local session. Incomplete recovery retains its backups and reports the affected step.
- Added German as a selectable interface language, with translated navigation and common controls.
- Added preset-code corruption checks, bounded decompression, saved-design validation, loadout verification, and rollback attempts after failed imports. Replaced recursive OLE clipboard restoration in the new live-export flow with copied clipboard data.
- Live car-preset export and equip require launching Rocket League through RocketSwap and opening Garage > Customize Car. Removing a saved design only removes its library entry.
- Improved preset import ownership checks for filtered or stacked painted items, normalized inventory IDs, and variants shared by both teams. Missing items are spawned only after an explicit verified-missing result; uncertain ownership stops the import to avoid duplicates.
- Normal RocketSwap exit requests, including the window close button, Alt+F4, and tray Exit, now show "Please close Rocket League first." while the game is running. Windows shutdown and forced process termination are not blocked.
- Reworked Car Colors with installed-game palette previews, editable swatches, custom primary and secondary rows, gradients, and clearer Save palette and Restore default controls.
- Corrected swap-paint selection to follow the replacement item's paint support, and improved painted-package layout preservation and swap-operation coordination.
- Item spawning now preserves the selected item, paint review, search, filters, and catalogue page instead of resetting navigation after success.
- Improved scoreboard MMR and peak displays with persistent last-known ratings, clearer cached-value labels, fallback rating lookup, preservation of unaffected playlists, and fewer partial or unavailable-value placeholders.
- Improved Discord Rich Presence classification for Freeplay, replays, and matches. Ranked activity can show the confirmed playlist, available MMR, score, remaining time, and overtime. Presence clears when Rocket League closes, connects to the signed-in Discord account, and includes a Join The Discord button.
- Improved Discord IPC handling for incomplete or disconnected replies, with bounded reads instead of waiting indefinitely for missing frame data.
- Updated Magic Rank artwork to the pinned IngameRank tier and division PNGs, retaining their license and attribution.
- Moved JoyToKey controls from Launch to Settings, with an On/Off button and Detected / Not detected status.
- Strengthened local spawned-inventory cleanup and launch replay using the existing persistent registry and a session-recovery watcher. RocketSwap selections are retained; this does not remove officially owned account inventory.
- Improved original-menu restoration and coordination with season-reward rollback so one recovery operation cannot put the RocketSwap menu advertisement back after another removes it.
- Refined dropdowns, dialogs, navigation, and compact-window layouts. Stats-exporter setup now normalizes its section and ports while preserving unrelated configuration and an existing packet-rate revert choice.
- Updated custom-decal import and recovery around the No Decal (SkinID 0) workflow; the owned-decal replacement-target selector has been removed.
- Added local underglow with an Underglow tab in Rocket League's Customize Car menu, separate Blue/Orange settings, mode selection, color previews, and corrected icon proportions. In-match lights apply only to the local player's car.
- Replaced the profile-picture overlay with native in-game portraits, corrected color and alpha handling, and fixed scoreboard and Play-button freezes. Profile pictures have their own Miscellaneous tab; native profile pictures and Rank Spoofer cannot be enabled together.
- Restored online connectivity for Rocket League Windows build 10897 by preserving the official authenticated persistent connection. Local live-item delivery now uses a separate session-token-protected inbox with game acknowledgements, stable item IDs, batched delivery, retries, and reconnect handling.
- Reworked Ping Spoof to use the local controller's existing ping-reporting function while retaining the real ping on the local display. Fixed and random-range settings apply after restarting Rocket League through RocketSwap.
- Preserved locally spawned preset selections across session cleanup and replay, while respecting subsequent normal-play changes. Fixed spawned paint finishes reverting during gameplay and goal respawns.
- Fixed Spawn selected validation so selected-item batches use their own checks.
- Improved Name Spoofer account lookup for batched player responses and the updated account route, preserving other players and authentication/error responses. Moved proxy startup after package preparation and prevented stale cleanup/watchdog processes from restoring over a newer proxy session.
- Fixed an old RocketSwap session's cleanup removing a newer session's local item connection during relaunches or version changes, which could prevent spawned items from appearing in online matches.
- Reused RocketSwap's certificate identity across launches with Windows user-encrypted key storage and exact certificate ownership checks. Added Settings > Automatic certificate removal; it is off by default, so the owned certificate remains trusted unless removal is enabled. Proxy settings are still restored when the session ends.
- Reduced repeated item/title and paint-finish launch preparation by speeding up package key selection while preserving full package validation and recovery.
- Added verified preparation caches for native profile pictures and underglow, with rebuilds after game, image, settings, or patcher changes. Missing or corrupt cache entries are rebuilt; recovery retains verified original-package backups.
- Simplified Miscellaneous navigation and camera/profile-picture panels, placing Underglow after Performance. Native appearance, ping, and inventory preparation keep recovery journals and restore only recognized session changes.
- Full in-game preset-code export/equip and local-title behavior in public matches and after goal respawns still need targeted QA. - Removed the catalogue-wide Spawn all toolbar shortcut. Individual spawning, Spawn selected, and Spawn all paints remain available. - Removed the separate Fix overlays / Revert card from Settings; the Fix items and titles connection control remains available.

# RocketSwap v2.4.1

Role Styles & Guest Access Update — October 5, 2026. This release only changed
account features that were removed in 2.6.7.

# RocketSwap v2.4.0

Changes from v2.3.2.

## Added

- **Custom quick chats:** create your own messages for global or team chat, with keyboard and controller shortcuts.
- **Custom sounds:** import MP3 clips for flip resets, the Standard goal explosion, and crossbar hits, with clip previews and options to restore the original sounds.
- **Donate page:** a dedicated place to support RocketSwap and view supporter information.
- **Donation reminders:** the first eligible use of v2.4.0, including after upgrading from v2.3.2, shows a reminder with Donate and Close buttons. A clear 10-second countdown runs before Close becomes available. Reminders repeat every 7–14 days. Donations remain optional.
- **Lobby arena selection:** choose from 10 supported lobby backgrounds, or return to the game default. Restart Rocket League through RocketSwap to apply your selection.
- **Paint appearance:** Gold, Rose Gold, White Gold, Onyx, and Platinum appear alongside the existing paints in one picker for compatible spawned items.
- **Player Platforms overlay:** show PC, PlayStation, Xbox, and Nintendo Switch icons beside scoreboard ranks.
- **Animated page backgrounds:** optional Constellation and Starfield backgrounds in Settings.

## Improved

- Refreshed Equip Items and item-swap layouts with more consistent controls, clearer item reviews, and better scrolling.
- Expanded presets with export, import previews, and a searchable saved-preset library for spawned items and item swaps.
- Improved title management with clearer Swap and Spawn actions, searchable title swaps, and a Revert all option.
- Reworked the Camera page with grouped range cards, a compact enable control, and clearer instructions for applying changes.
- Added Heroic launcher artwork and clearer launcher availability labels.
- Updated several navigation icons, including Donate, Presets, Miscellaneous, and notifications.
- Improved repair feedback and added **Settings → Fix items and titles → Fix connection** for item/title connection failures, including “items and titles were skipped.” Close Rocket League before using it.
- Improved **Fix overlays** and added Revert to restore the previous packet rate while preserving other game settings.
- Improved the MMR Tracker with separate session changes, wins, losses, and streaks for each ranked playlist.
- Refreshed the dashboard and published-update views, and added a persistent banner when a newer version is available.

## Fixed

- Improved restoration of locally spawned items after restarting or reconnecting, with stable item IDs, fewer duplicate entries, and recovery from interrupted inventory writes.
- Fixed custom decal texture handling for texture formats, mip levels, and transparency. Invalid artwork is rejected, and original decal redirects are restored correctly.
- Made the Discord main-menu advertisement temporary, with restoration after RocketSwap game sessions and recovery from failed or interrupted launches.
- Fixed registered painted bodies, including Octane, losing their paint during loadout refreshes.

## Defaults

- **All gameplay overlays now default to off** on fresh installations or when no saved overlay settings exist: MMR Tracker, Ball Speed, Magic Rank, Scoreboard MMR, and Player Platforms.
- Existing saved settings are preserved when updating. FPS and input overlays, tracking, custom quick chats and sounds, and other optional feature switches remain off until enabled.
