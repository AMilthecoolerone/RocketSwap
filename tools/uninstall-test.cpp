#include "Removal.h"
#include <windows.h>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;
using rs::app::uninstall::RemoveFiles;

void Check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void CheckCertificateRemoval() {
    HCERTSTORE store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, 0, nullptr);
    Check(store != nullptr, "Cannot create isolated store");
    HCRYPTPROV provider = 0;
    Check(CryptAcquireContextW(&provider, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT),
          "Cannot create temporary provider");
    HCRYPTKEY key = 0;
    Check(CryptGenKey(provider, AT_SIGNATURE, 2048 << 16, &key), "Cannot create temporary key");
    auto add = [&](const wchar_t* name) {
        BYTE bytes[256];
        CERT_NAME_BLOB subject{sizeof(bytes), bytes};
        Check(CertStrToNameW(X509_ASN_ENCODING, name, CERT_X500_NAME_STR, nullptr,
                             bytes, &subject.cbData, nullptr), "Invalid fixture subject");
        CRYPT_KEY_PROV_INFO info{};
        info.dwKeySpec = AT_SIGNATURE;
        auto cert = CertCreateSelfSignCertificate(provider, &subject, CERT_CREATE_SELFSIGN_NO_KEY_INFO,
                                                  &info, nullptr, nullptr, nullptr, nullptr);
        Check(cert && CertAddCertificateContextToStore(store, cert, CERT_STORE_ADD_NEW, nullptr),
              "Cannot create fixture root");
        CertFreeCertificateContext(cert);
    };
    add(L"O=RocketSwap, CN=RocketSwap Local Root CA");
    add(L"O=Example, CN=RocketSwap Local Root CA");
    add(L"O=RocketSwap, CN=RocketSwap Local Root CA");
    CryptDestroyKey(key);
    CryptReleaseContext(provider, 0);
    using rs::app::uninstall::RemoveRocketSwapRoots;
    Check(RemoveRocketSwapRoots(store), "Cannot remove rotated roots");
    Check(RemoveRocketSwapRoots(store), "Missing root should be harmless");
    auto remaining = CertEnumCertificatesInStore(store, nullptr);
    wchar_t org[64]{};
    Check(remaining && CertGetNameStringW(remaining, CERT_NAME_ATTR_TYPE, 0,
          const_cast<char*>(szOID_ORGANIZATION_NAME), org, ARRAYSIZE(org)) && !wcscmp(org, L"Example"),
          "Unrelated root was removed");
    Check(!CertEnumCertificatesInStore(store, remaining), "RocketSwap root remains");
    Check(CertCloseStore(store, CERT_CLOSE_STORE_CHECK_FLAG), "Leaked certificate reference");
}

