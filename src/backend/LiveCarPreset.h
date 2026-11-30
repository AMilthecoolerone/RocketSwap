#pragma once
#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <vector>
#include "backend/Types.h"
namespace rs::backend {
class ILoadoutService;
std::pair<nlohmann::json,std::string> CaptureLiveCarPreset(const std::vector<Paint>& paints);
std::pair<bool,std::string> ApplyLiveCarPreset(const nlohmann::json& preset,const std::vector<Paint>& paints,
    ILoadoutService& loadouts,const std::vector<Item>& catalog);
}
