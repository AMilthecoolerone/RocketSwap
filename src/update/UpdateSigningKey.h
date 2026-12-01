#pragma once

// Public keys that may sign RocketSwap update packages, as 128 hex digits
// (the P-256 point X||Y). Only the owner's private key, kept outside this
// repository, can produce signatures these keys accept.
//
// Written by: tools\sign-update.ps1 -GenerateKey -KeyPath <file outside the repo>
// To rotate keys, keep the old key in the list for one release so users on
// the previous version can still verify the release that ships the new key.
//
// An empty list means updates cannot be verified, so the app and the installer
// refuse every package. tools\build-release.ps1 warns about this.

namespace rs::update {

inline constexpr const char* kUpdateSigningPublicKeys[] = {
    "bee4987087aaa9b254c117b4615334a483f6c28dd872ddd45f20466d6fbbeed0a5689f2e052615f9c0590d2b7be85171ce545248de9083c46057a4736e6ab491",  // added 2026-11-30
};

}  // namespace rs::update