int main() {
    try {
        CheckCertificateRemoval();
        const auto base = fs::temp_directory_path() /
            (L"RocketSwap-uninstall-test-" + std::to_wstring(GetCurrentProcessId()));
        Check(fs::create_directory(base), "Fixture must be new");
        const auto root = base / L"Games & Apps" / L"RocketSwapApp";
        const auto exe = root / L"RocketSwap.exe";
        const auto font = root / L"assets/fonts/Inter-Regular.ttf";
        const auto logo = root / L"assets/images/logo.png";
        auto write = [](const fs::path& path) {
            fs::create_directories(path.parent_path());
            Check(bool(std::ofstream(path) << "fixture"), "Cannot write fixture");
        };
        write(exe);
        Check(!RemoveFiles(exe) && fs::exists(exe), "Unknown installation removed");
        write(font);
        write(logo);
        write(root / L"updater.exe");
        write(root / L"assets/images/personal.png");
        write(root / L"notes.txt");
        write(base / L"RocketSwapApp-backup" / L"RocketSwap.exe");
        Check(!RemoveFiles(root / L"Other.exe"), "Accepted another executable");
        HANDLE lock = CreateFileW(logo.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        Check(lock != INVALID_HANDLE_VALUE, "Lock fixture failed");
        const bool removed = RemoveFiles(exe);
        CloseHandle(lock);
        Check(!removed && fs::exists(exe) && fs::exists(font) && fs::exists(root / L"updater.exe"),
              "Partial uninstall on locked file");
        // A loaded DLL can allow opening with DELETE rights but fail when
        // Windows tries to mark it for deletion. This used to remove earlier files.
        const auto dll = root / L"assets/tools/title-proxy/Microsoft.Win32.Primitives.dll";
        fs::create_directories(dll.parent_path());
        wchar_t system[MAX_PATH]{};
        Check(GetSystemDirectoryW(system, MAX_PATH) != 0, "System directory unavailable");
        fs::copy_file(fs::path(system) / L"version.dll", dll);
        HMODULE mapped = LoadLibraryExW(dll.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
        Check(mapped != nullptr, "Could not map DLL fixture");
        std::wstring failure;
        const bool deleted = RemoveFiles(exe, false, &failure);
        FreeLibrary(mapped);
        Check(!deleted && failure.find(dll.filename().wstring()) != std::wstring::npos &&
              failure.find(L"Windows error") != std::wstring::npos, "Missing DLL diagnostic");
        Check(fs::exists(exe) && fs::exists(logo) && fs::exists(font) && fs::exists(root / L"updater.exe"),
              "Mapped DLL failure removed other files");
        write(root / L"assets/tools/swapper/Resources/keys.txt");
        const auto outside = base / L"outside";
        write(outside / L"helpers.zip");
        const auto link = root / L"assets/repair";
        std::error_code ec;
        fs::create_directory_symlink(outside, link, ec);
        if (!ec) {
            Check(!RemoveFiles(exe) && fs::exists(outside / L"helpers.zip"), "Followed a directory link");
            fs::remove(link);
        } else std::cout << "Directory symlink fixture unavailable\n";
        mapped = LoadLibraryExW(dll.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
        Check(mapped != nullptr, "Could not reload DLL fixture");
        rs::app::uninstall::PendingRemoval pending;
        Check(RemoveFiles(exe, false, &failure, &pending), "Removal with persistent DLL lock failed");
        Check(pending.files.size() == 1 && fs::exists(pending.files.front()) && !fs::exists(dll),
              "Mapped DLL was not isolated");
        Check(rs::app::uninstall::FinishPending(pending) && pending.retrying,
              "Temporary DLL retry did not start");
        Sleep(350);
        Check(fs::exists(pending.files.front()), "Expected a mapped image pending removal");
        FreeLibrary(mapped);
        for (int attempt = 0; attempt < 120 && fs::exists(pending.folder); ++attempt) Sleep(50);
        Check(!fs::exists(pending.folder), "Temporary DLL or its cleanup script remains");
        Check(!fs::exists(exe) && !fs::exists(font) && !fs::exists(logo) && !fs::exists(root / L"updater.exe") &&
              !fs::exists(dll) && !fs::exists(root / L"assets/tools/swapper/Resources/keys.txt"),
              "Installed files remain");
        Check(fs::exists(root / L"notes.txt") && fs::exists(root / L"assets/images/personal.png") &&
              fs::exists(base / L"RocketSwapApp-backup/RocketSwap.exe"), "Unrelated files removed");
        for (const auto& file : {root / L"notes.txt", root / L"assets/images/personal.png",
                                base / L"RocketSwapApp-backup/RocketSwap.exe", outside / L"helpers.zip"})
            fs::remove(file);
        Check(fs::remove(root / L"assets/images") && fs::remove(root / L"assets"), "Unexpected asset files");
        write(exe); write(font); write(logo);
        Check(RemoveFiles(exe) && !fs::exists(root), "Empty app directory was not removed");
        const auto uninstaller = root / L"Uninstall.exe";
        const auto script = root / L"RocketSwap-Uninstall.cmd";
        write(uninstaller);
        write(script);
        Check(!rs::app::uninstall::StartBatch(root) && fs::exists(script), "Overwrote an existing script");
        fs::remove(script);
        HANDLE self = CreateFileW(uninstaller.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                  OPEN_EXISTING, 0, nullptr);
        Check(self != INVALID_HANDLE_VALUE, "Uninstaller lock failed");
        Check(rs::app::uninstall::StartBatch(root), "Batch startup failed");
        Sleep(350);
        Check(fs::exists(uninstaller), "Did not wait for the executable to close");
        CloseHandle(self);
        for (int attempt = 0; attempt < 100 && fs::exists(root); ++attempt) Sleep(50);
        Check(!fs::exists(uninstaller) && !fs::exists(script), "Self cleanup failed");
        Check(!fs::exists(root), "Cleanup left an empty RocketSwapApp folder");
        fs::remove(root.parent_path());
        fs::remove(base / L"RocketSwapApp-backup");
        fs::remove(outside);
        fs::remove(base);
        std::cout << "PASS: isolated root certificate cleanup, mapped DLL rollback and retry, runtime files, locks, file ownership, custom location and batch cleanup\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
