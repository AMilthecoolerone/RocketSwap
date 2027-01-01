# RocketSwap portable release process

Scoreboard releases now run native overlay contracts and verify all 23 rank
images before packaging. The contracts cover restart/update persistence,
ratings-provider outages and partial responses, legacy Peak MMR settings,
exporter configuration and confirmed live peaks. Keep these checks enabled.

Rank snapshots and peaks are user data, stored in
`%LOCALAPPDATA%\RocketSwapRS\rank-cache.json` and `rating-peaks.tsv`.
Updates replace the application folder; never clear these files during an
update. Fresh ratings still require a working online provider. The UI marks
saved MMR as LAST and leaves unknown values unknown during an outage.

Session recovery is also tested before helper packaging, including the frozen
watchdog's independent runtime. Spawned-item selections stay in the RS registry;
the ownership ledger tracks delivered instance IDs even after a selection is
removed. Cleanup surgically removes those IDs from cached inventory,
notifications and loadouts, preserving legitimate products and other progress.
WebCache restoration uses the original-file journal and verified hashes.
If RocketSwap closes or crashes while the game is running, recovery waits for
game exit before modifying saves or cache files. Normal launches then use stock
data; opening RS can replay its saved selections again.

Run `tools\build-production.ps1 -Version X.Y.Z` from PowerShell for a public
build. The production pipeline explicitly clears the private CMake flag, even
when the development source defaults to a QA build.

For a private build, run
`tools\build-production.ps1 -Version X.Y.Z -PrivateBuildId X.Y.Z-qa.2`.
The private ID selects both the compiled channel and output folder. Public and
private builds use separate build/staging directories and versioned manifests,
so both portable folders can coexist under `release/X.Y.Z/`. The compatibility
`portable-manifest.json` always describes the public build.

The pipeline:

1. creates a clean x64 Release build with whole-program native optimization;
2. installs only runtime assets into a clean staging directory;
3. obfuscates first-party managed bridge assemblies while preserving public contracts;
4. rejects source files, PDBs, maps, and compiler intermediates, then rebuilds
   `assets/repair/helpers.zip` from the protected staged helpers and checks
   every archived file against its staged SHA-256, including missing/extra entries.
   The archive also gets `repair-release.json` naming the version and private
   build ID; full Repair refuses an archive without it or for another build,
   before replacing any file;
5. creates `release\X.Y.Z\RocketSwap-X.Y.Z\RocketSwap.exe` and
   `portable-manifest.json`.

The resulting folder is portable. Launch `RocketSwap.exe` directly; no setup
wizard, registry keys, Start Menu entries, desktop shortcuts, or uninstaller are
created. Keep the adjacent `assets` folder with the executable because it
contains the catalogs and private feature helpers used at runtime.

`Rocket Swap.exe` is a small native compatibility launcher that forwards to
`RocketSwap.exe`. It must remain in the package: the 1.5.5 updater selects that
legacy filename after an in-place update, and existing 1.x shortcuts target it.

The Python helpers already shipped under `assets\tools` are Nuitka standalone builds. Their
source remains under `tools` and is excluded from installation. Rebuild them with the relevant
Nuitka build script whenever their Python sources change.

For a public release, pass the code-signing PFX with `-CertificatePath` and
supply its password through the release environment. This signs the portable
`RocketSwap.exe`. Do not commit certificates, passwords, private update keys,
or Obfuscar mapping files.

Portable builds use the same updater UI as RocketSwap 1.x. The app asks GitHub
for the latest published `RocketSwapDev/RocketSwap` release, downloads its
`rocketswap.zip` and `rocketswap.zip.sig`, verifies the signature, then starts
the bundled `updater.exe` through `RocketSwap.UpdateBootstrap.exe`. The bootstrap
waits for the native app to finish shutting down before the updater replaces the
portable folder and restarts `RocketSwap.exe`.

From 2.6.3 the app refuses to start an update while Rocket League is running.
The bootstrap then lists every file in the package and waits until each one can
be opened exclusively and no helper runs from `assets	ools`, because the legacy
`updater.exe` cannot retry a locked file. From 2.6.4 it waits up to 60 seconds
(RocketSwap's title cleanup watcher can still be running briefly after the app
closes), then names the blocker
and offers Retry or Cancel. Cancel, an updater that cannot start, and an updater
failure all show a message and reopen `RocketSwap.exe`. These checks live in
`tools/update-bootstrap/UpdateLocks.h` and are covered by
`RocketSwapUpdateBootstrapContracts`, which the production build runs. They only
apply to updates started from 2.6.3 or later: an update always runs the old
version's bootstrap.

Every published ZIP must contain the contents of `RocketSwap-X.Y.Z` at its root,
or that directory as the ZIP's single top-level folder. Keep both updater
executables beside `RocketSwap.exe` in every release.

On the first native launch after a 1.x-to-2.x update, RocketSwap detects the old
`Rocket Swap.*` managed runtime and removes its root DLLs plus the known shipped
`Backend`, `BackendCompiled`, `Licenses`, `Resources`, `runtimes`, `Swapper`, and
`Tools` folders. It intentionally preserves authentication, settings, backups,
mods, caches, tracker data, configuration folders, and patch work directories.
The native `Rocket Swap.exe` compatibility launcher is also preserved.

## Signing update packages

From 2.6.7, RocketSwap and the installer only install a `rocketswap.zip` that
has a valid `rocketswap.zip.sig` beside it on the same GitHub release. The
signature is ECDSA P-256 (Windows CNG) over the ZIP's SHA-256 and the release
version, made with the owner's private key. The matching public key is compiled
into the app and the installer from `src/update/UpdateSigningKey.h`. A release
without the `.sig`, a ZIP changed after signing, a signature from another key,
or a signature for another version is refused with a clear message, before the
update helper starts or the installer extracts anything. This protects users
even if someone takes over the GitHub account, as long as the private key stays
off GitHub and out of this repository.

