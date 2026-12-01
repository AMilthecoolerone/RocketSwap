// Contract tests for update package signatures (src/update/UpdateSignature.h).
// Usage: RocketSwapUpdateSignatureContracts.exe <new empty folder>
// Fixtures are written inside that folder. The tools\sign-update.ps1 interop
// case keeps its throwaway key in a temporary folder outside the repository
// (the script refuses key paths inside it) and deletes it afterwards.

#include "update/UpdateSignature.h"
#include "update/UpdateSignatureTesting.h"

#include <windows.h>

#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using rs::update::VerifyPackageSignature;
using rs::update::testing::EphemeralSigningKey;

namespace {

int failures = 0;

void Expect(bool condition, const std::string& what) {
    std::cout << (condition ? "PASS: " : "FAIL: ") << what << "\n";
    if (!condition) ++failures;
}

void Write(const fs::path& path, const std::string& bytes) {
    std::ofstream(path, std::ios::binary | std::ios::trunc).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

std::string Read(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    std::ostringstream text;
    text << input.rdbuf();
    return text.str();
}

std::string Replace(std::string text, const std::string& from, const std::string& to) {
    const auto at = text.find(from);
    if (at != std::string::npos) text.replace(at, from.size(), to);
    return text;
}

bool Contains(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

// A stand-in package: the verifier only cares about the bytes.
std::string Package() {
    std::string bytes = "PK\x03\x04";
    for (int i = 0; i < 300000; ++i) bytes += static_cast<char>('a' + i % 26);
    return bytes;
}

#ifdef ROCKETSWAP_SIGN_SCRIPT
int RunPowerShell(const std::wstring& arguments) {
    std::wstring command = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"" +
                           std::wstring(L"" ROCKETSWAP_SIGN_SCRIPT) + L"\" " + arguments;
    // The script's own messages (including the expected refusals) are discarded.
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    const HANDLE null = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    &inherit, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW startup{sizeof(startup)};
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = startup.hStdOutput = startup.hStdError = null;
    PROCESS_INFORMATION process{};
    std::vector<wchar_t> mutableCommand(command.begin(), command.end());
    mutableCommand.push_back(L'\0');
    const BOOL started = CreateProcessW(nullptr, mutableCommand.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
    if (null != INVALID_HANDLE_VALUE) CloseHandle(null);
    if (!started) return -1;
    WaitForSingleObject(process.hProcess, 120000);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return static_cast<int>(code);
}

std::wstring Quoted(const fs::path& path) { return L"\"" + path.wstring() + L"\""; }

void ScriptInterop(const fs::path& fixture) {
    wchar_t temp[MAX_PATH + 1]{};
    GetTempPathW(MAX_PATH, temp);
    const fs::path keyDirectory = fs::path(temp) / (L"rs-update-sign-test-" + std::to_wstring(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(keyDirectory, ec);
    fs::create_directories(keyDirectory, ec);
    const fs::path key = keyDirectory / L"test.key";
    const fs::path zip = fixture / L"script" / L"rocketswap.zip";
    fs::create_directories(zip.parent_path(), ec);
    Write(zip, Package());

    Expect(RunPowerShell(L"-GenerateKey -NoSourceUpdate -KeyPath " + Quoted(key)) == 0,
           "sign-update.ps1 generates a key pair outside the repository");
    Expect(RunPowerShell(L"-GenerateKey -NoSourceUpdate -KeyPath " + Quoted(key)) != 0,
           "sign-update.ps1 refuses to overwrite an existing key");
    const fs::path inRepository = fs::path(L"" ROCKETSWAP_SIGN_SCRIPT).parent_path() / L"in-repo-test.key";
    Expect(RunPowerShell(L"-GenerateKey -NoSourceUpdate -KeyPath " + Quoted(inRepository)) != 0 &&
               !fs::exists(inRepository),
           "sign-update.ps1 refuses a key path inside the repository");
    Expect(RunPowerShell(L"-Zip " + Quoted(zip) + L" -Version 2.6.7 -KeyPath " + Quoted(key)) != 0 &&
               !fs::exists(fs::path(zip) += L".sig"),
           "sign-update.ps1 refuses a key that is not compiled into the app");
    Expect(RunPowerShell(L"-Zip " + Quoted(zip) + L" -Version 2.6.7 -SkipEmbeddedKeyCheck -KeyPath " + Quoted(key)) == 0,
           "sign-update.ps1 signs a package");

    std::string publicKey = Read(fs::path(key) += L".pub.txt");
    while (!publicKey.empty() && (publicKey.back() == '\n' || publicKey.back() == '\r')) publicKey.pop_back();
    const std::string signature = Read(fs::path(zip) += L".sig");
    const auto good = VerifyPackageSignature(zip, signature, {publicKey});
    Expect(good.valid && good.version == "2.6.7", "the app accepts a signature made by sign-update.ps1");
    Expect(!VerifyPackageSignature(zip, signature).valid,
           "the embedded keys reject a throwaway key's signature");
    Write(zip, Package() + "!");
    Expect(!VerifyPackageSignature(zip, signature, {publicKey}).valid,
           "the app rejects a package changed after sign-update.ps1 signed it");

    // Game keys use the same key but their own signature format.
    const fs::path keys = fixture / L"keys.txt";
    Write(keys, "AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8=\n");
    Expect(RunPowerShell(L"-KeysFile " + Quoted(keys) + L" -Version 2026.11.30 -SkipEmbeddedKeyCheck -KeyPath " +
                         Quoted(key)) == 0,
           "sign-update.ps1 signs a game keys file");
    const std::string keysSignature = Read(fs::path(keys) += L".sig");
    const auto keysCheck = rs::update::VerifySignedFile(rs::update::kGameKeysFormat, keys, keysSignature, {publicKey});
    Expect(keysCheck.valid && keysCheck.version == "2026.11.30",
           "the app accepts a keys signature made by sign-update.ps1");
    Expect(!VerifyPackageSignature(keys, keysSignature, {publicKey}).valid,
           "a keys signature is never accepted as an update signature");
    Write(zip, Package());
    RunPowerShell(L"-Zip " + Quoted(zip) + L" -Version 2.6.7 -SkipEmbeddedKeyCheck -KeyPath " + Quoted(key));
    Expect(!rs::update::VerifySignedFile(rs::update::kGameKeysFormat, zip, Read(fs::path(zip) += L".sig"),
                                         {publicKey}).valid,
           "an update signature is never accepted as a keys signature");
    Write(keys, "AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8=\nchanged\n");
    Expect(!rs::update::VerifySignedFile(rs::update::kGameKeysFormat, keys, keysSignature, {publicKey}).valid,
           "the app rejects keys changed after they were signed");
    fs::remove_all(keyDirectory, ec);
}
#endif

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Usage: RocketSwapUpdateSignatureContracts <new empty folder>\n";
        return 2;
    }
    const fs::path fixture = fs::absolute(argv[1]);
    std::error_code ec;
    fs::remove_all(fixture, ec);
    fs::create_directories(fixture, ec);

    EphemeralSigningKey key, other;
    Expect(key.Valid() && other.Valid(), "test signing keys are created");
    const std::vector<std::string_view> keys{key.PublicKeyHex()};

    const fs::path zip = fixture / L"rocketswap.zip";
    Write(zip, Package());
    const std::string signature = key.Sign(zip, "2.6.7");
    Expect(!signature.empty(), "a package is signed");

    // Good signatures.
    auto result = VerifyPackageSignature(zip, signature, keys);
    Expect(result.valid && result.error.empty(), "a correctly signed package is accepted");
    Expect(result.version == "2.6.7", "the signed version is reported");
    std::string crlf;
    for (const char c : signature) crlf += c == '\n' ? std::string("\r\n") : std::string(1, c);
    Expect(VerifyPackageSignature(zip, crlf, keys).valid, "CRLF line endings in the signature file are accepted");
    Expect(VerifyPackageSignature(zip, signature, {other.PublicKeyHex(), key.PublicKeyHex()}).valid,
           "any listed key may sign (key rotation)");

    // Missing signatures.
    result = VerifyPackageSignature(zip, "", keys);
    Expect(!result.valid && Contains(result.error, "not signed"), "a missing signature is rejected");
    Expect(!VerifyPackageSignature(zip, " \r\n", keys).valid, "a blank signature file is rejected");
    result = VerifyPackageSignature(zip, signature, {});
    Expect(!result.valid && Contains(result.error, "no update signing key"),
           "a build without signing keys rejects every package");

    // Tampered packages and signatures.
    Write(zip, Package() + "tampered");
    result = VerifyPackageSignature(zip, signature, keys);
    Expect(!result.valid && Contains(result.error, "does not match"), "an appended byte is rejected");
    std::string flipped = Package();
    flipped[1000] ^= 1;
    Write(zip, flipped);
    Expect(!VerifyPackageSignature(zip, signature, keys).valid, "a changed byte is rejected");
    Write(zip, Package());
    Expect(VerifyPackageSignature(zip, signature, keys).valid, "the original package verifies again");

    result = VerifyPackageSignature(zip, Replace(signature, "version: 2.6.7", "version: 2.6.8"), keys);
    Expect(!result.valid && Contains(result.error, "not signed by the RocketSwap project"),
           "a changed version line is rejected");
    std::string badSignature = signature;
    const auto at = badSignature.find("signature: ") + 11;
    badSignature[at] = badSignature[at] == '0' ? '1' : '0';
    Expect(!VerifyPackageSignature(zip, badSignature, keys).valid, "a changed signature is rejected");

    // A signature from a key that is not trusted.
    result = VerifyPackageSignature(zip, other.Sign(zip, "2.6.7"), keys);
    Expect(!result.valid && Contains(result.error, "not signed by the RocketSwap project"),
           "a signature from another key is rejected");
    // A valid signature for another package.
    const fs::path second = fixture / L"second.zip";
    Write(second, Package() + "second");
    Expect(!VerifyPackageSignature(zip, key.Sign(second, "2.6.7"), keys).valid,
           "a signature for a different package is rejected");

    // Malformed signature files.
    for (const auto& malformed : {
             std::string("garbage"),
             Replace(signature, "RocketSwap update signature v1", "RocketSwap update signature v2"),
             Replace(signature, "file: rocketswap.zip", "file: other.zip"),
             Replace(signature, "version: 2.6.7", "version: 2.6.7-beta"),
             signature.substr(0, signature.find("signature: ")),
             signature + "extra: line\n",
             std::string(rs::update::kMaxSignatureBytes + 1, 'a')}) {
        result = VerifyPackageSignature(zip, malformed, keys);
        Expect(!result.valid && !result.error.empty(), "a malformed signature file is rejected");
    }
    Expect(!VerifyPackageSignature(fixture / L"absent.zip", signature, keys).valid,
           "a missing package is rejected");

    // The text the owner signs is fixed.
    Expect(rs::update::CanonicalSignedText("1.2.3", "ab") ==
               "RocketSwap update signature v1\nfile: rocketswap.zip\nversion: 1.2.3\nsha256: ab\n",
           "the signed text format is stable");
    Expect(rs::update::CanonicalSignedText(rs::update::kGameKeysFormat, "2026.11.30", "ab") ==
               "RocketSwap keys signature v1\nfile: keys.txt\nversion: 2026.11.30\nsha256: ab\n",
           "the keys signed text format is stable");
    using rs::update::CompareVersions;
    Expect(CompareVersions("2026.12.1", "2026.11.30") > 0 && CompareVersions("2026.11.30", "2026.11.30") == 0 &&
               CompareVersions("2026.9", "2026.10") < 0 && CompareVersions("2026.11", "2026.11.1") < 0 &&
               CompareVersions("2026.011", "2026.11") == 0,
           "keys versions compare numerically");

#ifdef ROCKETSWAP_SIGN_SCRIPT
    ScriptInterop(fixture);
#endif

    std::cout << (failures ? "FAILED: " : "All update signature contracts passed: ") << failures
              << (failures ? " failure(s)\n" : "\n");
    return failures ? 1 : 0;
}
