# Catalogue thumbnail recovery

The October 9, 2026 recovery added 1,079 missing product pictures to the existing app build, including Dev Boost. Images are decoded from installed game thumbnail packages and assigned using `product-<ID>.png` filenames. No game package is modified. The first six catalogue columns remain unchanged; only the image column is updated.

`recover_catalog_icons.py` takes an audited missing-product JSON list and writes PNGs plus a recovery report into a staging directory. `readonly_package.py` supports the newer nonce/CTR thumbnail format. The game database's `Products_New` array and each product's `AssetPath` resolve shared-package pictures without guessing. Optional `--references` supplies that ID-to-asset mapping. Refer to `cleanup-backups/item-icon-recovery.json` for exact product mappings, source hashes and remaining entries.

Example from the project root:

```powershell
python tools/item-icons/recover_catalog_icons.py --missing missing.json --references references.json --cooked "C:/Program Files/Epic Games/rocketleague/TAGame/CookedPCConsole" --output build/recovered-icons --keys assets/tools/custom-textures --texconv assets/tools/custom-textures/texconv.exe
```

The extractor requires Pillow, PyCryptodome, and the existing UPK/texture reader modules. It rejects ambiguous multi-texture matches and validates output PNGs. Keep source references and working copies outside release assets. `IconMapBuilder` now preserves valid explicit image paths and recognizes exact product-ID pictures, so future catalogue rebuilds retain these fixes.

Technical reference for the factual newer package layout and AES counter mode: [rlbuddy UPK format](https://github.com/kalilamodow/rlbuddy/blob/main/upk-swapper/src/upk.rs), [AES modes](https://github.com/kalilamodow/rlbuddy/blob/main/upk-swapper/src/aes.rs).
