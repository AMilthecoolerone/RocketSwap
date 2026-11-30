#pragma once
#include "backend/Types.h"
#include <array>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_set>
#include <nlohmann/json.hpp>
#include <miniz.h>

namespace rs::backend {
inline constexpr std::array<int,12> CarPresetSlots{0,1,2,3,4,5,7,12,13,14,15,18};
inline ItemCategory CarPresetCategory(int slot) {
    switch(slot) {
    case 0:return ItemCategory::Body; case 1:return ItemCategory::Decal;
    case 2:return ItemCategory::Wheels; case 3:return ItemCategory::Boost;
    case 4:return ItemCategory::Antenna; case 5:return ItemCategory::Topper;
    case 7:case 12:return ItemCategory::PaintFinish; case 13:return ItemCategory::EngineAudio;
    case 14:return ItemCategory::Trail; case 15:return ItemCategory::Explosion;
    case 18:return ItemCategory::PlayerAnthem;
    default:throw std::invalid_argument("The code contains an unsupported car slot.");
    }
}
inline bool PresetHex(const std::string& hex) {
    return hex.size()==6 && std::all_of(hex.begin(),hex.end(),[](unsigned char c){return std::isxdigit(c)!=0;});
}
inline void ValidateCarPreset(const nlohmann::json& doc) {
    if(!doc.is_object() || !doc.contains("version") || !doc["version"].is_number_integer() || doc["version"]!=1 ||
        !doc.contains("name") || !doc["name"].is_string() || doc["name"].get<std::string>().size()>80 ||
        !doc.contains("teams") || !doc["teams"].is_array() || doc["teams"].size()!=2)
        throw std::invalid_argument("This RocketSwap preset code is invalid or unsupported.");
    for(unsigned char c:doc["name"].get<std::string>()) if(c<32) throw std::invalid_argument("Invalid preset name.");
    if(doc.contains("creator")) {
        if(!doc["creator"].is_string() || doc["creator"].get<std::string>().size()>80)
            throw std::invalid_argument("Invalid preset creator.");
        for(unsigned char c:doc["creator"].get<std::string>()) if(c<32) throw std::invalid_argument("Invalid preset creator.");
    }
    for(const auto& team:doc["teams"]) {
        if(!team.is_object() || !team.contains("primary") || !team.contains("secondary") ||
            !team["primary"].is_string() || !team["secondary"].is_string() ||
            !PresetHex(team["primary"].get<std::string>()) || !PresetHex(team["secondary"].get<std::string>()) ||
            !team.contains("items") || !team["items"].is_array() || team["items"].size()!=CarPresetSlots.size())
            throw std::invalid_argument("The preset needs both team colors and a complete car loadout.");
        std::unordered_set<int> slots;
        for(const auto& item:team["items"]) {
            if(!item.is_array() || item.size()!=3 || !item[0].is_number_integer() ||
                !item[1].is_number_integer() || !item[2].is_number_integer()) throw std::invalid_argument("Invalid preset item.");
            const int slot=item[0].get<int>(), product=item[1].get<int>(), paint=item[2].get<int>();
            CarPresetCategory(slot);
            if(!slots.insert(slot).second || product<0 || product>1000000 || paint<0 || paint>18 ||
                (!product && paint) || (!product && (slot==0 || slot==2 || slot==3 || slot==7 || slot==12)))
                throw std::invalid_argument("The preset contains an invalid or duplicate item slot.");
        }
    }
}
inline void ValidateCarPresetCatalog(const nlohmann::json& doc,const std::vector<Item>& catalog) {
    ValidateCarPreset(doc);
    for(const auto& team:doc["teams"]) for(const auto& entry:team["items"]) {
        const int id=entry[1].get<int>(); if(!id) continue;
        const auto item=std::find_if(catalog.begin(),catalog.end(),[id](const Item& i){return i.productId==id;});
        if(item==catalog.end() || item->category!=CarPresetCategory(entry[0].get<int>()) ||
            !SupportsSpawnPaintId(*item,entry[2].get<int>()))
            throw std::invalid_argument("An item or paint in this preset is unavailable in your catalogue.");
    }
}
inline std::uint32_t PresetChecksum(const std::string& bytes) {
    std::uint32_t value=2166136261u; for(unsigned char c:bytes) value=(value^c)*16777619u; return value;
}
inline std::string EncodeCarPreset(const nlohmann::json& doc,bool shorter=true) {
    ValidateCarPreset(doc); const auto bytes=doc.dump();
    if(bytes.size()>6000) throw std::invalid_argument("The preset is too large.");
    std::string packed=bytes;
    if(shorter){
        mz_ulong size=mz_compressBound(static_cast<mz_ulong>(bytes.size()));packed.resize(size);
        if(mz_compress2(reinterpret_cast<unsigned char*>(packed.data()),&size,
            reinterpret_cast<const unsigned char*>(bytes.data()),static_cast<mz_ulong>(bytes.size()),MZ_BEST_COMPRESSION)!=MZ_OK)
            throw std::runtime_error("The preset code could not be shortened.");
        packed.resize(size);
    }
    constexpr char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string code=shorter?"RS2.":"RS1."; unsigned buffer=0; int bits=0;
    for(unsigned char c:packed) {buffer=(buffer<<8)|c;bits+=8;while(bits>=6){bits-=6;code+=alphabet[(buffer>>bits)&63];}}
    if(bits) code+=alphabet[(buffer<<(6-bits))&63];
    code+='.';const auto checksum=PresetChecksum(packed);constexpr char hex[]="0123456789ABCDEF";
    for(int shift=28;shift>=0;shift-=4) code+=hex[(checksum>>shift)&15];
    return code;
}
inline nlohmann::json DecodeCarPreset(std::string code) {
    const auto first=code.find_first_not_of(" \r\n\t"),last=code.find_last_not_of(" \r\n\t");
    if(first==std::string::npos) throw std::invalid_argument("Paste a RocketSwap preset code first.");
    code=code.substr(first,last-first+1);
    const auto end=code.rfind('.');
    const bool compressed=code.starts_with("RS2.");
    if(code.size()>8100 || (!code.starts_with("RS1.")&&!compressed) || end<=4 || end==std::string::npos || code.size()-end!=9)
        throw std::invalid_argument("Use a complete RocketSwap preset code beginning with RS1. or RS2.");
    std::string bytes;unsigned buffer=0;int bits=0;constexpr std::string_view alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    for(size_t i=4;i<end;++i) {
        const auto value=alphabet.find(code[i]); if(value==std::string_view::npos) throw std::invalid_argument("The preset code contains an invalid character.");
        buffer=(buffer<<6)|static_cast<unsigned>(value);bits+=6;
        if(bits>=8){bits-=8;bytes+=static_cast<char>((buffer>>bits)&255);}
    }
    if(bits>=6 || (bits && (buffer&((1u<<bits)-1)))) throw std::invalid_argument("The preset code is incomplete.");
    std::uint32_t checksum=0;
    for(size_t i=end+1;i<code.size();++i) {const auto c=static_cast<unsigned char>(std::toupper(code[i]));const auto value=std::string_view("0123456789ABCDEF").find(c);if(value==std::string_view::npos)throw std::invalid_argument("Invalid preset checksum.");checksum=(checksum<<4)|static_cast<unsigned>(value);}
    if(checksum!=PresetChecksum(bytes)) throw std::invalid_argument("The preset code is damaged. Copy it again.");
    if(compressed){
        std::string expanded(6000,'\0');mz_ulong outputSize=static_cast<mz_ulong>(expanded.size()),inputSize=static_cast<mz_ulong>(bytes.size());
        if(mz_uncompress2(reinterpret_cast<unsigned char*>(expanded.data()),&outputSize,
            reinterpret_cast<const unsigned char*>(bytes.data()),&inputSize)!=MZ_OK || inputSize!=bytes.size())
            throw std::invalid_argument("The shortened preset code is invalid or too large.");
        expanded.resize(outputSize);bytes=std::move(expanded);
    }
    auto doc=nlohmann::json::parse(bytes); ValidateCarPreset(doc); return doc;
}
}
