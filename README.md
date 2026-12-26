<p align="center">
  <a href="https://rocketswap.dev/"><img src=".github/readme/banner.svg" width="100%" alt="RocketSwap: Rocket League customization app for Windows. rocketswap.dev"></a>
</p>

<p align="center">
  <a href="https://rocketswap.dev/"><img alt="Website: rocketswap.dev" src="https://img.shields.io/badge/website-rocketswap.dev-5e6ad2?style=for-the-badge"></a>
  <a href="https://discord.gg/Gfdvwjdwz4"><img alt="Discord: join the server" src="https://img.shields.io/badge/Discord-join%20the%20server-5e6ad2?style=for-the-badge"></a>
  <a href="https://github.com/RocketSwapDev/RocketSwap/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/RocketSwapDev/RocketSwap?style=for-the-badge&label=release&color=18c7c0"></a>
  <a href="LICENSE"><img alt="License: GPL-3.0" src="https://img.shields.io/badge/license-GPL--3.0-5e6ad2?style=for-the-badge"></a>
  <br>
  <img alt="Windows 10 / 11 x64" src="https://img.shields.io/badge/Windows-10%20%2F%2011%20x64-2f80ed?style=for-the-badge">
  <img alt="C++20" src="https://img.shields.io/badge/C%2B%2B-20-18c7c0?style=for-the-badge">
  <img alt="Direct3D 11" src="https://img.shields.io/badge/Direct3D-11-18c7c0?style=for-the-badge">
  <img alt=".NET 10" src="https://img.shields.io/badge/.NET-10-18c7c0?style=for-the-badge">
</p>

<p align="center">
  <b><a href="#highlights">Highlights</a></b> ·
  <b><a href="#screenshots">Screenshots</a></b> ·
  <b><a href="#features">Features</a></b> ·
  <b><a href="#download">Download</a></b> ·
  <b><a href="#building-from-source">Building</a></b> ·
  <b><a href="#project-layout">Layout</a></b> ·
  <b><a href="#contributing">Contributing</a></b> ·
  <b><a href="#license">License</a></b>
</p>

**RocketSwap** is a free Windows app for customizing Rocket League on your own PC. Swap or spawn items, recolor arenas and cars, load workshop maps, add in-game overlays and much more, all from one fast native app. It's written in C++ with a Direct3D 11 interface, and it updates itself from signed GitHub releases.

