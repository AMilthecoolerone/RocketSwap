// RS-S05 contract: a save helper from another release is detected, refused for
// save changes, and identified (installed vs expected) in every report.
// Built with a fixed expected fingerprint; argv[1] is a new scratch folder.
#include "backend/SaveHelperVersion.h"
#include "backend/SessionFailure.h"
#include "app/DiagnosticEvidence.h"
#include "app/PrivateBuildArchive.h"
#include "ui/PublicError.h"
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

int main(int argc, char** argv) {
    namespace fs = std::filesystem;
    using namespace rs::backend;
    const auto check = [](bool ok, const char* what) { if (!ok) throw std::runtime_error(what); };
    check(argc == 2, "usage: save-helper-version-test <new scratch folder>");

    // Report 13: installed 8fd4176b0197, release 2387ed4bcaec.
    const std::string old = "8fd4176b0197" + std::string(52, '0');
    const std::string release = "2387ed4bcaec2499dc8d79e03f537b9427c43dfae0b280e5fa82a068aeb83c3c";
    check(SaveHelperMismatch(old, release) && !SaveHelperMismatch(release, release), "mismatch");
    check(!SaveHelperMismatch(old, ""), "an unset expectation never blocks");
    check(SaveHelperMismatch("", release), "an unreadable helper does not pass");
    check(SaveHelperVersionEvidence(old, release) ==
          "installed_save_bridge_sha256_prefix=8fd4176b0197 expected_save_bridge_sha256_prefix=2387ed4bcaec "
          "save_bridge_matches_release=no", "evidence");
    check(SaveHelperVersionEvidence(release, "") ==
          "installed_save_bridge_sha256_prefix=2387ed4bcaec expected_save_bridge_sha256_prefix=unset "
          "save_bridge_matches_release=unknown", "evidence without expectation");

    const auto failure = SaveHelperMismatchFailure(old, release);
    const auto summary = rs::ui::PublicError(failure);
    check(summary.find("[RS-S07]") != std::string::npos && summary.find("Repair") != std::string::npos, "public");
    check(summary.find("sha256") == std::string::npos, "public message stays free of hashes");
    check(rs::app::CapturedDiagnosticDetail(summary, failure) == "stage=save_helper_version " +
          SaveHelperVersionEvidence(old, release), "captured");

    // Recovery failures keep their cause and now say whether the helper matches.
    std::string pending = "Pending [RS-S05]\nTechnical cause:\noperation=restore_inventory {\"stage\":\"required_recovery_target\"}";
    AddInstalledSaveHelperIdentity(pending, old, release);
    check(pending.find("Technical cause:\n" + SaveHelperVersionEvidence(old, release) + " operation=restore_inventory") !=
          std::string::npos, "recovery identity");
    std::string legacy = "Pending [RS-S05]\nTechnical cause:\nx";
    AddInstalledSaveHelperIdentity(legacy, old);
    check(legacy == "Pending [RS-S05]\nTechnical cause:\ninstalled_save_bridge_sha256_prefix=8fd4176b0197 x", "legacy identity");

    // The real file check against this build's expected fingerprint, with the
    // cache refreshed when Repair replaces the file.
    const fs::path root = fs::absolute(argv[1]);
    check(!fs::exists(root), "scratch folder must be new");
    fs::create_directories(root);
    const auto helper = root / "RocketSwap.SaveDataBridge.exe";
    { std::ofstream(helper, std::ios::binary) << "release helper bytes"; }
    check(InstalledSaveHelperSha256(helper) == rs::app::PrivateBuildFileHash(helper), "hash");
    check(InstalledSaveHelperSha256(helper) == ExpectedSaveBridgeSha256, "test build expects the release fixture");
    check(!SaveHelperVersionBlock(helper), "matching helper runs");
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    { std::ofstream(helper, std::ios::binary | std::ios::trunc) << "older release helper"; }
    const auto block = SaveHelperVersionBlock(helper);
    check(block && block->find("save_bridge_matches_release=no") != std::string::npos, "old helper is refused");
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    { std::ofstream(helper, std::ios::binary | std::ios::trunc) << "release helper bytes"; }
    check(!SaveHelperVersionBlock(helper), "repaired helper runs again");
    fs::remove_all(root);

    std::cout << "PASS: save helper from another release is refused and identified\n";
    return 0;
}
