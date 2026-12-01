#include "UpdateSignature.h"
#include "UpdateSigningKey.h"

#include <windows.h>
#include <bcrypt.h>

#include <cctype>
#include <cstring>
#include <fstream>
#include <memory>

#pragma comment(lib, "bcrypt.lib")

namespace rs::update {
namespace {

constexpr char kMissing[] =
    "This update is not signed, so RocketSwap did not install it. "
    "Download RocketSwap from its official GitHub releases page instead.";
constexpr char kMalformed[] =
    "This update's signature file is damaged or in an unknown format, so RocketSwap did not install it.";
constexpr char kHashMismatch[] =
    "The downloaded update does not match its signature. It may be damaged or tampered with, "
    "so RocketSwap did not install it. Try the update again.";
constexpr char kBadSignature[] =
    "This update was not signed by the RocketSwap project, so RocketSwap did not install it.";
constexpr char kNoKeys[] =
    "This RocketSwap build has no update signing key, so it cannot verify updates. "
    "Download RocketSwap from its official GitHub releases page instead.";
constexpr char kUnreadable[] = "RocketSwap could not read the downloaded update to verify it.";

bool Succeeded(NTSTATUS status) { return status >= 0; }

struct Algorithm {
    BCRYPT_ALG_HANDLE handle = nullptr;
    explicit Algorithm(LPCWSTR id) {
        if (!Succeeded(BCryptOpenAlgorithmProvider(&handle, id, nullptr, 0))) handle = nullptr;
    }
    ~Algorithm() { if (handle) BCryptCloseAlgorithmProvider(handle, 0); }
    Algorithm(const Algorithm&) = delete;
    Algorithm& operator=(const Algorithm&) = delete;
};

struct Hash {
    BCRYPT_HASH_HANDLE handle = nullptr;
    explicit Hash(BCRYPT_ALG_HANDLE algorithm) {
        if (!algorithm || !Succeeded(BCryptCreateHash(algorithm, &handle, nullptr, 0, nullptr, 0, 0)))
            handle = nullptr;
    }
    ~Hash() { if (handle) BCryptDestroyHash(handle); }
    Hash(const Hash&) = delete;
    Hash& operator=(const Hash&) = delete;
};

struct Key {
    BCRYPT_KEY_HANDLE handle = nullptr;
    ~Key() { if (handle) BCryptDestroyKey(handle); }
};

int HexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool FromHex(std::string_view text, std::size_t bytes, std::vector<unsigned char>& out) {
    if (text.size() != bytes * 2) return false;
    out.assign(bytes, 0);
    for (std::size_t i = 0; i < bytes; ++i) {
        const int high = HexValue(text[2 * i]), low = HexValue(text[2 * i + 1]);
        if (high < 0 || low < 0) return false;
        out[i] = static_cast<unsigned char>(high * 16 + low);
    }
    return true;
}

std::string ToHex(const unsigned char* data, std::size_t size) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string text(size * 2, '0');
    for (std::size_t i = 0; i < size; ++i) {
        text[2 * i] = digits[data[i] >> 4];
        text[2 * i + 1] = digits[data[i] & 15];
    }
    return text;
}

bool Sha256(const void* data, std::size_t size, std::array<unsigned char, 32>& digest) {
    Algorithm algorithm(BCRYPT_SHA256_ALGORITHM);
    Hash hash(algorithm.handle);
    return hash.handle &&
           Succeeded(BCryptHashData(hash.handle, static_cast<PUCHAR>(const_cast<void*>(data)),
                                    static_cast<ULONG>(size), 0)) &&
           Succeeded(BCryptFinishHash(hash.handle, digest.data(), static_cast<ULONG>(digest.size()), 0));
}

bool IsVersion(std::string_view text) {
    if (text.empty() || text.size() > 64 || text.front() == '.' || text.back() == '.') return false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '.' ? text[i - 1] == '.' : (c < '0' || c > '9')) return false;
    }
    return true;
}

