# RocketSwap Installer 2.0

This folder contains the current installer executable and all source required to rebuild it. Keep `assets/fonts` beside the executable for RocketSwap's Inter typography. The installer also embeds the app icon, logo, and Discord icon.

Run `build.cmd` from this folder to rebuild `RocketSwap Installer 2.0.exe`. The `src` folder contains the installer UI and installation backend, `third_party` contains the bundled ImGui and miniz source, and `assets` contains artwork, fonts, and licenses.

The installer downloads `rocketswap.zip` from the latest published `AC-Storm-YT/RocketSwap_data` GitHub release. The main RocketSwap application is not embedded in this executable. Anyone able to use the installer can receive the same ZIP; if the release URL is public, they can also download it directly. The installer source and executable do not conceal the downloaded app's files or make its compiled code impossible to analyze. Do not include secrets in client binaries or the release ZIP.

Before extracting anything, the installer downloads `rocketswap.zip.sig` from the same release and checks that the ZIP was signed by the RocketSwap owner's key (ECDSA P-256, shared with the app in `../src/update/UpdateSignature.cpp`; keys in `../src/update/UpdateSigningKey.h`). A missing, wrong or tampered signature stops the installation, so rebuild the installer after the signing key changes. See "Signing update packages" in `../RELEASE.md`.

`--self-test <output-folder>` runs offline installation and rollback fixtures without installing RocketSwap to the user's app directory.
