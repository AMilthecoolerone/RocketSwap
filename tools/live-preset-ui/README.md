# Live preset codes

The production feature lives in `src/backend/LiveCarPreset.cpp`,
`src/backend/CarPresetCode.h` and `src/ui/pages/PresetsPage.cpp`.
The Preset codes tab exports the current native garage loadout into one compressed RS2
code, including a preset name, optional creator, both teams, twelve equipment
slots, painted variants, primary/secondary colors and both paint finishes.

Launch the game through RocketSwap to load the native UI bridge and prepare
the existing local inventory relay. Live operations run from Customize Car.
RocketSwap brings the game forward while requesting data because Scaleform's
timer pauses without game focus. Export returns focus to RocketSwap if the
player has not moved to another window. No synthetic keys or memory injection
are used.

`runtime/ReadOnlyProbe.as` implements only EXPORT and IMPORT. Its historical
class name is retained for the tested startup hook. Requests use a fresh nonce,
bounded payloads, catalogue/paint matching and the game's native clipboard API.
Export resolves equipped hashes into portable catalogue identifiers. Import
captures the original car, resolves the exact requested variants, equips the
body first, then equipment/finishes/colors, and verifies the complete result.
On failure it restores and verifies the original car. Missing variants are
returned to the C++ client for delivery through the existing inventory service;
the client deduplicates and bounds retries. It refuses unrelated missing-item
requests and stops if restoration could not be verified.

Body choices must agree for both teams when the game requires a shared body.
Colors must exist in the running game's palette; unavailable colors fail before
changes rather than substituting another color. Unsupported or untranslated
paint labels fail explicitly. The live bridge does not patch an arbitrary new
RGB color into a running game.

`build_runtime.py` starts from the supported original shell SHA-256
`10f4abf4fdecddbee84a8076727932bbcf0b9b626baba04947c62fa67c14c95c` and
original CodeLibrary, EngagementIcon and UIShell movies. It embeds the compiled
ABC, preserves the Discord ticker, and retains the encrypted package allocation
and chunk tables. Every movie and package undergoes structural and compression
roundtrip checks. The shipped package SHA-256 is pinned in the native launcher,
the protected menu-recovery helper and the packaged-menu verifier. Update all
three together if rebuilding changes the package hash.

The compiler and original movies are kept in `tools/live-preset-ui/inputs` for
rebuilding. Run `compile_runtime.ps1` with Java 8, then run `build_runtime.py`
with `inputs/GFxShell.original.upk`, `inputs/movies` and
a workspace output directory. Keep the game closed during package installation.

Verified in the real game: current live export through the actual C++ client;
RS1 name/creator roundtrip; a complete both-team body/color import; an independent
read matching every requested item, paint, color and finish; full original
restoration followed by another independent read; exact missing-variant replies;
and automatic game-focus handoff. The import test retained the existing finishes;
new finish/item delivery uses the previously implemented inventory relay. The
canonical protected helper's restore command and packaged runtime checks passed.
Evidence is saved in `cleanup-backups/live-preset-verification.json` and
`cleanup-backups/live-preset-ui-investigation.json`.

Owned-variant lookup also checks native inventory instance membership, includes
equipped products, and temporarily ungroups inventory rows. A partial lookup
with unseen owned instances is an unresolved lookup, not permission to spawn.
Equipped hashes reuse session-scoped verified descriptors; cached variants that
are no longer equipped are checked against current ownership and read again
before reuse. Identical requested variants are resolved once for both teams and
finish slots. Native instance IDs stay in the local bridge response and are not
included in share codes. The idle interval is 250 ms and the client reply poll
is 25 ms.

`owned_roundtrip.cpp` exercises the actual C++ export/import client with a
loadout service that refuses all spawning. It exports the genuine owned Black
Fennec, switches temporarily to Octane, reimports the original design, and
verifies every original item and color. The genuine-owner test passed with
zero spawn requests. The unintended local Fennec instance was verified as
unequipped and removed using the existing save helper and its recovery backup.

Only `release/2.4.1/RocketSwap-2.4.1` is the application build. Test executables
and duplicated build outputs are not shipped.

Final genuine-owned regression timings on the test machine: first export 3854 ms, cached export 482 ms, owned Black Fennec reimport 3763 ms. The complete original design was verified afterward and the spawn service was never called. See `cleanup-backups/owned-preset-verification.json`.

New exports use RS2: zlib-compressed JSON with the existing checksum and base64url envelope. The current reader also accepts existing RS1 codes. Recipients need this updated RocketSwap build for RS2. Codes contain portable catalogue identifiers, never inventory instance IDs, and retain the complete design, name and creator. Decompression is bounded to 6000 bytes and rejects trailing compressed input. The codec regression fixture shortened from 511 to 227 characters.

The Preset codes tab now keeps exported and validated imported designs in LOCALAPPDATA/RocketSwapRS/car-preset-library.json. Writes replace the previous file atomically; a library that cannot be read is preserved and is not overwritten. Identical designs reuse one entry; team colors, items, names, creators and expanded/collapsed state survive restarts. Delete removes only that saved library entry; game equipment and inventory are unchanged. First use also retains a valid existing active auto-equip design. Copy code is a prominent primary action on both expanded and collapsed cards.

Clipboard recovery uses independent copies of supported HGLOBAL-backed formats. It no longer obtains, republishes or flushes an OLE clipboard data-object proxy. The October 12 export crash dump showed 9145 repeated ole32 clipboard frames and a worker stack exhausted below its captured range; the original recovery called OleFlushClipboard. Restoration now compares the nonce protocol text under the same clipboard lock before replacing it, preserving newly copied user text. Windows regression testing passed 1000 worker restore cycles with Unicode text and registered binary data. Full real-game export after this change has not yet been verified.

October 12 follow-up: painted-variant import now queries Products.GetUnlockedProductIDs for the slot before falling back to the garage filter list. Native ownership identifiers are normalized for case, braces and separators; unresolved ownership still prevents spawning. A missing-item reply now includes missingVerified only after absence has been verified; the client refuses partial or unverified delivery requests. Export caches are rechecked against current owned instances, and oversized saved library entries are rejected without overwriting the file. Lookup regression tests exercise the actual AS helper functions via type-erased JavaScript with mocked native API data; these are not a real-game equip test. The current packaged bridge SHA-256 is 9cdb6ae3e740e0a7e7b9073c9deb7b029cb19e4c0b7f8b8c7d8e9feb50b0cfb5. The compiler script uses short relative imports and a physical Java 8 runtime to avoid the Windows command-length limit and Oracle launcher hang.
