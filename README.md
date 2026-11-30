<p align="center">
  <a href="https://rocketswap.dev/"><img src=".github/readme/banner.svg" width="100%" alt="RocketSwap: Rocket League customization for Windows. Native, fast and open source. rocketswap.dev"></a>
</p>

<p align="center">
  <a href="https://rocketswap.dev/"><img alt="Website: rocketswap.dev" src="https://img.shields.io/badge/website-rocketswap.dev-5e6ad2?style=for-the-badge"></a>
  <a href="https://discord.gg/Gfdvwjdwz4"><img alt="Discord: join the server" src="https://img.shields.io/badge/Discord-join%20the%20server-5e6ad2?style=for-the-badge"></a>
  <a href="https://github.com/AC-Storm-YT/RocketSwap_data/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/AC-Storm-YT/RocketSwap_data?style=for-the-badge&label=release&color=18c7c0"></a>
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
      <p align="left"><b>Make it yours</b>: arena and car colors, wheel camber and trim, headlights, underglow, lobby backgrounds and custom textures.</p>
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

<details>
<summary><b>Items and inventory</b>: swap, spawn, equip and titles</summary>

| Feature | What it does |
|---|---|
| **Items** | Browse every item by category and rarity. **Swap** changes how an item you own looks; **Spawn** adds an item to your local inventory. |
| **Equip Items** | Equip spawned items and see everything you have swapped or spawned in one place. |
| **Titles** | Browse the title catalog or make a custom title. |
| **Presets** | Save a full setup as a preset, share it as a code and import codes from others. |

</details>

<details>
<summary><b>Look and feel</b>: textures, colors, camber, lobby and more</summary>

| Feature | What it does |
|---|---|
| **Custom Textures** | Use your own images for decals, balls and the boost meter. |
| **Arena and car colors** | Pick any color for the blue and orange teams and for your car. |
| **Wheel camber, trim and headlights** | Tilt your wheels, recolor wheel trim and change headlight colors. |
| **Underglow** | Add a glow under your car. |
| **Lobby and camera** | Change the main menu background and camera settings. |
| **Custom cars and sounds** | Load custom car bodies and replace in-game sounds (goal, crossbar, flip reset) with your own MP3s. |

</details>

<details>
<summary><b>Game tools</b>: workshop maps, launch, quick chat and profiles</summary>

| Feature | What it does |
|---|---|
| **Workshop Maps** | Browse, download and load community maps into the game. |
| **Launch** | Start Rocket League through Epic Games, Steam or Heroic with RocketSwap's changes ready. |
| **Quick Chat** | Write your own quick chats and bind them to keys or controller buttons. |
| **Rank and name display** | Change how ranks and names look on your screen. |
| **Profile pictures** | Pick the avatar shown for you in game. |
| **Ping and performance** | Network diagnostics and performance options. |

</details>

<details>
<summary><b>Overlays and tracker</b>: live stats while you play</summary>

| Feature | What it does |
|---|---|
| **Overlays** | MMR, ball speed, rank, scoreboard MMR, player platforms and input overlays drawn over the game. |
| **Tracker** | Session record, win rate, goals, saves, shots and full match history. |

</details>

<details>
<summary><b>The app</b>: updates, console, languages and repair</summary>

| Feature | What it does |
|---|---|
| **Updates** | Downloads new versions from GitHub releases and refuses any package that isn't signed with the RocketSwap release key. |
| **Console** | Shows what RocketSwap is doing, with copyable error reports. |
| **Languages** | English, Spanish, French and German. |
| **Repair** | Restores the original game files if something goes wrong. |

</details>

## Download

1. Go to **[rocketswap.dev](https://rocketswap.dev/)** or the [latest release](https://github.com/AC-Storm-YT/RocketSwap_data/releases/latest).
2. Run the installer. RocketSwap needs **Windows 10 or 11 (64-bit)** and Rocket League from **Epic Games** or **Steam**.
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
| `NEW INSTALLER/` | The installer |
| `assets/` | Catalogs, icons, fonts and images the app ships with |
| `third_party/` | Dear ImGui, nlohmann/json and miniz |

## Contributing

Bug reports, fixes and new features are welcome. Please read **[CONTRIBUTING.md](CONTRIBUTING.md)** before opening a pull request, and talk to us on [Discord](https://discord.gg/Gfdvwjdwz4) before starting something big.

<p align="center"><img src=".github/readme/divider.svg" width="100%" alt=""></p>

## License

RocketSwap is licensed under the **GNU General Public License v3.0**: see [LICENSE](LICENSE). Third-party code keeps its own license: Dear ImGui, nlohmann/json and miniz in `third_party/` (all MIT), and the notices in `assets/licenses/`.

The artwork in `.github/readme` was made for this repository. RocketSwap is not affiliated with Psyonix or Epic Games.

<p align="center">
  <a href="https://rocketswap.dev/"><b>rocketswap.dev</b></a> ·
  <a href="https://discord.gg/Gfdvwjdwz4"><b>Discord</b></a> ·
  <a href="https://github.com/AC-Storm-YT/RocketSwap_data/releases/latest"><b>Releases</b></a>
</p>
