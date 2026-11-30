#include "backend/BakkesPresetCode.h"
#include <iostream>
#include <fstream>
#include <map>

int main(int argc,char** argv) {
    using namespace rs::backend;
    const auto check=[](bool value){if(!value)throw std::runtime_error("Bakkes preset contract failed");};
    nlohmann::json base{{"version",1},{"name","Existing garage car"},{"teams",nlohmann::json::array()}};
    for(int team=0;team<2;++team){nlohmann::json items=nlohmann::json::array();
        for(int slot:CarPresetSlots)items.push_back({slot,slot==0?23:slot==2?360:slot==3?32:(slot==7||slot==12)?270:0,0});
        base["teams"].push_back({{"items",items},{"primary",team?"334455":"112233"},{"secondary","AABBCC"}});
    }
    const auto item=[](const auto& doc,int team,int slot){for(const auto& entry:doc["teams"][team]["items"])if(entry[0]==slot)return entry;throw std::runtime_error("Missing slot");};
    auto occupied=base;
    for(auto& team:occupied["teams"])for(auto& entry:team["items"]){
        const int slot=entry[0].get<int>();
        const std::map<int,int> extras{{1,4434},{4,1},{5,224},{13,1786},{14,1898},{15,1903},{18,5538}};
        if(extras.contains(slot)){entry[1]=extras.at(slot);entry[2]=0;}
    }
    const auto squishy=DecodeBakkesPreset("wwZkDfDCgFgLhwECnA+IfUAvYAVWG0rUL2ADAA==",occupied);
    for(int team=0;team<2;++team){
        check(item(squishy,team,0)==nlohmann::json::array({0,4284,0}));
        check(item(squishy,team,2)==nlohmann::json::array({2,363,3}));
        for(int slot:{1,4,5,13,14,18})check(item(squishy,team,slot)==nlohmann::json::array({slot,0,0}));
        check(item(squishy,team,15)==nlohmann::json::array({15,2817,0}));
        check(item(squishy,team,7)==nlohmann::json::array({7,4127,0}) && item(squishy,team,12)==nlohmann::json::array({12,4127,0}));
        check(squishy["teams"][team]["primary"]=="D58612" && squishy["teams"][team]["secondary"]=="F50BD8");
    }
    check(DecodeCarPreset(EncodeCarPreset(squishy))==squishy);
    if(argc==2){std::ofstream out(argv[1]);out<<squishy.dump(2);check(static_cast<bool>(out));}
    for(const auto& code:{"ggLyJEhFJAAAAA==","wwLyJEhFJAAAAAA=","BAP3JEhFIAEAAAAA"}){
        const auto split=DecodeBakkesPreset(code,occupied);
        check(item(split,0,1)==nlohmann::json::array({1,4434,0}));
        check(item(split,0,4)==nlohmann::json::array({4,1,0}));
        check(item(split,1,1)==nlohmann::json::array({1,0,0}) && item(split,1,4)==nlohmann::json::array({4,0,0}));
        for(int team=0;team<2;++team){
            for(int slot:{5,13,14,15,18})check(item(split,team,slot)==nlohmann::json::array({slot,0,0}));
            for(int slot:{0,2,3,7,12})check(item(split,team,slot)==item(occupied,team,slot));
            check(split["teams"][team]["primary"]==occupied["teams"][team]["primary"]);
        }
    }
    for(int team=0;team<2;++team){const auto empty=DecodeBakkesPreset("wgGgA1wAAA==",occupied);for(int slot:{1,4,5,13,14,15,18})check(item(empty,team,slot)==nlohmann::json::array({slot,0,0}));}
    // Fixtures from BakkesPlugins car 511 and the upstream v4 example.
    const std::string website="Qwy3DPDCQ/iBGYEXDgMEOB+Q4zwCAAQsPLUCBXjhIfzAjMALhwECnA8oAECAOgAAAA==";
    const auto full=DecodeBakkesPreset(website,base);
    check(item(full,0,0)==nlohmann::json::array({0,4284,3}));
    check(item(full,1,2)==nlohmann::json::array({2,376,3}));
    check(full["teams"][0]["primary"]=="000001" && full["teams"][0]["secondary"]=="0B4FAD");
    check(full["teams"][1]["secondary"]=="EA0000");
    const auto white=DecodeBakkesPreset("AgeqDVyATJCKBIvJjE+TcZgs8wJW5v//fz8/Pw==",base);
    for(int team=0;team<2;++team){
        check(white["teams"][team]["primary"]=="FFFFFF" && white["teams"][team]["secondary"]=="FDFCFC");
        check(item(white,team,0)==nlohmann::json::array({0,23,12}));
        check(item(white,team,7)==item(base,team,7)); // This code leaves the finish unchanged.
        check(item(white,team,12)==nlohmann::json::array({12,270,0}));
    }
    const auto partial=DecodeBakkesPreset("hAMwB1wABMItCGEWAAA=",base);
    check(item(partial,0,1)==nlohmann::json::array({1,8375,0}));
    check(item(partial,1,2)==nlohmann::json::array({2,358,0}));
    check(partial["teams"][0]["primary"]=="112233" && partial["teams"][1]["primary"]=="334455");
    check(item(partial,0,3)==item(base,0,3) && partial["inheritedFrom"]==base["name"]);
    check(DecodeCarPreset(EncodeCarPreset(full))==full);
    check(DecodeBakkesPreset("  \n"+website+"\r\n",base)==full);
    const auto older=DecodeBakkesPreset("wgGgA1wAAA==",base);
    check(item(older,0,0)==nlohmann::json::array({0,23,0}) && older["teams"]==base["teams"]);
    std::string corrupted=website;corrupted[8]='A';
    for(const auto& invalid:std::vector<std::string>{"",corrupted,website.substr(0,website.size()-10),website+"AAAA","https://bakkesplugins.com/cars/511", "wwGiA1wAAg==", "BAJdA1wA/AE=", "BAJD418AAAA="}){
        bool failed=false;try{DecodeBakkesPreset(invalid,base);}catch(const std::exception&){failed=true;}check(failed);
    }
    std::cout<<"PASS: car 570 with occupied donor slots, omitted optional item removal on both teams, v2/v3/v4 split-team handling, retained explicit decals/colors/finishes, required-part inheritance, RS roundtrip and invalid input refusal.\n";
}
