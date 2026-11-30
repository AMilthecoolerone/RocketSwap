#include "backend/SelectedItemSpawn.h"
#include <cassert>
#include <iostream>
using namespace rs::backend;
struct Service final : ILoadoutService {
    int fullCalls=0, batchCalls=0;
    std::vector<std::pair<Item,int>> received;
    bool success=true;
    std::vector<Loadout> loadouts;
    std::vector<SpawnedLocalItem> spawned;
    std::string error;
    const std::vector<Loadout>& Loadouts()const override{return loadouts;}
    const Loadout* Active()const override{return nullptr;}
    void SetActive(const std::string&)override{}
    void Equip(const std::string&,ItemCategory,const std::string&,const std::string&)override{}
    void Clear(const std::string&,ItemCategory)override{}
    bool SpawnLocal(const Item&,const Paint*)override{return false;}
    bool SpawnAllLocal(const std::vector<Item>&,const std::vector<Paint>&,size_t&,size_t&)override{
        ++fullCalls;error="The item catalogue is incomplete.";return false;
    }
    bool SpawnItemVariants(const std::vector<std::pair<Item,int>>& items,size_t& added,size_t& skipped)override{
        ++batchCalls;received=items;
        if(!success){error="delivery failed";return false;}
        added=items.size()-1;skipped=1;return true;
    }
    const std::vector<SpawnedLocalItem>& SpawnedItems()const override{return spawned;}
    bool RefreshSpawnedItems()override{return true;}
    bool RemoveSpawned(const SpawnedLocalItem&)override{return false;}
    bool RemoveAllSpawned(size_t&)override{return false;}
    bool RemoveAllSpawnedTitles(size_t&)override{return false;}
    const std::string& LastError()const override{return error;}
};
Item item(int id,ItemCategory category){Item i;i.productId=id;i.category=category;i.paintable=true;return i;}
int main(){
    Service service;size_t added=0,skipped=0;
    // The screenshot's body-only selection must not require decals/explosions.
    std::vector<Item> bodies={item(4284,ItemCategory::Body),item(100,ItemCategory::Body),item(101,ItemCategory::Body)};
    assert(SpawnSelectedItems(service,bodies,added,skipped));
    assert(service.fullCalls==0 && service.batchCalls==1 && added==2 && skipped==1);
    assert(service.received.size()==3);
    for(size_t n=0;n<bodies.size();++n){
        assert(service.received[n].first.productId==bodies[n].productId);
        assert(service.received[n].second==0); // No automatic paint expansion.
    }
    std::vector<Item> mixed={item(23,ItemCategory::Body),item(52,ItemCategory::Wheels)};
    assert(SpawnSelectedItems(service,mixed,added,skipped));
    assert(service.received.size()==2 && service.fullCalls==0);
    service.success=false;
    assert(!SpawnSelectedItems(service,bodies,added,skipped));
    assert(service.LastError()=="delivery failed");
    std::cout<<"PASS: body-only/mixed selections use explicit unpainted batches; counts and delivery errors preserved.\n";
}
