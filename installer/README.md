# RocketSwap Setup (C++ Installer)

This folder contains the native C++20 RocketSwap Setup installer source, stadium artwork, fonts, and bundled dependencies (ImGui, miniz).

**Browse** selects a parent folder for `RocketSwapApp`. Choosing an existing `RocketSwapApp` folder reuses it. **Reset** restores the default location. Changing the destination leaves any installation at the old location in place.

![Setup with a custom install location on drive D](../.github/readme/screens/install-location.png)

Run `build.cmd` from this folder to build `dist\RocketSwap Setup.exe` (keep the adjacent `assets\fonts` folder beside it).

The installer downloads `rocketswap.zip` and `rocketswap.zip.sig` from the latest published `AC-Storm-YT/RocketSwap_data` GitHub release and verifies the ECDSA P-256 release signature (`../src/update/UpdateSignature.cpp`, public keys in `../src/update/UpdateSigningKey.h`) before extracting anything.

`--self-test <output-folder>` runs offline installation, staged upgrade, backup, and rollback fixtures without touching the user's app folder.
