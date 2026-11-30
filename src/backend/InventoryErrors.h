#pragma once
#include <string>
#include <sstream>
#include <nlohmann/json.hpp>

namespace rs::backend {
inline std::string InventoryFailure(const std::string& output) {
    std::istringstream lines(output);
    std::string line, message;
    while (std::getline(lines, line)) {
        const auto value = nlohmann::json::parse(line, nullptr, false);
        if (value.is_object()) {
            for (const char* key : {"message", "error"})
                if (value.contains(key) && value[key].is_string()) message = value[key].get<std::string>();
            if(!message.empty() && value.contains("technicalReason") && value["technicalReason"].is_string())
                message+="\nTechnical cause:\n"+value["technicalReason"].get<std::string>();
        }
    }
    if (!message.empty()) return message;
    if (output.find("No Rocket League save was found") != std::string::npos)
        return "No local save was found. Reach the main menu once to create one, and make OneDrive Documents available offline. [RS-I03]";
    if (output.find("PermissionError") != std::string::npos || output.find("denied") != std::string::npos)
        return "Windows blocked access to the save or backup folder. Check folder permissions and Windows Security protection history. [RS-I04]";
    return "The inventory action failed without a clear reason. Restart RocketSwap and retry; if it continues, report this error code. [RS-I01]";
}
}
