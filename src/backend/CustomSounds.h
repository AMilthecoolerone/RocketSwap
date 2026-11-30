#pragma once
#include <array>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>
namespace rs::backend::sounds {
struct Clip {
    std::string file, name;
    float duration=0, start=0, end=0, volume=1;
    std::vector<float> peaks;
};
using Config=std::array<Clip,3>;
using Result=std::pair<bool,std::string>;
Config Load();
Result Save(const Config& config);
Result Import(int kind,const std::filesystem::path& mp3);
Result Remove(const std::filesystem::path& install,int kind);
Result Preview(const Clip& clip);
void StopPreview();
Result Apply(const std::filesystem::path& install,int kind,const Clip& clip,bool restore=false);
bool IsApplied(const std::filesystem::path& install,int kind);
// Called only for real CrossbarHit packets from the game stats feed.
bool CrossbarHit(const std::string& packet);
const char* Label(int kind);
}
