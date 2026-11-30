#pragma once
#include "backend/CarPresetCode.h"
#include <windows.h>
#include <filesystem>
#include <fstream>

namespace rs::backend {
inline std::filesystem::path CarPresetLibraryPath() {
    wchar_t path[32768]{};
    if(!GetEnvironmentVariableW(L"LOCALAPPDATA",path,32768))throw std::runtime_error("Local preset storage is unavailable.");
    return std::filesystem::path(path)/L"RocketSwapRS"/L"car-preset-library.json";
}
inline void ValidateCarPresetLibrary(const nlohmann::json& entries) {
    if(!entries.is_array())throw std::runtime_error("The saved preset library could not be read. Your file was kept.");
    for(const auto& entry:entries){ValidateCarPreset(entry.at("preset"));if(entry.at("preset").dump().size()>6000)throw std::runtime_error("A saved preset is too large. Your library file was kept.");if(!entry.at("expanded").is_boolean())throw std::runtime_error("Invalid saved preset display state.");}
}
inline nlohmann::json LoadCarPresetLibrary(const std::filesystem::path& path) {
    if(!std::filesystem::exists(path))return nlohmann::json::array();
    std::ifstream in(path,std::ios::binary);auto doc=nlohmann::json::parse(in);
    if(doc.at("version")!=1)throw std::runtime_error("Unsupported preset library version. Your file was kept.");
    auto entries=doc.at("entries");ValidateCarPresetLibrary(entries);return entries;
}
inline void SaveCarPresetLibrary(const std::filesystem::path& path,const nlohmann::json& entries) {
    ValidateCarPresetLibrary(entries);std::filesystem::create_directories(path.parent_path());
    auto pending=path;pending+=L".pending";
    try {
        {std::ofstream out(pending,std::ios::binary|std::ios::trunc);out<<nlohmann::json{{"version",1},{"entries",entries}}.dump();out.flush();if(!out)throw std::runtime_error("Your preset library could not be saved.");}
        if(!MoveFileExW(pending.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Your preset library could not be saved. The previous library was kept.");
    }catch(...){std::error_code ec;std::filesystem::remove(pending,ec);throw;}
}
inline void RememberCarPreset(nlohmann::json& entries,const nlohmann::json& preset) {
    ValidateCarPreset(preset);
    for(auto& entry:entries)if(entry.at("preset")==preset){entry["expanded"]=true;return;}
    entries.insert(entries.begin(),nlohmann::json{{"preset",preset},{"expanded",true}});
}
} // namespace rs::backend
