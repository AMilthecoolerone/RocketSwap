#include "backend/WorkshopArchive.h"
#include "backend/LaunchPreparation.h"
#include "backend/PreparedIntroCache.h"
#include "ui/ConsoleLog.h"
#include "ui/PublicError.h"
#include <cassert>
#include <chrono>
#include <iostream>
#include <thread>
#include <windows.h>
int main() {
    namespace fs=std::filesystem;
    const auto root=fs::current_path()/"build"/("workshop-tests-"+std::to_string(GetCurrentProcessId()));
    assert(fs::create_directory(root));
    std::string package(64,'\0'); package[0]=char(0xc1);package[1]=char(0x83);package[2]=char(0x2a);package[3]=char(0x9e);
    auto zip=[&](const char* filename,std::vector<std::string> names) {
        auto p=root/filename; mz_zip_archive z{};
        assert(mz_zip_writer_init_file(&z,p.string().c_str(),0));
        for(auto& n:names) assert(mz_zip_writer_add_mem(&z,n.c_str(),package.data(),package.size(),0));
        assert(mz_zip_writer_finalize_archive(&z));mz_zip_writer_end(&z);return p;
    };
    fs::path map;std::vector<fs::path> deps;std::string error;int sequence=0;
    auto unpack=[&](fs::path p,bool dependencies=false) {return rs::backend::workshop::UnpackWorkshop(p,root/std::to_string(++sequence),map,deps,error,dependencies);};
    assert(unpack(zip("valid.zip",{"nested/map.udk","nested/support.upk"}))); assert(deps.size()==1);
    assert(!unpack(zip("escape.zip",{"../map.udk"})));
    assert(!unpack(zip("duplicate.zip",{"map.udk","MAP.udk"})));
    assert(!unpack(zip("ambiguous.zip",{"first.udk","second.udk"})));
    assert(unpack(zip("textures.zip",{"shared.upk"}),true));
    {std::ofstream f(root/"raw.udk",std::ios::binary);f.write(package.data(),package.size());}
    assert(unpack(root/"raw.udk"));assert(!unpack(root/"raw.udk",true));
    bool owned=true;fs::create_directory(root/"existing");
    assert(!rs::backend::workshop::UnpackWorkshop(root/"raw.udk",root/"existing",map,deps,error,false,&owned));assert(!owned);
    {std::ofstream f(root/"bad.udk");f<<"not a map";}assert(!unpack(root/"bad.udk"));
    std::promise<void> entered;auto started=entered.get_future();bool launched=false;int rollbacks=0;
    auto result=rs::backend::PrepareLaunch([&]{entered.set_value();return std::string{};},[&]{assert(started.wait_for(std::chrono::seconds(2))==std::future_status::ready);return std::pair{true,std::string{}};},[&]{launched=true;return std::pair{true,std::string{}};},[&]{++rollbacks;});
    assert(result.first&&launched&&rollbacks==0);
    launched=false;
    result=rs::backend::PrepareLaunch([]{return std::string{};},[]{return std::pair{false,std::string("failed")};},[&]{launched=true;return std::pair{true,std::string{}};},[&]{++rollbacks;});
    assert(!result.first&&!launched&&result.second=="failed"&&rollbacks==1);
    launched=false;
    result=rs::backend::PrepareLaunch([]()->std::string{throw 1;},[]{return std::pair{true,std::string{}};},[&]{launched=true;return std::pair{true,std::string{}};},[&]{++rollbacks;});
    assert(!result.first&&!launched&&rollbacks==2);
    fs::create_directory(root/"modded");std::string key(128,'a'),hash(64,'b');
    {std::ofstream(root/"prepared-key.txt")<<key;std::ofstream(root/"modded"/"intro_logo_manifest.json")<<nlohmann::json{{"files",nlohmann::json::array({{{"name","intro.upk"},{"inputSha256",hash},{"outputSha256",hash}}})}};}
    auto getHash=[&](const fs::path&){return hash;};
    assert(rs::backend::PreparedIntroMatches(root,root/"modded",root,key,getHash));
    assert(!rs::backend::PreparedIntroMatches(root,root/"modded",root,std::string(128,'c'),getHash));
    assert(!rs::backend::PreparedIntroMatches(root,root/"modded",root,key,[](const fs::path&){return std::string{};}));
    constexpr char season24[] = "TG9nb0ltYWdlcy9TMjQvcmxfc2Vhc29uLWxvZ29fMjRfRU5fMS5wbmc=";
    constexpr char unrelated[] = "aWNvbi5wbmc=";
    assert(rs::backend::DecodeIntroCacheName(season24) == "LogoImages/S24/rl_season-logo_24_EN_1.png");
    assert(rs::backend::IsIntroLogoCacheName(rs::backend::DecodeIntroCacheName(season24)));
    assert(rs::backend::IsIntroLogoCacheName("EventScreen_Logo.png"));
    assert(!rs::backend::IsIntroLogoCacheName("LogoImages/S24/thumbnail.jpg"));
    { std::ofstream(root/season24)<<"new season"; }
    assert(!rs::backend::PreparedIntroMatches(root,root/"modded",root,key,getHash));
    { std::ofstream(root/"modded"/"intro_logo_manifest.json") << nlohmann::json{{"files",nlohmann::json::array(
        {{{"name","intro.upk"},{"inputSha256",hash},{"outputSha256",hash}},
         {{"name",season24},{"inputSha256",hash},{"outputSha256",hash}}})}}; }
    assert(rs::backend::PreparedIntroMatches(root,root/"modded",root,key,getHash));
    { std::ofstream(root/unrelated)<<"not a logo"; }
    assert(rs::backend::PreparedIntroMatches(root,root/"modded",root,key,getHash));
    assert(rs::ui::PublicError("Close Rocket League before continuing.")=="Close Rocket League before continuing.");
    assert(rs::ui::PublicError("Failure C:\\secret\\method.cpp").find("secret")==std::string::npos);
    assert(rs::ui::PublicError("Failure C:\\secret\\method.cpp").find("Repair")==std::string::npos);
    assert(rs::ui::PublicError("Failed\n   at Internal.Method()").find("Internal")==std::string::npos);
    std::vector<std::thread> writers;for(int n=0;n<4;++n)writers.emplace_back([n]{for(int i=0;i<100;++i){rs::ui::LogError("Test",std::to_string(n)+" failure");auto snapshot=rs::ui::ConsoleEntries();}});
    for(auto& t:writers)t.join();assert(!rs::ui::ConsoleEntries().empty());
    std::cout<<"Workshop, launch rollback/concurrency, intro cache, and console safety tests passed.\n";
}