// Reads "name: value" lines in a fixed order. Tolerates CRLF line endings and
// a missing final newline; anything else is malformed.
bool Parse(const SignedFileFormat& format, std::string_view text, std::string& version,
           std::string& sha256Hex, std::string& signatureHex) {
    std::vector<std::string_view> lines;
    while (!text.empty()) {
        const std::size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        lines.push_back(line);
        if (end == std::string_view::npos) break;
        text.remove_prefix(end + 1);
    }
    while (!lines.empty() && lines.back().empty()) lines.pop_back();
    if (lines.size() != 5 || lines[0] != format.header) return false;
    const auto value = [&](std::size_t index, std::string_view name, std::string& out) {
        const std::string_view line = lines[index];
        if (line.size() <= name.size() + 2 || line.substr(0, name.size()) != name ||
            line.substr(name.size(), 2) != ": ")
            return false;
        out.assign(line.substr(name.size() + 2));
        return true;
    };
    std::string file;
    if (!value(1, "file", file) || file != format.fileName) return false;
    if (!value(2, "version", version) || !IsVersion(version)) return false;
    std::vector<unsigned char> scratch;
    if (!value(3, "sha256", sha256Hex) || !FromHex(sha256Hex, 32, scratch)) return false;
    if (!value(4, "signature", signatureHex) || !FromHex(signatureHex, 64, scratch)) return false;
    for (char& c : sha256Hex) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return true;
}

bool VerifyWithKey(std::string_view publicKeyHex, const std::array<unsigned char, 32>& digest,
                   const std::vector<unsigned char>& signature) {
    std::vector<unsigned char> point;
    if (!FromHex(publicKeyHex, 64, point)) return false;
    std::vector<unsigned char> blob(sizeof(BCRYPT_ECCKEY_BLOB) + point.size());
    BCRYPT_ECCKEY_BLOB header{BCRYPT_ECDSA_PUBLIC_P256_MAGIC, 32};
    std::memcpy(blob.data(), &header, sizeof(header));
    std::memcpy(blob.data() + sizeof(header), point.data(), point.size());
    Algorithm algorithm(BCRYPT_ECDSA_P256_ALGORITHM);
    Key key;
    if (!algorithm.handle ||
        !Succeeded(BCryptImportKeyPair(algorithm.handle, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key.handle,
                                       blob.data(), static_cast<ULONG>(blob.size()), 0)))
        return false;
    return Succeeded(BCryptVerifySignature(key.handle, nullptr,
                                           const_cast<PUCHAR>(digest.data()), static_cast<ULONG>(digest.size()),
                                           const_cast<PUCHAR>(signature.data()), static_cast<ULONG>(signature.size()),
                                           0));
}

}  // namespace

std::string CanonicalSignedText(std::string_view version, std::string_view sha256Hex) {
    return CanonicalSignedText(kUpdatePackageFormat, version, sha256Hex);
}

std::string CanonicalSignedText(const SignedFileFormat& format, std::string_view version,
                                std::string_view sha256Hex) {
    std::string text(format.header);
    text += "\nfile: ";
    text += format.fileName;
    text += "\nversion: ";
    text += version;
    text += "\nsha256: ";
    text += sha256Hex;
    text += "\n";
    return text;
}

std::string Sha256FileHex(const std::filesystem::path& file) {
    std::ifstream input(file, std::ios::binary);
    if (!input) return {};
    Algorithm algorithm(BCRYPT_SHA256_ALGORITHM);
    Hash hash(algorithm.handle);
    if (!hash.handle) return {};
    std::vector<char> buffer(1024 * 1024);
    while (input) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const auto count = input.gcount();
        if (count > 0 &&
            !Succeeded(BCryptHashData(hash.handle, reinterpret_cast<PUCHAR>(buffer.data()),
                                      static_cast<ULONG>(count), 0)))
            return {};
    }
    if (!input.eof()) return {};
    std::array<unsigned char, 32> digest{};
    if (!Succeeded(BCryptFinishHash(hash.handle, digest.data(), static_cast<ULONG>(digest.size()), 0)))
        return {};
    return ToHex(digest.data(), digest.size());
}

bool ReadSignedVersion(const SignedFileFormat& format, std::string_view signatureText,
                       std::string& version, std::string& sha256Hex) {
    std::string signatureHex;
    return signatureText.size() <= kMaxSignatureBytes &&
           Parse(format, signatureText, version, sha256Hex, signatureHex);
}

int CompareVersions(std::string_view left, std::string_view right) {
    while (!left.empty() || !right.empty()) {
        const auto take = [](std::string_view& text) {
            const std::size_t dot = text.find('.');
            std::string_view part = text.substr(0, dot);
            text = dot == std::string_view::npos ? std::string_view{} : text.substr(dot + 1);
            while (part.size() > 1 && part.front() == '0') part.remove_prefix(1);
            return part;
        };
        const std::string_view a = take(left), b = take(right);
        if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
        if (const int order = a.compare(b); order != 0) return order < 0 ? -1 : 1;
    }
    return 0;
}

