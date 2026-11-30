#include "backend/CarPaletteStore.h"
#include <cassert>
#include <iostream>
using Json=nlohmann::json;
Json Read(const std::filesystem::path& path){std::ifstream in(path);Json saved;in>>saved;return saved;}
int main(int argc,char** argv){
 assert(argc==2);
 const auto folder=std::filesystem::path(argv[1])/std::to_string(GetCurrentProcessId());
 const auto file=folder/"car-colors.txt";
 const auto primary=Json::array({Json::array({"FFFFFF","000000"}),Json::array({"ABCDEF","123456"})});
 Json saved={{"version",2},{"primaryRows",primary},{"secondaryRows",primary},{"primaryOverrides",Json::object()},{"secondaryOverrides",Json::object()}};
 rs::backend::SaveCarPaletteFile(file,saved);
 saved["primaryRows"].erase(0);saved["secondaryRows"].erase(0);
 rs::backend::SaveCarPaletteFile(file,saved);
 assert(Read(file)["primaryRows"].size()==1 && Read(file)["primaryRows"][0][0]=="ABCDEF");
 saved["primaryRows"]=Json::array();saved["secondaryRows"]=Json::array();
 rs::backend::SaveCarPaletteFile(file,saved);
 assert(std::filesystem::is_regular_file(file));
 assert(Read(file)["primaryRows"].empty() && Read(file)["secondaryRows"].empty());
 assert(!std::filesystem::exists(std::filesystem::path(file.wstring()+L".stage")));
 // A failed replacement must leave the persisted deletion/default intact.
 const auto stage=std::filesystem::path(file.wstring()+L".stage");
 std::filesystem::create_directory(stage);std::ofstream(stage/"blocked")<<"fixture";
 bool failed=false;try{rs::backend::SaveCarPaletteFile(file,Json{{"version",999}});}catch(const std::runtime_error&){failed=true;}
 assert(failed && Read(file)==saved);
 std::cout<<"PASS: deleted rows persist after reload, explicit defaults prevent hydration, failed writes retain saved palette.\n";
}