Get it at **[rocketswap.dev](https://rocketswap.dev/)**.

> [!IMPORTANT]
> RocketSwap is a fan-made project. It is **not affiliated with, endorsed by or supported by Psyonix or Epic Games**. Rocket League and its items are trademarks of their owners. RocketSwap changes game files and memory on your own computer: use it at your own risk, and only with a copy of the game you own.

<p align="center"><img src=".github/readme/divider.svg" width="100%" alt=""></p>

## Highlights

<table>
  <tr>
    <td width="33%" valign="top" align="center">
      <img src=".github/readme/icon-items.svg" width="56" alt=""><br>
      <p align="left"><b>Every item, one click</b>: browse thousands of wheels, decals, toppers, boosts, explosions and car bodies, then swap their look or spawn them into your local inventory.</p>
    </td>
    <td width="33%" valign="top" align="center">
      <img src=".github/readme/icon-colors.svg" width="56" alt=""><br>
      <p align="left"><b>Make it yours</b>: arena and car colors, wheel camber and trim, headlights, boost and car trim colors, lobby backgrounds and custom textures.</p>
    </td>
    <td width="33%" valign="top" align="center">
      <img src=".github/readme/icon-workshop.svg" width="56" alt=""><br>
      <p align="left"><b>Workshop maps</b>: browse, download and load community maps without copying files by hand.</p>
    </td>
  </tr>
  <tr>
    <td width="33%" valign="top" align="center">
      <img src=".github/readme/icon-overlays.svg" width="56" alt=""><br>
      <p align="left"><b>Overlays and tracker</b>: live MMR, ball speed, ranks and input overlays in game, plus a session tracker with match history.</p>
    </td>
    <td width="33%" valign="top" align="center">
      <img src=".github/readme/icon-presets.svg" width="56" alt=""><br>
      <p align="left"><b>Presets you can share</b>: save a whole setup as a preset and share it as a short code.</p>
    </td>
    <td width="33%" valign="top" align="center">
      <img src=".github/readme/icon-native.svg" width="56" alt=""><br>
      <p align="left"><b>Native and light</b>: a C++20 / Direct3D 11 app with no browser engine, and updates that are checked against a signature before they install.</p>
    </td>
  </tr>
</table>

## Screenshots

<table>
  <tr>
    <td width="50%"><img src=".github/readme/screens/items.png" alt="Items page: a grid of wheels to swap or spawn"><p align="center"><sub><b>Items</b>: swap or spawn any item</sub></p></td>
    <td width="50%"><img src=".github/readme/screens/arena-colors.png" alt="Arena Colors: color wheels for the blue and orange team"><p align="center"><sub><b>Arena colors</b>: pick your own team colors</sub></p></td>
  </tr>
  <tr>
    <td width="50%"><img src=".github/readme/screens/workshop.png" alt="Workshop Maps page with map thumbnails"><p align="center"><sub><b>Workshop maps</b>: load community maps</sub></p></td>
    <td width="50%"><img src=".github/readme/screens/overlays.png" alt="Overlays page with in-game overlay settings"><p align="center"><sub><b>Overlays</b>: in-game HUD settings</sub></p></td>
  </tr>
</table>

<p align="center"><img src=".github/readme/divider.svg" width="100%" alt=""></p>

## Features

<sub>✅ **Working** &nbsp;·&nbsp; 🧪 **In testing** &nbsp;·&nbsp; 🔬 **Experimental** &nbsp;·&nbsp; ⚠️ **Work in progress**</sub>

<table>
  <tr>
    <td width="50%" valign="top">
      <b>🎨 Items &amp; Inventory</b><br><br>
      ✅ <b>Titles</b> — catalog &amp; custom colored titles<br>
      ✅ <b>Local Item Spawning</b> — add items locally, including painted<br>
      ✅ <b>Item Swaps</b> — wheels, decals, boosts, cars &amp; more<br>
      ✅ <b>Player Anthem Swaps</b><br>
      ✅ <b>Custom Paints</b> &amp; <b>Alpha Boost Colors</b><br>
      ✅ <b>Preset Codes</b> — BakkesMod compatible
    </td>
    <td width="50%" valign="top">
      <b>🎮 Gameplay Tools</b><br><br>
      ✅ <b>Workshop Maps</b> — browse, download &amp; load<br>
      ✅ <b>In-Game Workshop Menu</b> — switch pre-installed maps, search &amp; live-install downloads &amp; launch Freeplay (`F9` / `LB + RB + Back`)<br>
      ✅ <b>Instant Suite</b> — post-match actions<br>
      ✅ <b>Custom Quick Chats</b> — keyboard &amp; controller binds<br>
      ✅ <b>Custom Sounds</b> — goal, crossbar &amp; flip reset MP3s<br>
      🔬 <b>Match Map</b> — play matches on your chosen arena<br>
      🔬 <b>Invite by Epic ID</b> · <b>Auto GG</b> · <b>Hide Demo Smoke &amp; BOOM! Text</b>
    </td>
  </tr>
  <tr>
    <td width="50%" valign="top">
      <b>🚗 Car &amp; Lobby Customization</b><br><br>
      ✅ <b>Car &amp; Team Colors</b> — car, blue &amp; orange arenas<br>
      ✅ <b>Custom Lobby</b> · <b>Profile Pictures</b> · <b>Extended Camera</b><br>
      ✅ <b>Wheel Camber</b> · <b>Wheel Trim</b> · <b>Headlights</b><br>
      🔬 <b>Live Lobby Changes</b> — updates while the game is open<br>
      🔬 <b>Advanced Camber</b> — −60° to 60°, rear, size, width, offset &amp; toe<br>
      🔬 <b>Every Map in Custom Lobby</b><br>
      🔬 <b>Custom Boost &amp; Car Trim Colors</b> (with rainbow mode)<br>
      🔬 <b>Custom Reset Indicator Colors</b>
    </td>
    <td width="50%" valign="top">
      <b>🏆 Ranks &amp; Identity</b><br><br>
      ✅ <b>Custom Rank</b> — set your rank, playlist &amp; season rewards<br>
      ✅ <b>Custom Ping</b> — set a custom ping value (0–999 ms)<br>
      ✅ <b>Custom Display Name</b> — unlimited local name changes<br>
      ✅ <b>Custom Friends List</b> — add entries to your local friends list<br>
      🔬 <b>Live Name Changes</b> in the lobby<br><br>
      <b>📊 Overlays &amp; Stats</b><br><br>
      ✅ <b>Rank &amp; MMR Overlay</b> — Magic Rank, scoreboard MMR &amp; platforms<br>
      ✅ <b>Ball Speed</b> · <b>FPS / Frame-Time</b> · <b>Controller / Keyboard Input</b><br>
      ✅ <b>Session Tracker &amp; Match History</b>
    </td>
  </tr>
  <tr>
    <td width="50%" valign="top">
      <b>🖼️ Custom Textures</b><br><br>
      ✅ <b>Custom Decals</b> · <b>Custom Balls</b><br>
      ✅ <b>Custom Boost Meters</b> · <b>Custom Cars</b><br>
      🧪 <b>Decal Studio</b> — 3D decal painter &amp; ZIP exporter
    </td>
    <td width="50%" valign="top">
      <b>⚙️ App</b><br><br>
      ✅ <b>Epic Games, Steam &amp; Heroic</b> · <b>Signed Auto-Updates</b><br>
      ✅ <b>Repair Tool &amp; Error Reports</b> · <b>Discord Rich Presence</b><br>
      ✅ <b>EN / ES / FR / DE</b> · <b>Refreshed UI &amp; Snow Background</b><br>
      🧪 <b>RLBot</b> — play offline against community AI bots (powered by <a href="https://rlbot.org">RLBot</a>)
    </td>
  </tr>
</table>

## Uninstalling RocketSwap

![RocketSwap uninstall options](.github/readme/screens/uninstall.png)

Close Rocket League, then choose **Settings → General → Maintenance → Uninstall**. RocketSwap closes and opens **Uninstall.exe**. You can also run it directly from the installation folder. Choose a removal option and review the confirmation before proceeding.

- **Remove the app only** removes this copy's program files and the desktop shortcut if it points to this installation.
- **Full removal** also removes shared RocketSwap data for this Windows account, including profiles and recovery data, and recognized program files from adjacent Setup backups. This affects other copies of RocketSwap.

Both options remove **RocketSwap Local Root CA** from the current Windows account. Other copies may ask you to trust it again.

Restore any custom textures or graphics settings you want to undo first. The uninstaller leaves Rocket League and its saves in place. A temporary batch file removes the uninstaller and itself after you close the results window.

## Graphics and FPS

Open **Settings → Performance** to try Potato, Competitive, Balanced or Ultra, or adjust individual settings. With Rocket League closed, select **Apply**. The first change saves a backup next to `TASystemSettings.ini`. **Restore** resets the graphics options managed by RocketSwap.

To compare performance, enter Free Play, switch to RocketSwap, select **Start baseline** and return to the game. After a five-second warm-up, RocketSwap measures 30 seconds of gameplay. Keep RocketSwap open, close the game, apply the preset, then repeat the same scene using **Compare**. Lower render scales can soften the image.

[Preview the Performance tab](.github/readme/screens/performance.png)

## Download

1. Go to **[rocketswap.dev](https://rocketswap.dev/)** or the [latest release](https://github.com/RocketSwapDev/RocketSwap/releases/latest).
2. Run the installer. RocketSwap needs **Windows 10 or 11 (64-bit)** and Rocket League from **Epic Games** or **Steam**.
   To install on another drive, choose **Browse** and select a folder. Setup uses a dedicated `RocketSwapApp` subfolder and remembers the location after a successful install. Choose **Reset** to return to `%APPDATA%\RocketSwapApp`.
3. Open RocketSwap. If your Rocket League folder isn't found automatically, pick it in **Settings**. Then launch the game from the **Launch** page.

RocketSwap keeps itself up to date. Every update is checked against the RocketSwap signing key before it's installed.

<p align="center"><img src=".github/readme/divider.svg" width="100%" alt=""></p>

## Building from source

RocketSwap builds on **Windows 10 / 11 x64** only.

| Tool | Version | Used for |
|---|---|---|
| Visual Studio | 2026 (18) or 2022, with **Desktop development with C++** | The app, CMake and Ninja |
| .NET SDK | 10.0 | The C# helper programs in `tools/` |
| Python | 3.13 | The Python helpers (built with PyInstaller) |
| Java | any recent JRE | Compiling the in-game ActionScript menus |

1. **Get the helper programs.** The prebuilt helpers (about 1.3 GB) aren't stored in git. This script copies them out of the latest release into `assets/tools`:

   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File tools\get-helpers.ps1
   ```

2. **Build the app** from a *Developer PowerShell for VS*:

   ```powershell
   cmake --preset release
   cmake --build --preset release --target RocketSwap
   ```

   The app is written to `build\release\bin\RocketSwap.exe`, with its assets next to it.

3. **Run the tests** that cover your change. Each one is its own CMake target. Some take an empty scratch folder, for example:

   ```powershell
   cmake --build --preset release --target RocketSwapUpdateSignatureContracts
   build\release\bin\RocketSwapUpdateSignatureContracts.exe "$env:TEMP\rs-signature-test"
   ```

<details>
<summary><b>Full release builds, helpers and signing</b></summary>

A full release rebuilds every helper, runs all the contract tests and makes the portable package. See **[HOW_TO_REBUILD.md](HOW_TO_REBUILD.md)** for the complete steps, **[RELEASE.md](RELEASE.md)** for publishing and update signing, and **[BUILD_INSTALLER.md](BUILD_INSTALLER.md)** for the installer.

</details>

## Project layout

| Path | What's there |
|---|---|
| `src/app` | App startup, window, settings, updates and Discord presence |
| `src/ui` | The interface: pages, components, navigation and theme |
| `src/backend` | Everything that talks to the game: items, presets, overlays, tracker and workshop |
| `src/update` | Update package signature checks |
| `tools/` | Helper programs (C#, Python, ActionScript), build scripts and tests |
| `installer/` | The installer |
| `assets/` | Catalogs, icons, fonts and images the app ships with |
| `third_party/` | Dear ImGui, nlohmann/json and miniz |

## Contributing

Bug reports, fixes and new features are welcome. Please read **[CONTRIBUTING.md](CONTRIBUTING.md)** before opening a pull request and **[TESTING.md](TESTING.md)** for how to test it, and talk to us on [Discord](https://discord.gg/Gfdvwjdwz4) before starting something big. Found a security problem? See **[SECURITY.md](SECURITY.md)** and report it privately.

<p align="center"><img src=".github/readme/divider.svg" width="100%" alt=""></p>

## License

RocketSwap is licensed under the **GNU General Public License v3.0**: see [LICENSE](LICENSE). Third-party code keeps its own license: Dear ImGui, nlohmann/json and miniz in `third_party/` (all MIT), and the notices in `assets/licenses/`. Offline bot matches are powered by **[RLBot](https://rlbot.org)** ([github.com/RLBot](https://github.com/RLBot), MIT License — see `assets/licenses/RLBot.LICENSE.txt`).

The artwork in `.github/readme` was made for this repository. RocketSwap is not affiliated with Psyonix or Epic Games.

<p align="center">
  <a href="https://rocketswap.dev/"><b>rocketswap.dev</b></a> ·
  <a href="https://discord.gg/Gfdvwjdwz4"><b>Discord</b></a> ·
  <a href="https://github.com/RocketSwapDev/RocketSwap/releases/latest"><b>Releases</b></a>
</p>
