# Testing RocketSwap

How to check a change before it's merged: which tests to run, how to run them, how to try a build safely in the game, and how to report what you checked. For building, see [Building from source](README.md#building-from-source) and [HOW_TO_REBUILD.md](HOW_TO_REBUILD.md).

**Contents:** [Ground rules](#ground-rules) · [Which tests to run](#which-tests-to-run) · [C++ tests](#c-tests) · [C# helper tests](#c-helper-tests) · [Python helper tests](#python-helper-tests) · [Trying a build](#trying-a-build) · [In-game checklist](#in-game-checklist) · [Reporting results](#reporting-results)

## Ground rules

- **Never point a test at your installed game.** Tests use fixtures, temporary folders or copies of game files. A few scripts under `tools/native-cosmetics/` talk to a **running game** (`probe_*.py`, `test_underglow_launch_order.py`, `test_live_avatar.py`). They're research tools, not tests: only run them on purpose, with the game closed in between, and never as part of a test run.
- **Never weaken, skip or delete a test to make it pass.** Fix the cause or explain it in the pull request.
- **Report only what you actually ran.** Paste the real output, and list anything you couldn't run under **Not tested**.
- **Test the change against current `main`.** Merge or rebase your branch onto the latest `main` first, so you test what will actually be merged.

## Which tests to run

| You changed | Run at least |
|---|---|
| Docs only | Nothing; check the links and the Markdown preview |
| `src/update/`, `installer/`, `tools/sign-update.ps1` | `RocketSwapUpdateSignatureContracts`, `RocketSwapUpdateBootstrapContracts`, and the installer's `--self-test` |
| Launch, game folder or launcher detection | `RocketSwapLaunchContracts`, `RocketSwapGameInstallContracts`, `RocketSwapEpicInstallContracts` |
| Overlays or tracker | `RocketSwapOverlayContracts` |
| Quick Chat or controllers | `RocketSwapQuickChatContracts`, `RocketSwapQuickChatControllerContracts`, `RocketSwapControllerPollingContracts`, `RocketSwapControllerBindingsContracts` |
| Instant Suite, underglow, wheel camber | `RocketSwapInstantSuiteContracts`, `RocketSwapUnderglowSettingsContracts`, and the Python tests in `tools/native-cosmetics` |
| Presets | `RocketSwapBakkesPresetContracts`, `RocketSwapPaletteStoreContracts` |
| Error reports, console, public error text | `RocketSwapDiagnosticReportingContracts`, `RocketSwapPublicErrorContracts`, `RocketSwapSessionErrorContracts` |
| A C# helper in `tools/<Name>` | Its test project in `tools/*-tests/` |
| A Python helper | Its `test_*.py` files |
| UI only | Build `RocketSwap` and check the pages you changed in the app |

When in doubt, build and run all the C++ tests; it takes a few minutes.

## C++ tests

Every C++ test is its own CMake target (`add_executable(... EXCLUDE_FROM_ALL ...)` in `CMakeLists.txt`). From a *Developer PowerShell for VS*:

```powershell
cmake --preset release
cmake --build --preset release --target RocketSwap RocketSwapLaunchContracts
```

They're written to `build\release\bin\`. **Run them from that folder**, because some read the staged `assets\` next to them:

```powershell
cd build\release\bin
.\RocketSwapLaunchContracts.exe
```

- If a test prints a `Usage:` line, it needs an **empty scratch folder** as its argument, for example `.\RocketSwapUpdateSignatureContracts.exe "$env:TEMP\rs-signature-test"`.
- A passing test prints `PASS` lines and exits with code 0. Any `FAIL` line or a non-zero exit is a failure.

To build every C++ test at once:

```powershell
$targets = Select-String CMakeLists.txt -Pattern 'add_executable\((RocketSwap\w+Contracts)' | ForEach-Object { $_.Matches.Groups[1].Value }
cmake --build --preset release --target RocketSwap $targets
```

**Known issues:** these fail the same way on `main` today, so a failure in them isn't caused by your change:
- `RocketSwapControllerHostContracts` needs a fake controller helper and a fixture folder;
- `RocketSwapRepairArchiveVersionContracts` must run inside its own `repair-version-fixture` folder;
- `RocketSwapFontContracts` and `RocketSwapPrivateArchiveContracts` are failing.

Fixing those is welcome as its own pull request.

## C# helper tests

The C# helpers in `tools/` have test projects in `tools/*-tests/`. Run the ones for the helper you changed:

```powershell
dotnet run --project tools\name-spoof-tests\NameSpoof.Tests.csproj
dotnet run --project tools\name-proxy-equivalence-tests
```

Tests that compare against network behaviour use a fake local server. They never contact Epic, Psyonix or a real account.

## Python helper tests

The in-game helper's tests live next to it in `tools/native-cosmetics`. They import modules from two other folders, so set `PYTHONPATH` first:

```powershell
cd tools\native-cosmetics
$env:PYTHONPATH = "..\custom-texture-runtime\Backend;..\CarColorsRuntime"
python -m unittest test_instant_suite test_developer_bridge test_match_map
python -m unittest test_native_avatar.GameStateGuardTests
```

- Some tests are **skipped** when the game isn't installed at the default Epic path. That's expected; report them as skipped, not passed.
- `test_live_appearance`, `test_live_lobby` and `test_appearance` need research files that aren't in the repository (`build\lobby-research\...`), so they can't run on a fresh checkout yet.
- `test_frozen_live_lobby.py` tests the **built** helper against a copy of your game files in `build\lobby-live-check` and checks your installed game is unchanged. Rebuild the helper first (`tools\native-cosmetics\build-runtime.ps1`), and close the game.

## Trying a build

To try a change in the real app and game:

1. **Close your installed RocketSwap.** A build and the installed app share the same data folder.
2. **Back up `%LOCALAPPDATA%\RocketSwapRS`** if you care about your current setup (presets, settings, swaps). The test build reads and writes the same folder.
3. Build `RocketSwap` and start `build\release\bin\RocketSwap.exe`.
4. If you changed a Python or C# helper, rebuild it first. The app uses the copy in `assets\tools`, not the source.
5. When you're done, close the game through RocketSwap so it restores the game files. If anything looks wrong afterwards, **Settings > Repair** restores the original files.

The app downloads the signed game keys from `data.rocketswap.dev` on first start. If you're offline and have never downloaded them, features that patch game files tell you so.

## In-game checklist

For changes that touch the game, check the areas you changed and say which you tried:

- **Launch:** Epic or Steam launch works; closing the game restores everything (Console shows no errors).
- **Items:** swap an item, spawn an item, equip a spawned item; restore them afterwards.
- **Custom Textures:** apply and restore a decal, a ball and a boost meter.
- **Miscellaneous:** the tools you changed (arena colors, car colors, camber, trim, headlights, lobby, Instant Suite, quick chat and so on), including **live changes in the lobby** where the tool supports them.
- **Overlays and Tracker:** overlays appear in a match and the tracker records the match.
- **Name Spoofing and Fake Friends:** the name or friends show in game, and your normal name and friends come back after closing.

## Reporting results

Put the results in the pull request description (see the template):

- **How I tested it:** the exact commands you ran and their real result (`All update signature contracts passed`, `Ran 14 tests ... OK`), plus what you checked in the app or game, on which setup (Epic or Steam, Windows version).
- **Not tested:** everything you couldn't run or check, and why. "Nothing" only if that's true.
- Don't round up: a skipped test isn't a passed test, and "should pass" isn't a result.
