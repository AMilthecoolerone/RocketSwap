# Legacy installer documentation

The NSIS wizard is no longer part of the production release. Use
`tools\build-production.ps1 -Version X.Y.Z`; it now creates a portable folder
containing a directly launchable `RocketSwap.exe` and its adjacent assets.

The material below is retained only for historical reference.

The application uses one branded user-facing installer. Feature hosts are
installed privately beneath `assets/tools`; users do not launch or configure
them. The installer starts RocketSwap's in-app first-launch setup for the
Rocket League folder.

1. Install NSIS 3.x on the build machine.
2. Configure and build RocketSwap normally. Build only from a clean, verified
   source `assets` folder; debug symbols and non-x64 helper runtimes are excluded.
3. Run CPack from the configured build directory:

   `cpack -G NSIS -C Release`

The result is `RocketSwap-Setup-2.4.0.exe`. It contains `RocketSwap.exe`, all
artwork/catalogues, and every runtime required by the working features. It
installs per-machine into 64-bit Program Files, creates Start Menu and desktop
shortcuts, supports an upgrade over an older RocketSwap install, registers one
uninstaller, and optionally starts RocketSwap into its in-app folder setup.

Before sharing a build, install it on a clean Windows user account and verify:

- first launch and Rocket League folder selection;
- Epic and Steam auto-detection;
- one item swap followed by Restore All;
- proxy cleanup after closing Rocket League;
- uninstall removes RocketSwap but does not delete the user's Rocket League or
  `%LOCALAPPDATA%\\RocketSwapRS` recovery data.
