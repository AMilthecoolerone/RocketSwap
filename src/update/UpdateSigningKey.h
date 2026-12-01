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

// Separate P-256 public key used only to verify signed special title rosters
// served by the RocketSwap titles service (never used for update packages).
inline constexpr const char* kRosterSigningPublicKeys[] = {
    "088523f0ff44cfe09047e91f9331a85b7397e4e1f629cc05d7e41b52ea3aaf1ffe0cf4c1af083251308cae6c00c51d81c8077176b3cc19e083b70f15df9c0060",  // added 2026-12-01
};

}  // namespace rs::update
