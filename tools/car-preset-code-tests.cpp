#include "backend/CarPresetCode.h"
#include <cassert>
#include <iostream>
int main() {
    using namespace rs::backend;
    nlohmann::json team{{"items",nlohmann::json::array()},{"primary","1257AB"},{"secondary","FFFFFF"}};
    for(int slot:CarPresetSlots)team["items"].push_back({slot,(slot==0?4284:slot==2?376:slot==3?63:slot==7||slot==12?270:0),0});
    nlohmann::json doc{{"version",1},{"name","Shared Fennec"},{"teams",nlohmann::json::array({team,team})}};
    doc["teams"][1]["primary"]="FF8000";doc["teams"][0]["items"][0][2]=12;
    const auto code=EncodeCarPreset(doc);assert(DecodeCarPreset(code)==doc);assert(DecodeCarPreset(" \n"+code+"\n")==doc);
    const auto legacy=EncodeCarPreset(doc,false);assert(legacy.starts_with("RS1."));assert(code.starts_with("RS2."));assert(DecodeCarPreset(legacy)==doc);assert(code.size()<legacy.size()/2);
    auto shared=doc;shared["creator"]="Player One";assert(DecodeCarPreset(EncodeCarPreset(shared))==shared);
    shared["creator"]=std::string(81,'x');bool creatorRejected=false;try{EncodeCarPreset(shared);}catch(...){creatorRejected=true;}assert(creatorRejected);
    shared["creator"]="bad\nname";creatorRejected=false;try{EncodeCarPreset(shared);}catch(...){creatorRejected=true;}assert(creatorRejected);
    auto invalid=[&](std::string value){bool rejected=false;try{DecodeCarPreset(value);}catch(...){rejected=true;}assert(rejected);};
    auto damaged=code;damaged[12]=damaged[12]=='A'?'B':'A';invalid(damaged);invalid(code.substr(0,code.size()-1));invalid("junk");invalid(std::string(9000,'A'));
    auto packet=[](const std::string& bytes){constexpr char alpha[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";std::string out="RS2.";unsigned bitsValue=0;int bits=0;for(unsigned char c:bytes){bitsValue=(bitsValue<<8)|c;bits+=8;while(bits>=6){bits-=6;out+=alpha[(bitsValue>>bits)&63];}}if(bits)out+=alpha[(bitsValue<<(6-bits))&63];out+='.';unsigned checksum=PresetChecksum(bytes);constexpr char hex[]="0123456789ABCDEF";for(int shift=28;shift>=0;shift-=4)out+=hex[(checksum>>shift)&15];return out;};
    invalid(packet("not compressed data"));
    std::string oversized(6001,'x');mz_ulong compressedSize=mz_compressBound(static_cast<mz_ulong>(oversized.size()));std::string compressed(compressedSize,'\0');assert(mz_compress2(reinterpret_cast<unsigned char*>(compressed.data()),&compressedSize,reinterpret_cast<const unsigned char*>(oversized.data()),static_cast<mz_ulong>(oversized.size()),MZ_BEST_COMPRESSION)==MZ_OK);compressed.resize(compressedSize);invalid(packet(compressed));
    const auto json=doc.dump();compressedSize=mz_compressBound(static_cast<mz_ulong>(json.size()));compressed.resize(compressedSize);assert(mz_compress2(reinterpret_cast<unsigned char*>(compressed.data()),&compressedSize,reinterpret_cast<const unsigned char*>(json.data()),static_cast<mz_ulong>(json.size()),MZ_BEST_COMPRESSION)==MZ_OK);compressed.resize(compressedSize);invalid(packet(compressed+"trailing junk"));
    auto bad=doc;bad["teams"][0]["items"][0][0]=2;bool rejected=false;try{EncodeCarPreset(bad);}catch(...){rejected=true;}assert(rejected);
    bad=doc;bad["teams"][1]["secondary"]="nothex";rejected=false;try{EncodeCarPreset(bad);}catch(...){rejected=true;}assert(rejected);
    std::cout<<"RS1/RS2 roundtrip, distinct teams, name/creator, damage, decompression limits, trailing data and schema checks passed. Characters: "<<legacy.size()<<" -> "<<code.size()<<".\n";
}
