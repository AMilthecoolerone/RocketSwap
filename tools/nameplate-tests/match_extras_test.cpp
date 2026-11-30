#include <array>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#define private public
#include "backend/MatchExtras.h"
#undef private
#include "backend/MatchExtras.cpp"
#include <cassert>
#include <iostream>
int main() {
    auto root=std::filesystem::current_path()/"build"/("extras-check-"+std::to_string(GetCurrentProcessId()));
    SetEnvironmentVariableW(L"LOCALAPPDATA",root.c_str());
    auto& service=rs::backend::MatchExtras::Get();
    service.impl_->worker.request_stop();service.impl_->worker.join();
    rs::backend::ExtrasConfig c;c.soundsEnabled=true;
    c.chats.push_back({"Passing left!",1,VK_F5,0});
    c.sounds.push_back({"fixture.wav",0,0,45,true});
    c.sounds.push_back({"fixture.wav",1,1,45,true});
    c.sounds.push_back({"fixture.wav",3,0,45,true});
    c.sounds.push_back({"fixture.wav",4,0,45,true});
    assert(service.Save(c));
    nlohmann::json persisted;std::ifstream(root/L"RocketSwapRS"/L"match-extras.json")>>persisted;
    assert(persisted["chats"][0]["message"]=="Passing left!");
    service.Event("MatchCreated",nlohmann::json::object());
    nlohmann::json state={{"Game",{{"Target",{{"Name","Local"}}}}},{"Players",nlohmann::json::array({{{"Name","Local"},{"TeamNum",0},{"Saves",0}},{{"Name","Teammate"},{"TeamNum",0},{"Saves",0}}})}};
    service.Event("UpdateState",state);
    assert(service.impl_->pending.empty());
    service.Event("GoalScored",{{"Scorer",{{"Name","Opponent"},{"TeamNum",1}}}});
    assert(service.impl_->pending.empty());
    service.Event("GoalScored",{{"Scorer",{{"Name","Local"},{"TeamNum",0}}}});
    assert(service.impl_->pending.size()==1);
    service.Event("GoalScored",{{"Scorer",{{"Name","Local"},{"TeamNum",0}}}});
    assert(service.impl_->pending.size()==1);
    state["Players"][1]["Saves"]=1;service.Event("UpdateState",state);
    assert(service.impl_->pending.size()==2);
    service.Event("StatEvent",{{"EventName","CrossbarHit"},{"MainTarget","Local"}});
    assert(service.impl_->pending.size()==3);
    service.Event("StatEvent",{{"EventName","FlipReset"},{"Player",{{"Name","Local"}}}});
    assert(service.impl_->pending.size()==4);
    service.Event("FlipReset",{{"Player",{{"Name","Local"}}}});
    assert(service.impl_->pending.size()==4);
    service.Event("Disconnected",nlohmann::json::object());
    assert(!service.impl_->active && service.impl_->stopAudio);
    std::cout<<"PASS: settings, local/team scopes, save deltas, duplicate suppression, disconnect. No chat or audio emitted.\n";
}
