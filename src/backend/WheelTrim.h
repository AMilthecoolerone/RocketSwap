#pragma once
#include <filesystem>
#include <string>
#include <utility>
namespace rs::backend {
struct WheelTrimSettings {
    bool enabled=false;
    bool rainbow=false;
    std::string color="A277FF";
    float period=6.f;
};
WheelTrimSettings LoadWheelTrim();
bool SaveWheelTrim(const WheelTrimSettings&,std::string& error);
std::pair<bool,std::string> PrepareWheelTrim(const std::filesystem::path& game,const std::filesystem::path& assets);
std::pair<bool,std::string> RestoreWheelTrim(const std::filesystem::path& assets);
}
