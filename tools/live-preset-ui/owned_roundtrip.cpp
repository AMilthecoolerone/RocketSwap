#include "backend/LiveCarPreset.h"
#include "backend/CarPresetCode.h"
#include "backend/Services.h"
#include <fstream>
#include <iostream>
#include <chrono>

using namespace rs::backend;
class NoSpawn final:public ILoadoutService {
    std::vector<Loadout> loadouts;std::vector<SpawnedLocalItem> spawned;std::string error="An owned-preset test unexpectedly requested spawning.";
public:
    int calls=0;
    const std::vector<Loadout>& Loadouts()const override{return loadouts;}
    const Loadout* Active()const override{return nullptr;}
    void SetActive(const std::string&)override{}
    void Equip(const std::string&,ItemCategory,const std::string&,const std::string&)override{}
    void Clear(const std::string&,ItemCategory)override{}
    bool SpawnLocal(const Item&,const Paint*)override{++calls;return false;}
    bool SpawnAllLocal(const std::vector<Item>&,const std::vector<Paint>&,size_t&,size_t&)override{++calls;return false;}
    bool SpawnItemVariants(const std::vector<std::pair<Item,int>>&,size_t&,size_t&)override{++calls;return false;}
    const std::vector<SpawnedLocalItem>& SpawnedItems()const override{return spawned;}
    bool RefreshSpawnedItems()override{return true;}
    bool RemoveSpawned(const SpawnedLocalItem&)override{return false;}
    bool RemoveAllSpawned(size_t&)override{return false;}
    bool RemoveAllSpawnedTitles(size_t&)override{return false;}
    const std::string& LastError()const override{return error;}
};
int main(int argc,char**argv){
    if(argc!=2)return 2;
    const char* names[]={"Unpainted","Crimson","Lime","Black","Sky Blue","Cobalt","Burnt Sienna","Forest Green","Purple","Pink","Orange","Grey","Titanium White","Saffron"};
    std::vector<Paint> paints;for(int i=0;i<14;++i){Paint p;p.name=names[i];p.gameId=i;paints.push_back(p);}
    nlohmann::json timings;
    auto capture=[&](const char* label){auto start=std::chrono::steady_clock::now();auto r=CaptureLiveCarPreset(paints);timings[label]=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count();if(!r.second.empty())throw std::runtime_error(r.second);return r.first;};
    try{
        const auto original=capture("coldExportMs");auto warm=capture("warmExportMs");if(original["teams"]!=warm["teams"])throw std::runtime_error("Car changed during export test.");
        auto alternate=original;for(auto& team:alternate["teams"])for(auto& item:team["items"])if(item[0]==0)item={0,23,0};
        std::vector<Item> catalog;for(const auto& preset:{original,alternate})for(const auto& team:preset["teams"])for(const auto& e:team["items"]){if(e[1]==0)continue;Item i;i.productId=e[1];i.category=CarPresetCategory(e[0]);i.paintable=true;catalog.push_back(i);}
        NoSpawn loadouts;
        auto apply=[&](const nlohmann::json& p,const char* label){auto start=std::chrono::steady_clock::now();auto r=ApplyLiveCarPreset(p,paints,loadouts,catalog);timings[label]=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count();if(!r.first)throw std::runtime_error(r.second);};
        try{apply(alternate,"switchToOctaneMs");apply(original,"ownedBlackFennecImportMs");}
        catch(...){auto restored=ApplyLiveCarPreset(original,paints,loadouts,catalog);if(!restored.first)std::cerr<<"Restoration error: "<<restored.second<<'\n';throw;}
        const auto after=capture("verifiedExportMs");if(after["teams"]!=original["teams"])throw std::runtime_error("The complete original preset was not restored.");
        if(loadouts.calls)throw std::runtime_error("Owned items triggered spawning.");timings["spawnCalls"]=loadouts.calls;timings["verified"]=true;
        std::ofstream out(argv[1]);out<<timings.dump(2);std::cout<<timings.dump()<<'\n';return 0;
    }catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}
}
