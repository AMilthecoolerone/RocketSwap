#pragma once

// Update package signatures.
//
// Every published rocketswap.zip has a small text file beside it,
// rocketswap.zip.sig, written by tools/sign-update.ps1:
//
//   RocketSwap update signature v1
//   file: rocketswap.zip
//   version: 2.6.7
//   sha256: <64 lowercase hex digits of the ZIP's SHA-256>
//   signature: <128 lowercase hex digits>
//
// The signature is ECDSA P-256 (raw r||s, as Windows CNG produces it) over the
// SHA-256 of the first four lines, each ending in a single "\n" (see
// CanonicalSignedText). Signing the version stops an old signed package from
// being republished as a newer release. The matching public keys are compiled
// into the app and the installer (UpdateSigningKey.h); the private key never
// enters the repository.

#include <array>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace rs::update {

inline constexpr char kSignatureHeader[] = "RocketSwap update signature v1";
inline constexpr char kSignedFileName[] = "rocketswap.zip";
inline constexpr char kSignatureFileName[] = "rocketswap.zip.sig";
// A real signature file is about 290 bytes.
inline constexpr std::size_t kMaxSignatureBytes = 4096;

// What a signature file names: its first line and the signed file's name.
// Update packages and the game keys share the same signature layout and key,
// but a signature for one can never be used for the other.
struct SignedFileFormat {
    std::string_view header;
    std::string_view fileName;
};
inline constexpr SignedFileFormat kUpdatePackageFormat{kSignatureHeader, kSignedFileName};
inline constexpr SignedFileFormat kGameKeysFormat{"RocketSwap keys signature v1", "keys.txt"};
inline constexpr SignedFileFormat kSpecialTitlesRosterFormat{"RocketSwap roster signature v1", "roster.json"};

struct SignatureVerification {
    bool valid = false;
    std::string version;  // The version the owner signed.
    std::string error;    // A sentence for the user when !valid.
};

// The exact text whose SHA-256 is signed.
std::string CanonicalSignedText(std::string_view version, std::string_view sha256Hex);
std::string CanonicalSignedText(const SignedFileFormat& format, std::string_view version,
                                std::string_view sha256Hex);

// Reads the version and SHA-256 a signature file claims, without checking the
// signature. Only for deciding whether to download; always verify afterwards.
bool ReadSignedVersion(const SignedFileFormat& format, std::string_view signatureText,
                       std::string& version, std::string& sha256Hex);

// Checks a signature of |format| against |file| (any of |publicKeysHex|).
SignatureVerification VerifySignedFile(const SignedFileFormat& format,
                                       const std::filesystem::path& file,
                                       std::string_view signatureText,
                                       const std::vector<std::string_view>& publicKeysHex);

// Checks a signature of |format| against in-memory bytes (any of |publicKeysHex|).
SignatureVerification VerifySignedBytes(const SignedFileFormat& format,
                                        std::string_view payload,
                                        std::string_view signatureText,
                                        const std::vector<std::string_view>& publicKeysHex);

// Public keys compiled into this build for verifying signed special title rosters.
std::vector<std::string_view> EmbeddedRosterPublicKeys();

// Compares dotted numeric versions ("2026.11.30" < "2026.12.1"): <0, 0 or >0.
int CompareVersions(std::string_view left, std::string_view right);

// SHA-256 of a file as 64 lowercase hex digits; empty if it cannot be read.
std::string Sha256FileHex(const std::filesystem::path& file);

// Checks |signatureText| (the contents of rocketswap.zip.sig) against
// |package|. |publicKeysHex| holds P-256 public keys as 128 hex digits (X||Y);
// a signature from any one of them is accepted, so a key can be rotated.
SignatureVerification VerifyPackageSignature(const std::filesystem::path& package,
                                             std::string_view signatureText,
                                             const std::vector<std::string_view>& publicKeysHex);

// The same, against the keys compiled into this build.
SignatureVerification VerifyPackageSignature(const std::filesystem::path& package,
                                             std::string_view signatureText);

// The keys compiled into this build (may be empty if none was configured).
std::vector<std::string_view> EmbeddedPublicKeys();

}  // namespace rs::update
