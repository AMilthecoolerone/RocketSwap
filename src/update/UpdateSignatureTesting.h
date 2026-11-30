#pragma once

// Test-only helper: signs packages with a throwaway P-256 key that exists
// only in memory, so contract tests and the installer self-test can produce
// good, tampered and foreign signatures. Releases are signed with
// tools\sign-update.ps1 and the owner's private key instead.

#include "UpdateSignature.h"

#include <windows.h>
#include <bcrypt.h>

#include <array>
#include <string>
#include <string_view>
#include <vector>

#pragma comment(lib, "bcrypt.lib")

namespace rs::update::testing {

class EphemeralSigningKey {
public:
    EphemeralSigningKey() {
        if (BCryptOpenAlgorithmProvider(&algorithm_, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) < 0 ||
            BCryptGenerateKeyPair(algorithm_, &key_, 256, 0) < 0 || BCryptFinalizeKeyPair(key_, 0) < 0)
            return;
        std::array<unsigned char, sizeof(BCRYPT_ECCKEY_BLOB) + 64> blob{};
        ULONG size = 0;
        if (BCryptExportKey(key_, nullptr, BCRYPT_ECCPUBLIC_BLOB, blob.data(),
                            static_cast<ULONG>(blob.size()), &size, 0) < 0 || size != blob.size())
            return;
        publicKeyHex_ = Hex(blob.data() + sizeof(BCRYPT_ECCKEY_BLOB), 64);
    }
    ~EphemeralSigningKey() {
        if (key_) BCryptDestroyKey(key_);
        if (algorithm_) BCryptCloseAlgorithmProvider(algorithm_, 0);
    }
    EphemeralSigningKey(const EphemeralSigningKey&) = delete;
    EphemeralSigningKey& operator=(const EphemeralSigningKey&) = delete;

    bool Valid() const { return !publicKeyHex_.empty(); }
    const std::string& PublicKeyHex() const { return publicKeyHex_; }

    // Returns the contents of a rocketswap.zip.sig for |package|, or "" on failure.
    std::string Sign(const std::filesystem::path& package, std::string_view version) const {
        const std::string sha256 = Sha256FileHex(package);
        if (!Valid() || sha256.empty()) return {};
        const std::string text = CanonicalSignedText(version, sha256);
        std::array<unsigned char, 32> digest{};
        BCRYPT_ALG_HANDLE hashAlgorithm = nullptr;
        BCRYPT_HASH_HANDLE hash = nullptr;
        bool hashed = BCryptOpenAlgorithmProvider(&hashAlgorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0 &&
                      BCryptCreateHash(hashAlgorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0 &&
                      BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char*>(text.data())),
                                     static_cast<ULONG>(text.size()), 0) >= 0 &&
                      BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0;
        if (hash) BCryptDestroyHash(hash);
        if (hashAlgorithm) BCryptCloseAlgorithmProvider(hashAlgorithm, 0);
        std::array<unsigned char, 64> signature{};
        ULONG size = 0;
        if (!hashed || BCryptSignHash(key_, nullptr, digest.data(), static_cast<ULONG>(digest.size()),
                                      signature.data(), static_cast<ULONG>(signature.size()), &size, 0) < 0 ||
            size != signature.size())
            return {};
        return text + "signature: " + Hex(signature.data(), signature.size()) + "\n";
    }

private:
    static std::string Hex(const unsigned char* data, std::size_t size) {
        static constexpr char digits[] = "0123456789abcdef";
        std::string out;
        for (std::size_t i = 0; i < size; ++i) {
            out += digits[data[i] >> 4];
            out += digits[data[i] & 15];
        }
        return out;
    }

    BCRYPT_ALG_HANDLE algorithm_ = nullptr;
    BCRYPT_KEY_HANDLE key_ = nullptr;
    std::string publicKeyHex_;
};

}  // namespace rs::update::testing
