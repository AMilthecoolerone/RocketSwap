// Repair must not install helpers from another release or build: the archive's
// repair-release.json and its save helper are checked first. The real
// RepairLaunchFiles runs against a disposable install next to this executable
// (folder "repair-version-fixture"); nothing outside it is touched.
// Built with ROCKETSWAP_EXPECTED_SAVE_BRIDGE_SHA256 = SHA-256 of kRelease.
#include "backend/LaunchSupport.h"
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include <miniz.h>

namespace fs = std::filesystem;
namespace {
const char kRelease[] = "release helper bytes";
const char kOlder[] = "older release helper";

void Check(bool ok, const std::string& what) { if (!ok) throw std::runtime_error(what); }
std::string Read(const fs::path& p) { std::ifstream in(p, std::ios::binary); return {std::istreambuf_iterator<char>(in), {}}; }
void Write(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary | std::ios::trunc) << text;
}
// This test is built as public 2.6.3. Archives get that release file unless a
// test passes another one (or none).
const std::string kThisRelease = R"({"schema":1,"version":"2.6.3","buildId":""})";
void Zip(const fs::path& path, const std::vector<std::pair<std::string, std::string>>& files,
         const std::string& release = kThisRelease) {
    fs::remove(path);
    mz_zip_archive zip{};
    Check(mz_zip_writer_init_file(&zip, path.string().c_str(), 0) != 0, "zip init");
    for (const auto& [name, bytes] : files)
        Check(mz_zip_writer_add_mem(&zip, name.c_str(), bytes.data(), bytes.size(), MZ_DEFAULT_COMPRESSION) != 0, "zip add");
    if (!release.empty())
        Check(mz_zip_writer_add_mem(&zip, "repair-release.json", release.data(), release.size(), MZ_DEFAULT_COMPRESSION) != 0,
              "zip add release");
    Check(mz_zip_writer_finalize_archive(&zip) != 0 && mz_zip_writer_end(&zip) != 0, "zip finish");
}
}  // namespace

