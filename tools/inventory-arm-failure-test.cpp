// RS-I02 contract: arming failures name the real stage and carry captured detail.
#include "backend/InventoryArmFailure.h"
#include "app/DiagnosticEvidence.h"
#include "ui/PublicError.h"
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

void SettingsFileContracts() {
    namespace fs = std::filesystem;
    using rs::backend::ReplaceInventorySettingsFile;
    const auto check = [](bool ok, const std::string& what) { if (!ok) throw std::runtime_error(what); };
    const auto root = fs::temp_directory_path() / ("rs-arm-settings-" + std::to_string(GetCurrentProcessId()));
    fs::remove_all(root);
    fs::create_directories(root);
    const auto read = [](const fs::path& file) {
        std::ifstream input(file, std::ios::binary);
        return std::string{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()}; };

    // Written through the temporary file, which is gone afterwards.
    const auto settings = root / "title-swaps.json";
    check(ReplaceInventorySettingsFile(settings, "{\"a\":1}").empty() && read(settings) == "{\"a\":1}", "write");
    check(!fs::exists(root / "title-swaps.json.tmp"), "temporary removed");

    // The temporary file cannot be written: reported as such, target untouched.
    fs::create_directories(root / "title-swaps.json.tmp");
    auto failure = ReplaceInventorySettingsFile(settings, "{\"a\":2}");
    check(failure.rfind("title-swaps.json temporary write failed", 0) == 0, "temporary write failure: " + failure);
    check(failure.find("win32=") == std::string::npos && read(settings) == "{\"a\":1}", "no unrelated Windows code");
    fs::remove_all(root / "title-swaps.json.tmp");

    // The replace fails: the code is the replace's own, read before cleanup.
    const auto blocked = root / "blocked.json";
    fs::create_directories(blocked);
    { std::ofstream(root / "probe.tmp") << "x"; }
    check(!MoveFileExW((root / "probe.tmp").c_str(), blocked.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH),
          "probe replace must fail");
    const auto expected = GetLastError();
    failure = ReplaceInventorySettingsFile(blocked, "{}");
    check(failure == "blocked.json replace failed win32=" + std::to_string(expected), "replace failure: " + failure);
    check(!fs::exists(root / "blocked.json.tmp"), "temporary removed after failed replace");
    fs::remove_all(root);
}

int main() {
    using namespace rs::backend;
    const auto check = [](bool ok, const char* what) { if (!ok) throw std::runtime_error(what); };
    SettingsFileContracts();

    // Game open: arming runs before live delivery, so nothing was added.
    const auto live = InventoryArmFailure(InventoryArmStage::BeforeLiveDelivery, InventoryArmStep::TitleRuntimeStart,
                                          "Title proxy port is in use.\nTechnical cause:\nbind 127.0.0.1:443 failed");
    const auto livePublic = rs::ui::PublicError(live);
    // The connection cannot start under a running game, so restarting only
    // RocketSwap fails the same way. The message must say to close the game.
    check(livePublic == "No item was added because the inventory connection could not start. Close Rocket League, "
                        "restart RocketSwap, then launch the game through RocketSwap and try again. [RS-I02]", "live public");
    check(livePublic.find("Item added") == std::string::npos, "live must not claim the item was added");
    check(livePublic.find("[RS-I02]") != std::string::npos, "live code");
    const auto liveDetail = rs::app::CapturedDiagnosticDetail(livePublic, live);
    check(liveDetail == "stage=arm_before_live_delivery step=title_runtime_start detail=Title proxy port is in use. | "
                        "Technical cause: | bind 127.0.0.1:443 failed", "live detail");

    // Game closed: the save helper already registered the item for next launch.
    const auto saved = InventoryArmFailure(InventoryArmStage::AfterRegistration, InventoryArmStep::TitleRuntimeLoad,
                                           "The embedded .NET title runtime is missing.");
    const auto savedPublic = rs::ui::PublicError(saved);
    check(savedPublic == "The item is saved for your next launch, but the inventory connection could not start. "
                         "Restart RocketSwap before launching. [RS-I02]", "saved public");
    check(rs::app::CapturedDiagnosticDetail(savedPublic, saved) ==
          "stage=arm_after_registration step=title_runtime_load detail=The embedded .NET title runtime is missing.",
          "saved detail");

    // A runtime failure without detail is still captured with its stage.
    const auto bare = InventoryArmFailure(InventoryArmStage::BeforeLiveDelivery, InventoryArmStep::SettingsWrite, "");
    check(rs::ui::PublicError(bare).starts_with("No item was added because its inventory settings could not be saved. "
                                                "Close Rocket League, restart RocketSwap,"), "bare public");
    check(rs::app::CapturedDiagnosticDetail(rs::ui::PublicError(bare), bare) ==
          "stage=arm_before_live_delivery step=settings_write detail=unreported", "bare detail");

    std::cout << "PASS: RS-I02 arming failures report the stage, step and runtime detail\n";
    return 0;
}
