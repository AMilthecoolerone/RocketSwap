#include "backend/PreparedConfigFile.h"
#include "backend/SessionFailure.h"
#include "backend/InventoryErrors.h"
#include "app/DiagnosticEvidence.h"
#include "ui/PublicError.h"
#include <thread>
#include <iostream>
#include <stdexcept>

int main(int argc, char** argv) {
    namespace fs = std::filesystem;
    using namespace rs::backend;
    const auto check = [](bool ok) { if (!ok) throw std::runtime_error("Session failure contract failed"); };
    const auto read = [](const fs::path& path) { std::ifstream in(path); return std::string(std::istreambuf_iterator<char>(in), {}); };
    check(argc == 2);
    const fs::path root = fs::absolute(argv[1]);
    check(!fs::exists(root));
    fs::create_directories(root);
    const auto config = root / "title-swaps.json";
    check(WritePreparedConfig(config, "old"));
    HANDLE blocker = CreateFileW(config.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    check(blocker != INVALID_HANDLE_VALUE);
    check(!WritePreparedConfig(config, "must not replace old"));
    CloseHandle(blocker);
    check(read(config) == "old");
    blocker = CreateFileW(config.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    check(blocker != INVALID_HANDLE_VALUE);
    std::thread unlock([blocker] { Sleep(125); CloseHandle(blocker); });
    bool saved = WritePreparedConfig(config, "new complete snapshot");
    unlock.join();
    check(saved && read(config) == "new complete snapshot");
    for (const auto& file : fs::directory_iterator(root)) check(file.path() == config);

    auto clean = InventorySessionResult(false, 0, "library warning\n{\"success\":true}\ntrailing library warning\n");
    check(clean.first);
    auto crash = InventorySessionResult(false, 0xc0000005, "fatal runtime failure");
    check(!crash.first && crash.second.find("0xC0000005") != std::string::npos && crash.second.find("fatal runtime failure") != std::string::npos);
    check(!InventorySessionResult(false, 0, "").first);
    check(!InventorySessionResult(false, 1, "{\"success\":true}").first);
    check(InventorySessionResult(true, 0, "{\"success\":true,\"registered\":\"invalid type\"}").first);
    auto failure = InventorySessionResult(false, 1, "noise\n{\"success\":false,\"message\":\"failure\",\"technicalReason\":\"KeyError: webCache\"}\n");
    check(!failure.first && failure.second.find("KeyError: webCache") != std::string::npos);
    const std::string saveFailure="{\"success\":false,\"message\":\"Save unsupported [RS-S01]\",\"technicalReason\":\"private-user layout=114 stage=layout\"}";
    auto save=InventorySessionResult(true,1,saveFailure);
    check(!save.first && save.second.find("layout=114")!=std::string::npos && rs::ui::PublicError(save.second).find("RS-S01")!=std::string::npos);
    const auto saveSummary = rs::ui::PublicError(save.second);
    check(rs::app::CapturedDiagnosticDetail(saveSummary, save.second) ==
        "operation=prepare_inventory private-user layout=114 stage=layout");
    check(rs::app::CapturedDiagnosticDetail(saveSummary, saveSummary).empty());
    check(InventoryFailure(saveFailure).find("stage=layout")!=std::string::npos);
    const auto legacyReason = R"({"outcome":"recovery_pending","stage":"required_recovery_target","filename":"managed.save","underlying":{"outcome":"temporarily_unavailable","stage":"snapshot","filename":"managed.save"}})"
        "\nSave selection and skipped files: [{\"filename\":\"unrelated.save\"}]";
    const nlohmann::json legacyFailure{{"success", false}, {"message", "Pending [RS-S05]"}, {"technicalReason", legacyReason}};
    auto pendingSave = InventorySessionResult(false, 1, legacyFailure.dump());
    AddInstalledSaveHelperIdentity(pendingSave.second, std::string(64, 'a'));
    check(!pendingSave.first && pendingSave.second.find("installed_save_bridge_sha256_prefix=aaaaaaaaaaaa") != std::string::npos &&
          pendingSave.second.find("required_recovery_target") != std::string::npos &&
          pendingSave.second.find(".save") == std::string::npos);
    const auto running = InventoryGameCheckFailure(false, nullptr, 0);
    const auto unavailable = InventoryGameCheckFailure(false, "CreateToolhelp32Snapshot", 5);
    const auto runningSummary = rs::ui::PublicError(running);
    const auto unavailableSummary = rs::ui::PublicError(unavailable);
    check(runningSummary != unavailableSummary);
    check(rs::app::CapturedDiagnosticDetail(runningSummary, running).find("result=game_running") != std::string::npos);
    check(rs::app::CapturedDiagnosticDetail(unavailableSummary, unavailable) ==
        "operation=restore_inventory stage=game_process_check result=check_failed api=CreateToolhelp32Snapshot win32=5");
    auto both = ItemPreparationRecoveryFailure("prepare: private-user\\file.upk", "restore: corrupted backup");
    check(both.find("prepare: private-user") != std::string::npos && both.find("restore: corrupted backup") != std::string::npos);
    check(rs::ui::PublicError(both) == ItemRecoveryFailureMessage);
    check(rs::app::CapturedDiagnosticDetail(ItemRecoveryFailureMessage, both) == both);
    check(rs::ui::PublicError(crash.second) == InventorySessionFailureMessage);
    std::string captured, spam(300000, 'x');
    AppendSessionOutput(captured, spam.data(), spam.size());
    const std::string response = "\n{\"success\":true}\n";
    AppendSessionOutput(captured, response.data(), response.size());
    check(captured.size() <= 256 * 1024 && InventorySessionResult(false, 0, captured).first);
    std::cout << "PASS: locked config retains old file, temporary lock retry, complete replacement, cleanup diagnostics, noisy JSON, crash/empty-output failure, both rollback causes and public privacy.\n";
}