int main() {
    try {
        wchar_t module[32768]{};
        GetModuleFileNameW(nullptr, module, 32768);
        const auto root = fs::path(module).parent_path();
        Check(root.filename() == L"repair-version-fixture", "Run this test in its own repair-version-fixture folder.");
        SetEnvironmentVariableW(L"LOCALAPPDATA", (root / L"state").c_str());
        const auto archive = root / L"assets/repair/helpers.zip";
        const auto tools = root / L"assets/tools";
        const auto helper = tools / L"save-data/RocketSwap.SaveDataBridge.exe";
        const auto other = tools / L"swapper/RocketSwap.Swapper.exe";
        fs::create_directories(archive.parent_path());

        // 1. A correct install and an archive left over from an older release:
        //    Repair refuses before replacing anything.
        Write(helper, kRelease);
        Write(other, "damaged");
        Zip(archive, {{"save-data/RocketSwap.SaveDataBridge.exe", kOlder}, {"swapper/RocketSwap.Swapper.exe", "old swapper"}});
        auto result = rs::backend::RepairLaunchFiles();
        Check(!result.first, "an outdated archive was accepted");
        Check(result.second.find("[RS-S07]") != std::string::npos &&
              result.second.find("stage=helper_repair_archive_version") != std::string::npos &&
              result.second.find("save_bridge_matches_release=no") != std::string::npos, "RS-S07 with evidence: " + result.second);
        Check(Read(helper) == kRelease, "the correct save helper was overwritten");
        Check(Read(other) == "damaged", "another helper was replaced before the version check");

        // 1b. An archive from 2.6.2: the same save helper, an older cosmetics
        //     helper. The release file stops it before anything is replaced.
        const auto cosmetics = tools / L"native-avatar/RocketSwap.NativeAvatar.exe";
        Write(cosmetics, "2.6.3 cosmetics helper");
        const std::vector<std::pair<std::string, std::string>> older{
            {"save-data/RocketSwap.SaveDataBridge.exe", kRelease},
            {"native-avatar/RocketSwap.NativeAvatar.exe", "2.6.2 cosmetics helper"},
            {"swapper/RocketSwap.Swapper.exe", "old swapper"}};
        const auto refusedUnchanged = [&](const std::string& release, const std::string& evidence) {
            Zip(archive, older, release);
            const auto refused = rs::backend::RepairLaunchFiles();
            Check(!refused.first && refused.second.find("[RS-S07]") != std::string::npos &&
                  refused.second.find("stage=helper_repair_archive_release") != std::string::npos &&
                  refused.second.find(evidence) != std::string::npos &&
                  refused.second.find("files_changed=none") != std::string::npos, "release refused: " + refused.second);
            Check(Read(cosmetics) == "2.6.3 cosmetics helper", "the newer cosmetics helper was rolled back");
            Check(Read(other) == "damaged" && Read(helper) == kRelease, "a file changed although Repair refused");
        };
        refusedUnchanged(R"({"schema":1,"version":"2.6.2","buildId":""})",
                         "archive_version=2.6.2 archive_build=none expected_version=2.6.3 expected_build=none");
        // Archives made before the release file existed have none.
        refusedUnchanged("", "archive_version=missing archive_build=missing");
        refusedUnchanged("not json", "archive_version=unreadable");
        // Same version, another build (a private build's archive in a public install).
        refusedUnchanged(R"({"schema":1,"version":"2.6.3","buildId":"2.6.3-qa.1"})",
                         "archive_version=2.6.3 archive_build=2.6.3-qa.1 expected_version=2.6.3 expected_build=none");

        // 1c. "Fix items and titles" and its resume after a restart check the
        //     release too, and never roll title helpers back.
        const auto title = tools / L"title-proxy/RocketSwap.TitleProxyHost.dll";
        const auto pending = root / L"assets/repair/pending-repair.txt";
        Write(title, "2.6.3 title helper");
        const std::vector<std::pair<std::string, std::string>> olderTitles{
            {"title-proxy/RocketSwap.TitleProxyHost.dll", "2.6.2 title helper"}};
        for (const auto& release : {std::string(R"({"schema":1,"version":"2.6.2","buildId":""})"), std::string()}) {
            Zip(archive, olderTitles, release);
            result = rs::backend::RepairTitleRuntimeFiles();
            Check(!result.first && result.second.find("stage=helper_repair_archive_release") != std::string::npos,
                  "title repair accepted an older archive: " + result.second);
            Check(Read(title) == "2.6.3 title helper", "title repair rolled the title helper back");
            Write(pending, "titles");
            result = rs::backend::ResumePendingHelperRepair();
            Check(!result.first && result.second.find("stage=helper_repair_archive_release") != std::string::npos,
                  "resumed title repair accepted an older archive: " + result.second);
            Check(Read(title) == "2.6.3 title helper", "resumed title repair rolled the title helper back");
            // Still pending: it completes on a later start once the update is reinstalled.
            Check(Read(pending) == "titles", "a refused resume lost its pending request");
        }
        // A matching archive: the pending title repair completes and clears.
        Zip(archive, {{"title-proxy/RocketSwap.TitleProxyHost.dll", "2.6.3 title helper (fixed)"}});
        result = rs::backend::ResumePendingHelperRepair();
        Check(result.first && Read(title) == "2.6.3 title helper (fixed)" && !fs::exists(pending),
              "matching resumed title repair: " + result.second);

        // 2. A save helper entry whose data fails its checksum is refused the
        //    same way. Its compressed bytes start right after the local
        //    header's file name (miniz writes no extra field here).
        {
            Zip(archive, {{"save-data/RocketSwap.SaveDataBridge.exe", std::string(4096, 'x')}});
            std::string bytes = Read(archive);
            const std::string name = "save-data/RocketSwap.SaveDataBridge.exe";
            const auto at = bytes.find(name);
            Check(at == 30, "fixture layout");
            for (size_t i = at + name.size(); i < at + name.size() + 8; ++i) bytes[i] ^= 0x5a;
            Write(archive, bytes);
        }
        result = rs::backend::RepairLaunchFiles();
        Check(!result.first && result.second.find("archive_save_bridge_sha256_prefix=unreadable") != std::string::npos,
              "a damaged archived helper was accepted: " + result.second);
        Check(Read(helper) == kRelease, "a damaged archive changed the helper");

        // 3. The matching archive still repairs an outdated installed helper.
        Write(helper, kOlder);
        Zip(archive, {{"save-data/RocketSwap.SaveDataBridge.exe", kRelease}, {"swapper/RocketSwap.Swapper.exe", "new swapper"}});
        fs::remove(cosmetics);
        result = rs::backend::RepairLaunchFiles();
        Check(result.first && result.second.starts_with("2 helper files restored"), "matching archive repair: " + result.second);
        Check(Read(helper) == kRelease && Read(other) == "new swapper", "files restored from the matching archive");
        Check(!fs::exists(tools / L"repair-release.json"), "the release file was copied into the helpers");

        // 4. An archive without a save helper is repaired as before; the check
        //    after Repair still catches an outdated installed helper.
        Write(helper, kOlder);
        Zip(archive, {{"swapper/RocketSwap.Swapper.exe", "new swapper"}});
        result = rs::backend::RepairLaunchFiles();
        Check(!result.first && result.second.find("stage=helper_repair_version") != std::string::npos,
              "post-repair check: " + result.second);

        std::cout << "PASS: Repair refuses a recovery archive from another release before changing any file\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
