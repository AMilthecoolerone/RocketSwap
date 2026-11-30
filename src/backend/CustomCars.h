#pragma once
#include <filesystem>
#include <string>
#include <utility>
#include <vector>
namespace rs::backend {
struct CustomCar { std::string id, name, meshPath; int bodyId=23; };
struct CustomCarSettings { bool enabled = false; std::string selected; };
std::vector<CustomCar> LoadCustomCars();
CustomCarSettings LoadCustomCarSettings();
bool SaveCustomCarSettings(const CustomCarSettings&, std::string& error);
std::pair<bool,std::string> ImportCustomCar(const std::filesystem::path& zip, const std::filesystem::path& assets);
std::pair<bool,std::string> PrepareCustomCars(const std::filesystem::path& game, const std::filesystem::path& assets);
std::pair<bool,std::string> RestoreCustomCars(const std::filesystem::path& assets);
}
