#pragma once
#include <filesystem>
#include <string>
#include <utility>
#include <nlohmann/json.hpp>
namespace rs::backend {
// Garage slots are edited only while the game is closed; export is read-only.
std::pair<nlohmann::json,std::string> CaptureCarPreset(const std::string& gameRoot,const std::filesystem::path& assets,int targetSlot=-1);
std::pair<nlohmann::json,std::string> ListGameCarPresets(const std::filesystem::path& assets);
std::pair<nlohmann::json,std::string> ImportGameCarPreset(const nlohmann::json& preset,int targetSlot,
    const std::string& revision,bool replaceConfirmed,const std::string& gameRoot,const std::filesystem::path& assets);
std::pair<bool,std::string> ApplyCarPreset(const nlohmann::json& preset,const std::string& gameRoot,const std::filesystem::path& assets);
std::string ActiveCarPresetName();
bool DisableCarPreset();
}
