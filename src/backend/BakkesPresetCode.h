#pragma once
#include "backend/CarPresetCode.h"
#include <vector>

namespace rs::backend {
// Independent, bounded reader for BakkesMod's public loadout wire format.
// Format reference: bakkesmodorg/BakkesModLoadoutLib. No plugin is required.
inline nlohmann::json DecodeBakkesPreset(std::string code,const nlohmann::json& inherited) {
    ValidateCarPreset(inherited);
    if(code.size()>8100) throw std::invalid_argument("The car code is too large.");
    code.erase(std::remove_if(code.begin(),code.end(),[](unsigned char c){return std::isspace(c)!=0;}),code.end());
    if(code.starts_with("http")) throw std::invalid_argument("Copy the car code from BakkesPlugins and paste that code here.");
    constexpr std::string_view alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::vector<unsigned char> bytes;unsigned buffer=0;int bits=0,padding=0;
    for(unsigned char c:code) {
        if(c=='='){++padding;continue;}
        const auto value=alphabet.find(c);
        if(padding || value==std::string_view::npos) throw std::invalid_argument("This is not a valid BakkesPlugins car code.");
        buffer=(buffer<<6)|static_cast<unsigned>(value);bits+=6;
        if(bits>=8){bits-=8;bytes.push_back(static_cast<unsigned char>((buffer>>bits)&255));}
    }
    if(bytes.size()<4 || padding>2 || bits>=6 || (bits && (buffer&((1u<<bits)-1))) ||
       (padding && (code.size()%4 || padding!=(bits==2?1:bits==4?2:0))))
        throw std::invalid_argument("The BakkesPlugins code is incomplete.");
    const unsigned version=bytes[0]&63u,size=(bytes[0]>>6)|(static_cast<unsigned>(bytes[1])<<2);
    if(version<2 || version>4) throw std::invalid_argument("This BakkesMod code version is not supported. Use a version 2, 3 or 4 car code.");
    if(size<4 || size>bytes.size() || bytes.size()>size+1 || (bytes.size()>size && bytes.back()!=0))
        throw std::invalid_argument("The BakkesPlugins code has an invalid length.");
    unsigned checksum=255;for(unsigned i=3;i<size;++i)checksum^=bytes[i];
    if(checksum!=bytes[2])throw std::invalid_argument("The BakkesPlugins code is damaged. Copy it again.");
    size_t at=24;
    const auto read=[&](int width){
        if(at+width>static_cast<size_t>(size)*8)throw std::invalid_argument("The BakkesPlugins code is truncated.");
        unsigned value=0;for(int i=0;i<width;++i,++at)value|=((bytes[at/8]>>(at%8))&1u)<<i;return value;
    };
    auto result=inherited;result["name"]="Community design";result.erase("creator");
    result["source"]="bakkesplugins";result["inheritsUnspecified"]=true;
    result["inheritedFrom"]=inherited.value("name",std::string{"saved car"});
    // The public encoder omits zero-product entries. In a saved Garage design,
    // those empty optional slots must not retain the donor car's accessories.
    // Required parts/finishes and non-overridden colors still use the saved car.
    for(auto& team:result["teams"])for(auto& item:team["items"]){
        const int slot=item[0].get<int>();
        if(slot==1 || slot==4 || slot==5 || slot==13 || slot==14 || slot==15 || slot==18)item={slot,0,0};
    }
    const bool same=read(1)!=0;
    const auto team=[&](int number){
        nlohmann::json overrides=nlohmann::json::array();unsigned seen=0;
        const unsigned count=read(4);
        for(unsigned i=0;i<count;++i){
            const unsigned slot=read(5),product=read(version>=4?16:13),paint=read(1)?read(6):0;
            if(std::find(CarPresetSlots.begin(),CarPresetSlots.end(),static_cast<int>(slot))==CarPresetSlots.end() ||
                (seen&(1u<<slot)) || paint>18)
                throw std::invalid_argument("This code contains an unsupported or duplicate item setting.");
            seen|=1u<<slot;overrides.push_back({slot,product,paint});
        }
        const bool color=read(1)!=0;
        if(color)for(const char* key:{"primary","secondary"}){
            const unsigned red=read(8),green=read(8),blue=read(8),rgb=(red<<16)|(green<<8)|blue;
            std::string hex(6,'0');constexpr char digits[]="0123456789ABCDEF";
            for(int i=0;i<6;++i)hex[i]=digits[(rgb>>(20-i*4))&15];result["teams"][number][key]=hex;
        }
        if(version>=3 && read(6)!=0)
            throw std::invalid_argument("This code uses a team-branded wheel override that RocketSwap cannot import accurately yet.");
        for(const auto& item:overrides)for(auto& target:result["teams"][number]["items"])
            if(target[0]==item[0])target=item;
        return std::make_pair(overrides,color);
    };
    const auto blue=team(0);
    if(same){
        for(const auto& item:blue.first)for(auto& target:result["teams"][1]["items"])if(target[0]==item[0])target=item;
        if(blue.second)for(const char* key:{"primary","secondary"})result["teams"][1][key]=result["teams"][0][key];
    }else team(1);
    // Encoders can emit an extra all-zero wheel/padding byte. No unknown
    // nonzero extension is silently discarded.
    while(at<static_cast<size_t>(size)*8)if(read(1))throw std::invalid_argument("This car code contains unsupported extra settings.");
    ValidateCarPreset(result);return result;
}
}
