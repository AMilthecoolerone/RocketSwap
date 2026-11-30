#include "backend/CarPresetLibrary.h"
#include <cassert>
#include <iostream>
int main(){
 using namespace rs::backend;
 const auto folder=std::filesystem::current_path()/"build"/"preset-library-tests";
 std::filesystem::create_directories(folder);const auto path=folder/"library.json";
 nlohmann::json team{{"items",nlohmann::json::array()},{"primary","1257AB"},{"secondary","FFFFFF"}};
 for(int slot:CarPresetSlots)team["items"].push_back({slot,slot==0?4284:slot==2?376:slot==3?63:slot==7||slot==12?270:0,0});
 nlohmann::json preset{{"version",1},{"name","Owned Black Fennec"},{"creator","Z"},{"teams",nlohmann::json::array({team,team})}};
 preset["teams"][0]["items"][0][2]=12;preset["teams"][1]["primary"]="FF8000";
 auto entries=LoadCarPresetLibrary(path);assert(entries.empty());
 RememberCarPreset(entries,preset);SaveCarPresetLibrary(path,entries);
 entries=LoadCarPresetLibrary(path);assert(entries.size()==1&&entries[0]["preset"]==preset);
 RememberCarPreset(entries,DecodeCarPreset(EncodeCarPreset(preset)));assert(entries.size()==1);
 auto second=preset;second["name"]="Another design";RememberCarPreset(entries,second);
 entries[1]["expanded"]=false;SaveCarPresetLibrary(path,entries);entries=LoadCarPresetLibrary(path);
 assert(entries.size()==2&&!entries[1]["expanded"].get<bool>()&&entries[1]["preset"]==preset);
 entries.erase(entries.begin());SaveCarPresetLibrary(path,entries);assert(LoadCarPresetLibrary(path).at(0).at("preset")==preset);
 auto oversized=entries;oversized[0]["preset"]["extra"]=std::string(6500,'x');bool sizeRejected=false;try{SaveCarPresetLibrary(path,oversized);}catch(...){sizeRejected=true;}assert(sizeRejected);assert(LoadCarPresetLibrary(path).at(0).at("preset")==preset);
 entries.clear();SaveCarPresetLibrary(path,entries);assert(LoadCarPresetLibrary(path).empty());
 {std::ofstream out(path);out<<"broken";}
 bool rejected=false;try{LoadCarPresetLibrary(path);}catch(...){rejected=true;}assert(rejected);
 std::ifstream in(path);std::string raw;in>>raw;assert(raw=="broken");in.close();
 std::filesystem::remove(path);std::filesystem::remove(folder);
 std::cout<<"Persistence, colors/paint/name/creator, duplicate prevention, collapse state, deletion isolation, empty library and corrupted-file preservation passed.\n";
}
