#pragma once
#include <windows.h>
#include <cerrno>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace rs::backend {

// Where an item request was when the private-match loadout could not be armed.
// The game-open path arms before live delivery, so nothing has been added yet.
// The game-closed path arms after the save helper registered the item for the
// next launch, so the item is already saved.
enum class InventoryArmStage { BeforeLiveDelivery, AfterRegistration };

// Which step of arming failed.
enum class InventoryArmStep { SettingsPath, SettingsWrite, SettingsParse, TitleRuntimeLoad, TitleRuntimeStart };

inline const char* InventoryArmStageName(InventoryArmStage stage) {
    return stage == InventoryArmStage::BeforeLiveDelivery ? "arm_before_live_delivery" : "arm_after_registration";
}

inline const char* InventoryArmStepName(InventoryArmStep step) {
    switch (step) {
    case InventoryArmStep::SettingsPath: return "settings_path";
    case InventoryArmStep::SettingsWrite: return "settings_write";
    case InventoryArmStep::SettingsParse: return "settings_parse";
    case InventoryArmStep::TitleRuntimeLoad: return "title_runtime_load";
    default: return "title_runtime_start";
    }
}

// Writes the inventory settings file through a temporary file. Returns an empty
// string on success, otherwise the failing step and its own error: a failed
// temporary write and a failed replace are reported separately, and the
// Windows error is read before cleanup can overwrite it.
inline std::string ReplaceInventorySettingsFile(const std::filesystem::path& path, std::string_view text) {
    const auto name = path.filename().string();
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    auto temporary = path;
    temporary += L".tmp";
    errno = 0;
    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    if (output) output.write(text.data(), static_cast<std::streamsize>(text.size()));
    output.close();
    if (!output) {
        const int code = errno;
        std::filesystem::remove(temporary, ec);
        return name + " temporary write failed" + (code ? " errno=" + std::to_string(code) : std::string{});
    }
    if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const DWORD code = GetLastError();
        std::filesystem::remove(temporary, ec);
        return name + " replace failed win32=" + std::to_string(code);
    }
    return {};
}

// Keep runtime detail on one line so it stays inside this report's single
// technical section, even when the runtime's own text has line breaks.
inline std::string FlattenInventoryArmDetail(std::string_view detail) {
    std::string flat;
    for (const char c : detail) {
        if (c == '\r') continue;
        if (c == '\n') { if (!flat.empty() && flat.back() != ' ') flat += " | "; continue; }
        flat += c;
    }
    while (!flat.empty() && (flat.back() == ' ' || flat.back() == '|')) flat.pop_back();
    return flat.empty() ? "unreported" : flat;
}

// Public message for the stage, plus a technical cause the diagnostic
// reporter captures (PublicError strips everything after the separator).
// BeforeLiveDelivery means the game is open, and a restarted RocketSwap cannot
// start the connection until it closes, so that advice closes the game first.
inline std::string InventoryArmFailure(InventoryArmStage stage, InventoryArmStep step, std::string_view detail) {
    const bool settings = step == InventoryArmStep::SettingsPath || step == InventoryArmStep::SettingsWrite ||
                          step == InventoryArmStep::SettingsParse;
    const std::string problem = settings ? "its inventory settings could not be saved"
                                         : "the inventory connection could not start";
    std::string message = stage == InventoryArmStage::BeforeLiveDelivery
        ? "No item was added because " + problem +
              ". Close Rocket League, restart RocketSwap, then launch the game through RocketSwap and try again. [RS-I02]"
        : "The item is saved for your next launch, but " + problem +
              ". Restart RocketSwap before launching. [RS-I02]";
    message += "\nTechnical cause:\nstage=";
    message += InventoryArmStageName(stage);
    message += " step=";
    message += InventoryArmStepName(step);
    message += " detail=" + FlattenInventoryArmDetail(detail);
    return message;
}

}  // namespace rs::backend