### Once: create the key pair

Run this before building the first release that verifies signatures. A build
with no key in `UpdateSigningKey.h` refuses every update (the build prints a
warning), and users of that build would have to update by hand.

```powershell
tools\sign-update.ps1 -GenerateKey -KeyPath D:\RocketSwapKeys\rocketswap-update.key
```

- The key path must be outside the repository; the script refuses otherwise
  and never overwrites an existing key. It limits the file to your Windows
  account and also writes `<key>.pub.txt` with the public key.
- The script adds the public key to `src/update/UpdateSigningKey.h`. Commit
  that header (it holds only the public key), then rebuild.
- Back up the private key file somewhere offline (for example an encrypted USB
  drive or a password manager attachment). Never commit it, upload it, or put it
  in CI. Anyone with it can sign updates that every install accepts. If it is
  lost, a new key can only reach users through a manual reinstall.
- `tools\sign-update.ps1 -ShowPublicKey -KeyPath <key>` prints the public key of
  a key file.

### Each release: sign and upload

**Where to publish:** publish every release on **both** repositories, with the
same tag (`vX.Y.Z`) and the same `rocketswap.zip` and `rocketswap.zip.sig`:

1. **`RocketSwapDev/RocketSwap`**. The app, the installer and
   `tools/get-helpers.ps1` download from here (`ROCKETSWAP_RELEASES_REPO` in
   `CMakeLists.txt`, `LatestPackageUrl` and `LatestSignatureUrl` in
   `installer/src/Installer.cpp`). Add `RocketSwap.Setup.exe` to this release too.
2. **`AC-Storm-YT/RocketSwap_data`**. v2.9.0 and older only check this
   repository. If a release is missing here, those users never see the update.

Also update `changelog.txt` on the `main` branch of `RocketSwap_data` for every
release. Every version reads its in-app changelog from there
(`ROCKETSWAP_CHANGELOG_URL`), so this stays necessary even after releases stop
being published on that repository.

**When to stop publishing on `RocketSwap_data`:** once its downloads drop off.
The last release published there must stay up for good, and the app inside it
must already update from `RocketSwapDev/RocketSwap`. Older installs then update
to that release first, and get every later one from the new address.

Pass the key to the release build. After the normal build it zips the portable
folder (contents at the ZIP root) and signs it:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools\build-release.ps1 -Version 2.6.7 -UpdateSigningKeyPath D:\RocketSwapKeys\rocketswap-update.key
```

This writes `release\2.6.7\upload-2.6.7\rocketswap.zip` and
`rocketswap.zip.sig`. Upload **both** files, with exactly those names, to the
release tagged `v2.6.7` on both repositories. Use the same two files: building
or zipping again gives a different ZIP that needs its own signature. The signed
version must equal the tag (without the `v`).

To sign a ZIP you made yourself:

```powershell
tools\sign-update.ps1 -Zip <path>\rocketswap.zip -Version 2.6.7 -KeyPath D:\RocketSwapKeys\rocketswap-update.key
```

The script refuses a key whose public key is not in `UpdateSigningKey.h`, and
checks its own signature before writing it. Re-sign after any change to the
ZIP: even re-zipping the same files changes its SHA-256.

### Changing the key

Generate a new key with `-GenerateKey`: the script adds it next to the old one,
so a build trusts both. Sign releases with the old key until the build that
contains the new key has been out for a while (users verify an update with the
keys in the version they are running), then sign with the new key and remove
the old line from `UpdateSigningKey.h`. If the old key leaked, remove it at
once; users of older builds then need a manual reinstall.

### Notes

- The signature format is described in `src/update/UpdateSignature.h`.
  `RocketSwapUpdateSignatureContracts` (run by the production build) covers
  good, tampered, foreign-key, missing and malformed signatures and a round
  trip through `tools\sign-update.ps1`. The installer's `--self-test` covers its
  side.
- Versions before 2.6.7 do not check signatures; publishing the `.sig` does not
  affect them.

## Publishing game keys

RocketSwap downloads the Rocket League package keys from
`https://data.rocketswap.dev/keys/v1/` (`keys.txt` and `keys.txt.sig`), a
Cloudflare Pages project named `rocketswap-data`. The app accepts them only if
`keys.txt.sig` is signed with the update key above, never moves back to an older
keys version, and keeps a verified copy in `%LOCALAPPDATA%\RocketSwapRS\Keys`.
The keys are never committed to this repository, and release packages no
longer include them: `tools/build-production.ps1` removes them after the last
package check and stops the build if a key file is left anywhere.

After a Rocket League update adds keys:

1. Put the new `keys.txt` in the upload folder (outside this repository), at
   `keys\v1\keys.txt`, next to `_headers` and `robots.txt`.
2. Sign it with a **higher** keys version than the current one (use the date):

   ```powershell
   tools\sign-update.ps1 -KeysFile <upload folder>\keys\v1\keys.txt -Version 2026.12.15 -KeyPath D:\keys\rocketswap-update.key
   ```

3. Upload the whole folder as a new deployment of the `rocketswap-data` Pages
   project (dashboard: Workers & Pages > rocketswap-data > Create deployment,
   or `wrangler pages deploy <upload folder> --project-name rocketswap-data --branch main`).
4. Check `https://data.rocketswap.dev/keys/v1/keys.txt.sig` shows the new
   version. Running apps pick it up within 30 minutes, or at their next launch.
