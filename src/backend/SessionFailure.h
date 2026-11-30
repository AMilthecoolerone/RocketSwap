#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <nlohmann/json.hpp>
#include "backend/SaveHelperVersion.h"

namespace rs::backend {
inline void AppendSessionOutput(std::string& output, const char* data, size_t count) {
    constexpr size_t limit = 256 * 1024;
    if (count >= limit) { output.assign(data + count - limit, limit); return; }
    if (output.size() + count > limit) output.erase(0, output.size() + count - limit);
    output.append(data, count);
}
inline constexpr char ItemRecoveryFailureMessage[] =
    "Item preparation and recovery failed. Close Rocket League and retry recovery; if it persists, contact support. [RS-L04]";
inline constexpr char InventorySessionFailureMessage[] =
    "Inventory session recovery could not finish. Close Rocket League and restart RocketSwap; use Settings > Repair if it repeats. [RS-R04]";

inline std::string InventorySessionEvidence(bool preparing, const std::string& evidence) {
    return std::string("operation=") + (preparing ? "prepare_inventory" : "restore_inventory") + " " + evidence;
}

inline std::string CleanInventoryEvidence(std::string evidence) {
    // Old helper versions appended a raw list of save candidates and paths.
    if (const auto context = evidence.find("\nSave selection and skipped files: "); context != std::string::npos)
        evidence.resize(context);
    auto structured = nlohmann::json::parse(evidence, nullptr, false);
    if (!structured.is_object() || !structured.contains("outcome") || !structured.contains("stage"))
        return evidence;
    for (auto* detail = &structured; detail && detail->is_object();) {
        for (const auto key : {"filename", "profile", "before", "after", "named"}) detail->erase(key);
        auto next = detail->find("underlying");
        detail = next == detail->end() ? nullptr : &*next;
    }
    return structured.dump();
}

inline void AddInstalledSaveHelperIdentity(std::string& failure, std::string_view hash,
                                           std::string_view expected = {}) {
    constexpr std::string_view separator = "\nTechnical cause:\n";
    const auto detail = failure.find(separator);
    if (detail == std::string::npos) return;
    // With the build's expected fingerprint, also say whether they match.
    if (IsSha256Hex(expected))
        failure.insert(detail + separator.size(), SaveHelperVersionEvidence(hash, expected) + " ");
    else if (hash.size() == 64)
        failure.insert(detail + separator.size(), "installed_save_bridge_sha256_prefix=" +
            std::string(hash.substr(0, 12)) + " ");
}

inline std::string InventoryGameCheckFailure(bool preparing, const char* failedApi, unsigned long windowsError) {
    const char* message = failedApi
        ? "Windows could not check whether Rocket League is running. Retry after closing the game."
        : "Close Rocket League before preparing or restoring spawned items.";
    const std::string evidence = failedApi
        ? std::string("stage=game_process_check result=check_failed api=") + failedApi +
            " win32=" + std::to_string(windowsError)
        : "stage=game_process_check result=game_running process=RocketLeague.exe";
    return std::string(message) + "\nTechnical cause:\n" + InventorySessionEvidence(preparing, evidence);
}

inline std::string ItemPreparationRecoveryFailure(const std::string& preparation, const std::string& recovery) {
    return std::string(ItemRecoveryFailureMessage) + "\nPreparation failure: " + preparation + "\nRecovery failure: " + recovery;
}

inline std::pair<bool, std::string> InventorySessionResult(bool preparing, std::uint32_t code, const std::string& output) {
    auto result = nlohmann::json::parse(output, nullptr, false);
    const auto valid = [](const auto& value) {
        return value.is_object() && value.contains("success") && value["success"].is_boolean();
    };
    if (!valid(result)) {
        // stderr can contain a library warning before/after the helper's
        // single-line JSON response. Do not mistake that for a failed cleanup.
        for (size_t start = 0; start < output.size();) {
            const auto end = output.find('\n', start);
            const auto line = output.substr(start, end == std::string::npos ? end : end - start);
            auto candidate = nlohmann::json::parse(line, nullptr, false);
            if (valid(candidate)) result = std::move(candidate);
            if (end == std::string::npos) break;
            start = end + 1;
        }
    }
    if (valid(result)) {
        const auto count = result.find("registered");
        const std::uint64_t registered = count != result.end() && (count->is_number_unsigned() ||
            (count->is_number_integer() && count->get<std::int64_t>() >= 0)) ? count->get<std::uint64_t>() : 0;
        // A successful preparation can carry a warning, e.g. RS-S08 when no
        // save exists yet and saved items wait for the next launch.
        if (code == 0 && result["success"].get<bool>() && preparing && result.contains("warning") &&
            result["warning"].is_string() && !result["warning"].get<std::string>().empty())
            return {true, result["warning"].get<std::string>()};
        if (code == 0 && result["success"].get<bool>()) return {true, preparing ?
            "Prepared " + std::to_string(registered) + " saved spawned item(s) for this launch." :
            "Managed inventory and WebCache recovery finished; saved RocketSwap selections were retained."};
        std::string message;
        for (const auto field : {"message", "error"})
            if (result.contains(field) && result[field].is_string()) { message = result[field].get<std::string>(); break; }
        if (!message.empty()) {
            if (result.contains("technicalReason") && result["technicalReason"].is_string()) {
                const auto evidence = CleanInventoryEvidence(result["technicalReason"].get<std::string>());
                if (!evidence.empty() && evidence != message)
                    message += "\nTechnical cause:\n" + InventorySessionEvidence(preparing, evidence);
            }
            return {false, message};
        }
    }
    char status[32]{};
    std::snprintf(status, sizeof(status), "0x%08X", static_cast<unsigned int>(code));
    return {false, std::string(InventorySessionFailureMessage) + "\nTechnical cause:\n" +
        InventorySessionEvidence(preparing, std::string("stage=helper_response exit_code=") + status) +
        "\nHelper output: " + (output.empty() ? "<empty>" : output.substr(output.size() > 256 * 1024 ? output.size() - 256 * 1024 : 0))};
}
}
