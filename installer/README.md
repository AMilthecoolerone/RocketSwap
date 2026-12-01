# RocketSwap Setup (C++ Installer)

This folder contains the native C++20 RocketSwap Setup installer source, stadium artwork, fonts, and bundled dependencies (ImGui, miniz).

Run `build.cmd` from this folder to build `dist\RocketSwap Setup.exe` (keep the adjacent `assets\fonts` folder beside it).

The installer downloads `rocketswap.zip` and `rocketswap.zip.sig` from the latest published `AC-Storm-YT/RocketSwap_data` GitHub release and verifies the ECDSA P-256 release signature (`../src/update/UpdateSignature.cpp`, public keys in `../src/update/UpdateSigningKey.h`) before extracting anything.

`--self-test <output-folder>` runs offline installation, staged upgrade, backup, and rollback fixtures without touching the user's app folder.
