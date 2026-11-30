#pragma once
#include <filesystem>
#include <string>
#include <utility>
namespace rs::backend {
struct AppearanceSettings{
    bool headlightsEnabled=false,creditsEnabled=false;
    int creditsAmount=0;
    std::string headlightsColor="5599FF";
    bool flipResetEnabled=false;
    std::string flipResetColor="C7CAFF";
    bool hideDemoSmoke=false;
    bool hideDemoBoomText=false;
    bool carTrimEnabled=false;
    bool carTrimRainbow=false;
    std::string carTrimColor="A277FF";
    float carTrimPeriod=6.f;
    bool boostColorEnabled=false;
    bool boostColorRainbow=false;
    std::string boostColor="A277FF";
    float boostColorPeriod=4.f;
};
AppearanceSettings LoadAppearance();
bool SaveAppearance(const AppearanceSettings&,std::string&);
std::pair<bool,std::string> PrepareAppearance(const std::filesystem::path&,const std::filesystem::path&);
std::pair<bool,std::string> RestoreAppearance(const std::filesystem::path&);
}
