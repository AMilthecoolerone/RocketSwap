# How to rebuild RocketSwap (public release and QA build)

Instructions for an AI assistant or developer rebuilding RocketSwap from this
folder. Verified on 2026-11-11 by building `2.6.5` (earlier: `2.6.4`, `2.6.3` and `2.6.3-qa.1`) on the
owner's Windows 11 PC. Read the whole file before running anything.

## Ground rules

- **Work only inside this version folder** (`RS-V2.6.7`). Never modify older
  snapshot folders such as `RS-V2.6.2` or `6.0 RocketSwap`. Reading or copying
  *from* them is fine.
- **Building never publishes.** The build scripts do not upload anything.
  Do not upload a build or push a GitHub release unless the owner explicitly
  asks for that step.
- **Never touch the installed game.** Some scripts under
  `tools/native-cosmetics/` (for example `test_underglow_launch_order.py`) are
  live-game scripts, not unit tests. Do not run them.
- **Do not skip or delete failing tests to get a build through.** Find and fix
  the cause, or ask the owner.

## 1. Prerequisites (Windows x64)

| Tool | Version used | Notes |
|---|---|---|
| Visual Studio | 18 Community (2022 also supported) | "Desktop development with C++". CMake and Ninja come from its bundled CMake extension. |
| .NET SDK | 10.0.x (9.0 also installed) | Projects target `net10.0-windows`, `net10.0` and `net8.0`. `dotnet tool restore` installs the pinned Obfuscar 2.2.50 from `.config/dotnet-tools.json`. |
| Java | 24 (any recent JRE) | Compiles the ActionScript menu files with `asc.jar`. Must be on `PATH` as `java.exe`. |
| Python | 3.13 | Builds the Python helpers with PyInstaller. Use the build environment in step 2. |
| Free disk | about 10 GB | `assets/tools` alone is about 1.3 GB, and each build makes full copies. |

## 2. Python build environment (do this once)

The helper builds need packages that a normal Python install may lack
(`Crypto` from pycryptodome for the save helper, `numpy` for the texture
helper). Use an isolated environment so the system Python is not changed:

```powershell
python -m venv C:\RocketSwapBuild\venv
C:\RocketSwapBuild\venv\Scripts\python.exe -m pip install pyinstaller==6.22.3 pyinstaller-hooks-contrib==2026.7 cryptography==50.0.1 pillow==12.3.0 pycryptodome numpy==2.5.1
```

`numpy==2.5.1` matches what the shipped texture helper bundles; pycryptodome
4.4.0 was used. The path is an example, and any folder outside the project works.

## 3. Check the version number

The version passed to the build must equal the one in `CMakeLists.txt`
(`project(RocketSwap VERSION x.y.z ...)`). The build stops if they differ.
For a new version, update `CMakeLists.txt` and the `$Version` defaults in
`tools/build-production.ps1` and `tools/build-release.ps1`.

A QA (private) build ID must be the version plus a suffix, for example
`2.6.7-qa.1`.

## 4. Build

Run from the `RS-V2.6.7` folder in Windows PowerShell, with the build
environment first on `PATH`:

```powershell
$env:PATH = "C:\RocketSwapBuild\venv\Scripts;" + $env:PATH
$env:VIRTUAL_ENV = "C:\RocketSwapBuild\venv"

# Public release
powershell -NoProfile -ExecutionPolicy Bypass -File tools\build-release.ps1 -Version 2.6.7 *> build-public.log

# QA build (run after the public one finishes, never at the same time)
powershell -NoProfile -ExecutionPolicy Bypass -File tools\build-release.ps1 -Version 2.6.7 -PrivateBuildId 2.6.7-qa.1 *> build-qa.log
```

Each build takes about 5 to 10 minutes. Success ends with
`Portable release ready: ...` and the exe's SHA-256. Run the two builds one
after the other: they share `assets/tools` and must not run at the same time.

Optional code signing: add `-CertificatePath <pfx> -CertificatePassword <pw>`.
Without it, `RocketSwap.exe` is unsigned.

Update package signing (needed for every public release from 2.6.7): add
`-UpdateSigningKeyPath <private key outside the repo>`. After the build, this
zips the public portable folder to `release\2.6.7\upload-2.6.7\rocketswap.zip`
and writes `rocketswap.zip.sig` next to it; both must be uploaded to the GitHub
release. The key pair is created once with `tools\sign-update.ps1 -GenerateKey`.
See "Signing update packages" in `RELEASE.md`. Without a public key in
`src/update/UpdateSigningKey.h` the build warns, and that build refuses every
update. Never let an assistant create, read or move the private key unless the
owner asks.

The message `'vswhere.exe' is not recognized` at the start of the log is
harmless.

## 5. What the pipeline does

`tools/build-release.ps1` calls `tools/build-production.ps1`, which:

1. Rebuilds every bundled helper from source (`tools/build-feature-runtime.ps1`)
   and runs their test suites. **It writes the rebuilt helpers into this
   folder's `assets/tools`** (save helper, cosmetics helper, swapper, rank,
   car colors, textures, menu customization and others). This is expected.
   Back up `assets/tools` first if you need the previous binaries.
2. Configures CMake (Ninja, Release) and embeds the SHA-256 of
   `assets/tools/save-data/RocketSwap.SaveDataBridge.exe`. The app refuses a
   save helper with any other fingerprint (RS-S07).
3. Builds `RocketSwap.exe`, the update bootstrap and the legacy launcher, then
   runs the public error, overlay, launch, update bootstrap and update signature
   contract tests.
4. Stages the install, obfuscates `RocketSwap.*.dll` helpers (Obfuscar), and
   verifies runtime assets, scoreboard assets, the menu banner and the packaged
   reward/inventory contracts.
