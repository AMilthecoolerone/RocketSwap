// Uses disposable copies of installed banks, never edits the game installation.
#include "backend/CustomSounds.cpp"
#include <iostream>
#include "test-fixtures/CustomSoundBankV1.h"
using namespace rs::backend::sounds;
void Require(bool ok,const char* message) { if(!ok)throw std::runtime_error(message); }
std::map<unsigned,Bytes> Media(const Bytes& bank) {
    auto chunks=Chunks(bank);Bytes index,data;
    for(auto& c:chunks){if(c.tag=="DIDX")index=c.data;if(c.tag=="DATA")data=c.data;}
    std::map<unsigned,Bytes> result;
    for(size_t p=0;p<index.size();p+=12){const auto at=U32(index,p+4),size=U32(index,p+8);result[U32(index,p)]=Bytes(data.begin()+at,data.begin()+at+size);}
    return result;
}
std::map<unsigned,Bytes> Objects(const Bytes& bank) {
    Bytes h;for(auto& c:Chunks(bank))if(c.tag=="HIRC")h=c.data;
    std::map<unsigned,Bytes> result;
    for(size_t p=4;p<h.size();){auto n=U32(h,p+1);result[U32(h,p+5)]=Bytes(h.begin()+p,h.begin()+p+5+n);p+=5+n;}return result;
}
int main() {
 try {
    std::array<Bytes,3> originals;
    const fs::path realInstall=L"C:/Program Files/Epic Games/rocketleague";
    for(int kind=0;kind<3;++kind) {
        const auto state=State(StatePath(realInstall,kind));
        originals[kind]=Read(realInstall/L"TAGame"/L"CookedPCConsole"/SoundTarget(kind).bank);
        const auto original=state.value("original","");
        if(!original.empty() && Hash(originals[kind])!=original) {
            Require(Hash(originals[kind])==state.value("applied","") || Hash(originals[kind])==state.value("previous",""),"Installed bank matches its recovery record");
            originals[kind]=Read(StateFolder(realInstall)/(original+".bnk"));
            Require(Hash(originals[kind])==original,"Original test bank backup verified");
        }
    }
    const auto root=fs::absolute("build/custom-sounds-tests");fs::create_directories(root);
    SetEnvironmentVariableW(L"LOCALAPPDATA",(root/L"settings").c_str());
    Require(!Running(),"Close Rocket League to run disposable-bank tests.");
    Config blank;Require(Save(blank).first,"Clear test settings");
    auto imported=Import(1,"build/audio-research/test-tone.mp3");Require(imported.first,imported.second.c_str());
    auto config=Load();Require(config[0].file.empty() && !config[1].file.empty(),"Import goal without reset configured");
    Require(config[1].duration>3.9f && config[1].duration<4.2f,"Real MP3 decoded duration");
    auto clip=config[1];clip.start=.25f;clip.end=1.25f;clip.volume=.5f;config[1]=clip;
    Require(Save(config).first && Load()[1].start==.25f,"Trim persistence");
    auto audio=Trim(clip);Require(audio.data.size()==audio.rate*audio.channels*2,"Exactly one second of frame-aligned PCM");
    Clip shortest=clip;shortest.start=shortest.duration-.05f;shortest.end=shortest.duration;Require(!Trim(shortest).data.empty(),"Shortest segment at track end");
    auto wem=Wave(audio,true);Write(root/L"selected.wem",wem);Write(root/L"preview.wav",Wave(audio));
    Require(U32(wem,16)==24 && wem[20]==0xfe && wem[21]==0xff,"Wwise PCM extended format");
    Clip invalid=clip;invalid.end=invalid.start+31;bool rejected=false;try{Trim(invalid);}catch(...){rejected=true;}Require(rejected,"Overlong trim rejected");
    const auto install=root/L"game",cooked=install/L"TAGame"/L"CookedPCConsole";fs::create_directories(cooked);
    for(int kind=0;kind<3;++kind) {
        std::cout<<"Testing "<<kind<<"\n";const auto& target=SoundTarget(kind);const auto original=originals[kind];
        Write(cooked/target.bank,original);Write(StatePath(install,kind),Bytes{'{','}'});
        if(kind==2) {
            Require(Apply(install,2,{},true).first,"Reset event playback");
            for(bool latest:{false,true}) {
                const auto old=latest?PatchBank(original,2,wem):rs::backend::legacy_sounds::PatchBank(original,2,wem);
                const auto base=Hash(original),hash=Hash(old);
                Write(StateFolder(install)/(base+".bnk"),original);Write(cooked/target.bank,old);
                const auto record=Json({{"original",base},{"applied",hash},{"previous",base}}).dump();Write(StatePath(install,2),Bytes(record.begin(),record.end()));
                auto enabled=Apply(install,2,clip);Require(enabled.first,enabled.second.c_str());
                Require(Read(cooked/target.bank)==original && IsApplied(install,2),"Both old patches restored before API playback");
                Require(AppliedCrossbar().data==audio.data,"Applied playback uses exact trim and volume, including after reload");
                Require(CrossbarHit("hit-1"),"Real PCM output accepts hit");
                Require(!CrossbarHit("hit-1") && !CrossbarHit("hit-2"),"Duplicate packets and immediate bursts suppressed");
                Sleep(220);Require(CrossbarHit("hit-2"),"Next real bounce plays");
                Require(Apply(install,2,{},true).first && !IsApplied(install,2) && !CrossbarHit("disabled"),"Disabled clip cannot play");
            }
            // Recovery must refuse unrecognized game bytes even when switching to event playback.
            const auto old=PatchBank(original,2,wem);const auto base=Hash(original),hash=Hash(old);
            const auto record=Json({{"original",base},{"applied",hash}}).dump();Write(StatePath(install,2),Bytes(record.begin(),record.end()));
            auto foreign=old;foreign[20]^=1;Write(cooked/target.bank,foreign);
            Require(!Apply(install,2,clip).first && Read(cooked/target.bank)==foreign,"Migration preserves foreign files");
            Write(cooked/target.bank,old);Require(Apply(install,2,{},true).first && Read(cooked/target.bank)==original,"Migration retry restores exactly");
            continue;
        }
        auto patched=PatchBank(original,kind,wem);const auto before=Media(original),after=Media(patched);
        Require(before.size()+(kind==2?1:0)==after.size(),"Media count preserved");
        for(const auto& [id,bytes]:before){bool selected=false;for(auto pair:target.sources)if(kind!=2 && pair.second==id)selected=true;Require(after.at(id)==(selected?wem:bytes),"Only target audio media changed");}
        auto oldObjects=Objects(original),newObjects=Objects(patched);
        for(const auto& [id,bytes]:oldObjects){bool selected=kind==2 && id==123311840;for(auto pair:target.sources)if(kind!=2 && pair.first==id)selected=true;if(!selected)Require(newObjects.at(id)==bytes,"Unrelated hierarchy preserved");}
        if(kind==2) {
            Require(after.at(CrossbarMediaID)==wem,"Private crossbar clip appended");
            const auto& node=newObjects.at(CrossbarSoundID);Require(U32(node,5+26)==123311840 && U32(node,5+9)==CrossbarMediaID,"Private crossbar parent and media");
            for(unsigned material:{1552184422u,118788987u}){Bytes route;Add(route,material);Add(route,1);Add(route,CrossbarSoundID);const auto& parent=newObjects.at(123311840);Require(std::search(parent.begin(),parent.end(),route.begin(),route.end())!=parent.end(),"Actual goal-frame material reaches custom sound");}
        }
        if(kind>0) {
            auto legacy=rs::backend::legacy_sounds::PatchBank(original,kind,wem);const auto originalHash=Hash(original),legacyHash=Hash(legacy);
            Write(StateFolder(install)/(originalHash+".bnk"),original);Write(cooked/target.bank,legacy);
            const auto record=Json({{"original",originalHash},{"applied",legacyHash},{"previous",originalHash}}).dump();Write(StatePath(install,kind),Bytes(record.begin(),record.end()));
            auto migrated=Apply(install,kind,clip);Require(migrated.first && Read(cooked/target.bank)==patched,"Earlier camera/metal patches replaced safely");
        }
        auto result=Apply(install,kind,clip);Require(result.first,result.second.c_str());Require(Read(cooked/target.bank)==patched && IsApplied(install,kind),"Atomic apply and status");
        result=Apply(install,kind,clip);Require(result.first && Read(cooked/target.bank)==patched,"Reapply uses original baseline");
        result=Apply(install,kind,{},true);Require(result.first && Read(cooked/target.bank)==original && !IsApplied(install,kind),"Exact original restore");
        result=Apply(install,kind,clip);Require(result.first,"Reapply after restore");
        Write(cooked/target.bank,original);result=Apply(install,kind,clip);Require(result.first,"Game verification recovery");
        Write(root/target.bank,Read(cooked/target.bank));
        auto pending=State(StatePath(install,kind));pending["previous"]=pending["applied"];pending["applied"]=std::string(64,'0');const auto journal=pending.dump();Write(StatePath(install,kind),Bytes(journal.begin(),journal.end()));
        Require(IsApplied(install,kind),"Pending replacement remains restorable");
        result=Apply(install,kind,clip);Require(result.first,"Recovery from interrupted apply");
        auto foreign=Read(cooked/target.bank);foreign[20]^=1;Write(cooked/target.bank,foreign);
        result=Apply(install,kind,{},true);Require(!result.first && Read(cooked/target.bank)==foreign,"Foreign file not overwritten by restore");
        result=Apply(install,kind,clip);Require(!result.first && Read(cooked/target.bank)==foreign,"Foreign modified bank rejected");
        Write(cooked/target.bank,original);
    }
    for(int kind=0;kind<3;++kind) {
        const auto source=fs::absolute("build/audio-research/test-tone.mp3");const auto sourceHash=Hash(Read(source));
        Require(Import(kind,source).first,"Import for removal");
        const auto selected=Load()[kind];const auto cache=ClipPath(selected);
        Require(Apply(install,kind,selected).first,"Apply before removal");
        Require(Remove(install,kind).first,"Remove applied clip");
        Require(Load()[kind].file.empty() && !fs::exists(cache) && !IsApplied(install,kind),"Removal clears selection, cached clip and active replacement");
        Require(Read(cooked/SoundTarget(kind).bank)==originals[kind],"Removal restores original bank");
        Require(Hash(Read(source))==sourceHash,"User source MP3 remains untouched");
    }
    std::cout<<"PASS: MP3 decoding, trimming, bank restore, crossbar playback and MP3 removal for all three sounds.\n";
    return 0;
 } catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}
}
