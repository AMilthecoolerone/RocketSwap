# Painted ProductAsset redirects

The bridge owns its transaction engine in `RedirectEngine.cs`. Its base is the
version 7 engine shipped in `lib/Rocket Redirect Safe.dll`; the library still
provides the catalogue models, validated ProductAsset patcher, palette and
existing frozen-helper interface. The historical source was compared under
RocketSwap-Share/2026/August/05 and August/11 before changing the paint route.

Version 8 uses the validated TAGame ProductAsset redirect for normal painted
decals, as it does for unpainted swaps and painted boosts. It paints the donor
under its original package/object identity. It restores any old isolated target
package in the same commit. Package-only S13 reward decals retain their special
isolated fallback because they have no normal donor Product_TA record.

The shared donor cannot represent different paints for multiple targets at
once. Conflicts are rejected without committing a partial swap. Body-package
handling and its existing rollback are retained.

Regression fixtures use copied game packages with `enforceGameClosed: false`;
the production bridge always enforces a closed game. Tests cover legacy-state
migration, combined Affluenter/Sparkles paints, unchanged target packages,
conflict refusal, exact restoration, the actual ProductAsset path and the
painted MIC's Sky Blue value. They do not establish live game rendering.

The October 6 crash log reports a read of 689 bytes at offset 1199722 in
`Skin_bartees_SF.upk`. The frozen decal painter emitted 24-byte chunk records
from an installed package containing 36-byte records. Reading that output with
the installed record width reproduces the bad offset. `EncryptedPackageLayout`
preserves the original width, reserved trailers, encryption key and physical
header gap, without changing the painter's material or compressed payloads.
It validates every compressed block before commit; launch verification also
rejects incompatible packages. The paint-cache revision excludes old outputs.