5. Rejects source and debug files (`.pdb`, `.cs`, `.py` outside the texture
   runtime, and so on).
6. Rebuilds `assets/repair/helpers.zip` from the staged helpers with
   `tools/build-release-repair.ps1`. It adds `repair-release.json`
   (`{"schema":1,"version":"2.6.7","buildId":""}`, where `buildId` is the QA ID
   for private builds), then verifies every entry. Full Repair and title
   repair refuse an archive without this file or for another build.
7. Writes the portable folder and manifests.

Every helper is rebuilt on each run, so helper hashes differ between builds.
Each build is consistent with itself.

## 6. Outputs

```
release/2.6.7/
  RocketSwap-2.6.7/                  public portable folder (RocketSwap.exe + assets/)
  RocketSwap-2.6.7-qa.1/             QA portable folder
  portable-manifest-2.6.7.json       public manifest (version, channel, sha256, size)
  portable-manifest-2.6.7-qa.1.json  QA manifest (channel "private")
  portable-manifest.json             always describes the public build
  upload-2.6.7/                      only with -UpdateSigningKeyPath:
    rocketswap.zip, rocketswap.zip.sig   the two GitHub release assets
```

The build also creates `build/production-public/`,
`build/production-<qa id>/` and `build/feature-runtime/` (intermediate files).
Each build deletes only its own previous `build/` and `release/` targets.

## 7. Verify a build

Run this for each portable folder (`python verify.py release\2.6.7\RocketSwap-2.6.7`):

```python
import zipfile, hashlib, sys, os
d = sys.argv[1]
exe = open(os.path.join(d, 'RocketSwap.exe'), 'rb').read()
print('exe sha256', hashlib.sha256(exe).hexdigest())  # must match the manifest
z = zipfile.ZipFile(os.path.join(d, 'assets/repair/helpers.zip'))
print('release file', z.read('repair-release.json').decode())  # right version / build id
bad = sum(1 for i in z.infolist() if not i.is_dir() and i.filename != 'repair-release.json'
          and (not os.path.isfile(os.path.join(d, 'assets/tools', i.filename))
               or z.read(i) != open(os.path.join(d, 'assets/tools', i.filename), 'rb').read()))
print('archive entries differing from installed helpers:', bad)  # must be 0
sb = hashlib.sha256(open(os.path.join(d, 'assets/tools/save-data/RocketSwap.SaveDataBridge.exe'), 'rb').read()).hexdigest()
print('save helper fingerprint embedded in exe:', sb.encode() in exe)  # must be True
```

Optionally test the rebuilt cosmetics helper against read-only stock game
packages:

```powershell
cd tools\native-cosmetics
$env:ROCKETSWAP_STOCK_PACKAGES = '<a verified stock CookedPCConsole folder, read only>'
$env:ROCKETSWAP_RECOVERY_TEST_RUNTIME = '<portable folder>\assets\tools\native-avatar\runtime\RocketSwap.NativeAvatar\RocketSwap.NativeAvatar.exe'
$env:ROCKETSWAP_PACKAGE_TEST_RUNTIME = $env:ROCKETSWAP_RECOVERY_TEST_RUNTIME
python -m unittest test_recovery_resolution test_package_compatibility
```

## 8. Problems already solved (2026-11-10)

| Symptom | Cause | Fix |
|---|---|---|
| `ModuleNotFoundError: No module named 'Crypto'` in SaveDataBridge tests | pycryptodome missing | Use the build environment from step 2. |
| Car-preset tests fail with `FileNotFoundError` on `preview-natural.save` | Sample save missing from the snapshot | Restored to `tools/SaveDataBridge/preview-natural.save` (SHA-256 starts `25825A630EF7FF4A`). Keep it. |
| `test_export_reads_equipped_finish_products_despite_stale_legacy_paint` fails (`270 != 1702`) | Preset export always used the paint record, even when it only held the default Glossy finish (270) | Fixed in `tools/SaveDataBridge/car_preset.py` (`exported_finish`). All 98 save-helper tests pass. |

If something else fails, read the end of the log: the pipeline stops at the
first failing step and names it (for example
`Inventory/session recovery contracts failed.`).

## 9. Desktop contract tests for app code changes

These CMake targets are `EXCLUDE_FROM_ALL`. Build and run the ones that cover
the code you changed:

- `RocketSwapDiagnosticReportingContracts`: run with a new empty folder as its argument.
- `RocketSwapRepairArchiveVersionContracts`: the exe must run from a folder named `repair-version-fixture`.
- `RocketSwapSaveHelperVersionContracts`: run with a new empty folder as its argument.
- `RocketSwapUpdateBootstrapContracts`: run with a new empty folder as its argument (also run by the pipeline).
- `RocketSwapUpdateSignatureContracts`: run with a new empty folder as its argument (also run by the pipeline). Needs `powershell.exe`; it creates a throwaway key under `%TEMP%` and deletes it.
- Installer: build `NEW INSTALLER` and run `"RocketSwap Installer 2.0.exe" --self-test <new folder>`; it writes `test-results.txt` (includes signature rejection).
- `RocketSwapInventoryArmContracts`, `RocketSwapLaunchContracts` (also run by the pipeline), `RocketSwapSessionErrorContracts`, `RocketSwapPublicErrorContracts`.

## 10. After building (owner decisions, not part of the build)

- Publishing the portable folders and manifests. Each GitHub release needs
  both `rocketswap.zip` and its signature `rocketswap.zip.sig` (RELEASE.md).
- Live tests on real PCs (Steam and Epic, launch, Repair, error reports).
- The changelog lives in a separate repository: `RocketSwap-Changelogs/changelog.txt`.
