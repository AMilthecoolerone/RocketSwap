#pragma once
#include <filesystem>
#include <string>
#include <utility>
namespace rs::backend {
struct AppearanceSettings{bool headlightsEnabled=false,creditsEnabled=false;int creditsAmount=0;std::string headlightsColor="5599FF";};
AppearanceSettings LoadAppearance();
bool SaveAppearance(const AppearanceSettings&,std::string&);
std::pair<bool,std::string> PrepareAppearance(const std::filesystem::path&,const std::filesystem::path&);
std::pair<bool,std::string> RestoreAppearance(const std::filesystem::path&);
}
