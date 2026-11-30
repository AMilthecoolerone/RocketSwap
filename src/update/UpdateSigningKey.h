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
    nullptr,  // ROCKETSWAP-UPDATE-PUBLIC-KEYS (sign-update.ps1 replaces this line)
};

}  // namespace rs::update