SignatureVerification VerifyPackageSignature(const std::filesystem::path& package,
                                             std::string_view signatureText,
                                             const std::vector<std::string_view>& publicKeysHex) {
    return VerifySignedFile(kUpdatePackageFormat, package, signatureText, publicKeysHex);
}

SignatureVerification VerifySignedFile(const SignedFileFormat& format,
                                       const std::filesystem::path& package,
                                       std::string_view signatureText,
                                       const std::vector<std::string_view>& publicKeysHex) {
    SignatureVerification result;
    if (publicKeysHex.empty()) { result.error = kNoKeys; return result; }
    if (signatureText.find_first_not_of(" \t\r\n") == std::string_view::npos) {
        result.error = kMissing;
        return result;
    }
    std::string version, sha256Hex, signatureHex;
    if (signatureText.size() > kMaxSignatureBytes ||
        !Parse(format, signatureText, version, sha256Hex, signatureHex)) {
        result.error = kMalformed;
        return result;
    }
    const std::string actual = Sha256FileHex(package);
    if (actual.empty()) { result.error = kUnreadable; return result; }
    if (actual != sha256Hex) { result.error = kHashMismatch; return result; }
    const std::string signedText = CanonicalSignedText(format, version, sha256Hex);
    std::array<unsigned char, 32> digest{};
    std::vector<unsigned char> signature;
    if (!Sha256(signedText.data(), signedText.size(), digest) || !FromHex(signatureHex, 64, signature)) {
        result.error = kMalformed;
        return result;
    }
    for (const auto key : publicKeysHex) {
        if (VerifyWithKey(key, digest, signature)) {
            result.valid = true;
            result.version = version;
            return result;
        }
    }
    result.error = kBadSignature;
    return result;
}

SignatureVerification VerifySignedBytes(const SignedFileFormat& format,
                                        std::string_view payload,
                                        std::string_view signatureText,
                                        const std::vector<std::string_view>& publicKeysHex) {
    SignatureVerification result;
    if (publicKeysHex.empty()) { result.error = kNoKeys; return result; }
    if (signatureText.find_first_not_of(" \t\r\n") == std::string_view::npos) {
        result.error = kMissing;
        return result;
    }
    std::string version, sha256Hex, signatureHex;
    if (signatureText.size() > kMaxSignatureBytes ||
        !Parse(format, signatureText, version, sha256Hex, signatureHex)) {
        result.error = kMalformed;
        return result;
    }
    std::array<unsigned char, 32> payloadDigest{};
    if (!Sha256(payload.data(), payload.size(), payloadDigest)) {
        result.error = kUnreadable;
        return result;
    }
    if (ToHex(payloadDigest.data(), payloadDigest.size()) != sha256Hex) {
        result.error = kHashMismatch;
        return result;
    }
    const std::string signedText = CanonicalSignedText(format, version, sha256Hex);
    std::array<unsigned char, 32> digest{};
    std::vector<unsigned char> signature;
    if (!Sha256(signedText.data(), signedText.size(), digest) || !FromHex(signatureHex, 64, signature)) {
        result.error = kMalformed;
        return result;
    }
    for (const auto key : publicKeysHex) {
        if (VerifyWithKey(key, digest, signature)) {
            result.valid = true;
            result.version = version;
            return result;
        }
    }
    result.error = kBadSignature;
    return result;
}

std::vector<std::string_view> EmbeddedPublicKeys() {
    std::vector<std::string_view> keys;
    for (const char* key : kUpdateSigningPublicKeys)
        if (key && *key) keys.emplace_back(key);
    return keys;
}

std::vector<std::string_view> EmbeddedRosterPublicKeys() {
    std::vector<std::string_view> keys;
    for (const char* key : kRosterSigningPublicKeys)
        if (key && *key) keys.emplace_back(key);
    return keys;
}

SignatureVerification VerifyPackageSignature(const std::filesystem::path& package,
                                             std::string_view signatureText) {
    return VerifyPackageSignature(package, signatureText, EmbeddedPublicKeys());
}

}  // namespace rs::update
