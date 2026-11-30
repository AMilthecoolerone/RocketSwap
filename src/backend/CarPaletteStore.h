#pragma once
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <windows.h>
#include <nlohmann/json.hpp>
namespace rs::backend {
inline std::filesystem::file_time_type SaveCarPaletteFile(const std::filesystem::path& path,const nlohmann::json& saved) {
    std::filesystem::create_directories(path.parent_path());
    const auto stage=std::filesystem::path(path.wstring()+L".stage");
    std::ofstream out(stage,std::ios::binary|std::ios::trunc);
    out<<saved.dump(2)<<'\n';out.close();
    if(!out || !MoveFileExW(stage.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) {
        std::error_code ignored;std::filesystem::remove(stage,ignored);
        throw std::runtime_error("Your palette could not be saved. The previous choice was kept.");
    }
    return std::filesystem::last_write_time(path);
}
}
