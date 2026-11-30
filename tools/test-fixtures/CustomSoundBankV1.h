#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace rs::backend::legacy_sounds {
using Bytes=std::vector<unsigned char>;
inline unsigned U32(const Bytes& b,size_t p) {
    if(p+4>b.size()) throw std::runtime_error("The game sound bank is incomplete.");
    unsigned n;std::memcpy(&n,b.data()+p,4);return n;
}
inline void Put(Bytes& b,size_t p,unsigned n) { if(p+4>b.size())throw std::runtime_error("Invalid sound-bank field.");std::memcpy(b.data()+p,&n,4); }
inline void Add(Bytes& b,unsigned n) { const auto p=b.size();b.resize(p+4);Put(b,p,n); }
struct Chunk { std::string tag;Bytes data; };
inline std::vector<Chunk> Chunks(const Bytes& b) {
    std::vector<Chunk> out;size_t p=0;
    while(p<b.size()) {
        if(p+8>b.size())throw std::runtime_error("The game sound bank is incomplete.");
        const auto n=U32(b,p+4);if(n>b.size()-p-8)throw std::runtime_error("The game sound bank is incomplete.");
        out.push_back({std::string((const char*)b.data()+p,4),Bytes(b.begin()+p+8,b.begin()+p+8+n)});p+=8+n;
    } return out;
}
inline Bytes Join(const std::vector<Chunk>& chunks) {
    Bytes out;for(const auto& c:chunks) { out.insert(out.end(),c.tag.begin(),c.tag.end());Add(out,(unsigned)c.data.size());out.insert(out.end(),c.data.begin(),c.data.end()); }return out;
}
struct Target { const wchar_t* bank;unsigned event;std::vector<std::pair<unsigned,unsigned>> sources; };
inline const Target& SoundTarget(int kind) {
    static const Target targets[]={
        {L"SFX_Car_Movements.bnk",1940150147,{{150444258,735289122},{904120012,147676153}}},
        {L"SFX_GoalEvent.bnk",4205868694,{{839352282,760109082}}},
        {L"SFX_Impacts.bnk",3148440168,{{212868928,475705185},{271188371,669690799},{475125881,133966691},{497536922,115400850},{526167708,240643015},{807714716,761884854}}}
    };
    if(kind<0 || kind>2)throw std::runtime_error("Unknown custom sound.");return targets[kind];
}
// Only known, embedded game cues are changed. Other media and HIRC nodes stay intact.
inline Bytes PatchBank(const Bytes& original,int kind,const Bytes& wave) {
    const auto& target=SoundTarget(kind);auto chunks=Chunks(original);
    std::map<std::string,size_t> indexes;
    for(size_t i=0;i<chunks.size();++i)if(!indexes.emplace(chunks[i].tag,i).second)throw std::runtime_error("Duplicate sound-bank sections.");
    for(const auto* name:{"BKHD","DIDX","DATA","HIRC"})if(!indexes.count(name))throw std::runtime_error("This game sound-bank format is not supported yet.");
    if(U32(chunks[indexes["BKHD"]].data,0)!=150)throw std::runtime_error("This game audio version is not supported yet. No sound files were changed.");
    auto& hierarchy=chunks[indexes["HIRC"]].data;
    const unsigned count=U32(hierarchy,0);size_t p=4;Bytes updated;Add(updated,count);
    bool foundEvent=false,foundMetal=kind!=2;size_t changed=0;
    for(unsigned i=0;i<count;++i) {
        if(p+5>hierarchy.size())throw std::runtime_error("Invalid sound-bank hierarchy.");
        const auto type=hierarchy[p];const auto n=U32(hierarchy,p+1);
        if(n<4 || n>hierarchy.size()-p-5)throw std::runtime_error("Invalid sound-bank hierarchy.");
        Bytes object(hierarchy.begin()+p+5,hierarchy.begin()+p+5+n);const auto id=U32(object,0);
        if(id==target.event && type==4)foundEvent=true;
        for(const auto& [sound,media]:target.sources)if(id==sound) {
            if(type!=2 || object.size()<18 || U32(object,4)!=0x00040001 || object[8]!=0 || U32(object,9)!=media)
                throw std::runtime_error("This sound was changed by another mod or game update. Restore the game audio before applying a custom sound.");
            Put(object,4,0x00010001);Put(object,13,(unsigned)wave.size());++changed;
        }
        if(kind==2 && id==123311840 && type==6) {
            Bytes expected;for(unsigned x:{2473969246u,3u,185542233u,772249675u,762272090u})Add(expected,x);
            const auto at=std::search(object.begin(),object.end(),expected.begin(),expected.end());
            if(at==object.end())throw std::runtime_error("The goal-frame audio routing changed. No sound files were changed.");
            const size_t offset=at-object.begin();Put(object,offset+4,1);Put(object,offset+8,762272090);
            object.erase(object.begin()+offset+12,object.begin()+offset+20);foundMetal=true;
        }
        updated.push_back(type);Add(updated,(unsigned)object.size());updated.insert(updated.end(),object.begin(),object.end());p+=5+n;
    }
    if(p!=hierarchy.size() || !foundEvent || !foundMetal || changed!=target.sources.size())throw std::runtime_error("The game sound could not be identified. No sound files were changed.");
    hierarchy=std::move(updated);
    auto& index=chunks[indexes["DIDX"]].data;const auto data=chunks[indexes["DATA"]].data;
    if(index.size()%12)throw std::runtime_error("Invalid audio index.");
    Bytes newData,newIndex;size_t replaced=0;
    for(size_t at=0;at<index.size();at+=12) {
        const auto media=U32(index,at),offset=U32(index,at+4),size=U32(index,at+8);
        if(offset>data.size() || size>data.size()-offset)throw std::runtime_error("Invalid audio index.");
        const bool replace=std::any_of(target.sources.begin(),target.sources.end(),[&](auto pair){return pair.second==media;});
        while(newData.size()%16)newData.push_back(0);
        Add(newIndex,media);Add(newIndex,(unsigned)newData.size());Add(newIndex,replace?(unsigned)wave.size():size);
        if(replace){newData.insert(newData.end(),wave.begin(),wave.end());++replaced;}
        else newData.insert(newData.end(),data.begin()+offset,data.begin()+offset+size);
    }
    if(replaced!=target.sources.size())throw std::runtime_error("The game audio media could not be identified.");
    index=std::move(newIndex);chunks[indexes["DATA"]].data=std::move(newData);return Join(chunks);
}
}
