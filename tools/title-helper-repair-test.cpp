#include "backend/LaunchSupport.h"
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <miniz.h>
namespace fs=std::filesystem;
#ifndef ROCKETSWAP_VERSION
#define ROCKETSWAP_VERSION ""
#endif
#ifndef ROCKETSWAP_PRIVATE_BUILD_ID
#define ROCKETSWAP_PRIVATE_BUILD_ID ""
#endif
// Repair refuses an archive built for another release (see RepairArchive.h).
const std::string kRelease=std::string("{\"schema\":1,\"version\":\"")+ROCKETSWAP_VERSION+"\",\"buildId\":\""+ROCKETSWAP_PRIVATE_BUILD_ID+"\"}";
void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
std::string read(const fs::path& p){std::ifstream in(p,std::ios::binary);return {std::istreambuf_iterator<char>(in),{}};}
void write(const fs::path& p,const char* text){fs::create_directories(p.parent_path());std::ofstream out(p,std::ios::binary);out<<text;}
int main(){try{
    wchar_t module[32768]{};GetModuleFileNameW(nullptr,module,32768);const auto root=fs::path(module).parent_path();
    check(root.filename()==L"title-repair-fixture","This test must run in its dedicated title-repair-fixture folder.");
    const auto data=root/L"state";SetEnvironmentVariableW(L"LOCALAPPDATA",data.c_str());
    const auto zipPath=root/L"assets/repair/helpers.zip";fs::create_directories(zipPath.parent_path());
    mz_zip_archive zip{};check(mz_zip_writer_init_file(&zip,zipPath.string().c_str(),0)!=0,"Could not create fixture archive.");
    for(const char* name:{"title-proxy/broken.dat","title-proxy/intact.dat","rank/unrelated.dat"})
        check(mz_zip_writer_add_mem(&zip,name,"expected",8,MZ_DEFAULT_COMPRESSION)!=0,"Could not add fixture.");
    check(mz_zip_writer_add_mem(&zip,"repair-release.json",kRelease.data(),kRelease.size(),MZ_DEFAULT_COMPRESSION)!=0,"Could not add release file.");
    check(mz_zip_writer_finalize_archive(&zip)!=0,"Could not finalize fixture.");mz_zip_writer_end(&zip);
    write(root/L"assets/tools/title-proxy/broken.dat","damaged");
    write(root/L"assets/tools/title-proxy/intact.dat","expected");
    write(root/L"assets/tools/rank/unrelated.dat","keep unrelated");
    write(data/L"RocketSwapRS/game-path.txt","invalid-game-path-kept");
    auto result=rs::backend::RepairTitleRuntimeFiles();
    check(result.first && result.second.starts_with("1 helper file restored"),"Targeted repair did not restore precisely one damaged file.");
    check(read(root/L"assets/tools/title-proxy/broken.dat")=="expected","Damaged title file not restored.");
    check(read(root/L"assets/tools/rank/unrelated.dat")=="keep unrelated","Unrelated helper was changed.");
    check(read(data/L"RocketSwapRS/game-path.txt")=="invalid-game-path-kept","Targeted repair changed the game path.");
    result=rs::backend::RepairTitleRuntimeFiles();
    check(result.first && result.second.starts_with("All helper files passed verification"),"Second repair was not idempotent.");
    const auto broken=root/L"assets/tools/title-proxy/broken.dat";
    const auto pending=root/L"assets/repair/pending-repair.txt";
    write(broken,"damaged");
    HANDLE blocker=CreateFileW(broken.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    check(blocker!=INVALID_HANDLE_VALUE,"Could not lock the helper fixture.");
    std::thread unlock([blocker]{Sleep(200);CloseHandle(blocker);});
    result=rs::backend::RepairTitleRuntimeFiles();
    unlock.join();
    check(result.first && read(broken)=="expected","Temporary Windows lock did not recover during Repair.");
    check(!fs::exists(pending),"Temporary lock queued unnecessary deferred repair.");
    write(broken,"damaged");
    blocker=CreateFileW(broken.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    check(blocker!=INVALID_HANDLE_VALUE,"Could not lock the helper for deferred repair.");
    result=rs::backend::RepairTitleRuntimeFiles();
    CloseHandle(blocker);
    check(!result.first && result.second.find("helper=title-proxy/broken.dat")!=std::string::npos &&
          result.second.find("win32=")!=std::string::npos,"Persistent lock did not retain actionable evidence.");
    check(read(broken)=="damaged" && read(pending)=="titles","Deferred repair touched the locked helper or lost its request.");
    result=rs::backend::ResumePendingHelperRepair();
    check(result.first && read(broken)=="expected" && !fs::exists(pending),"Deferred repair did not resume before helper loading.");
    check(read(root/L"assets/tools/rank/unrelated.dat")=="keep unrelated","Deferred title repair widened its scope.");
    write(zipPath,"bad archive");result=rs::backend::RepairTitleRuntimeFiles();
    check(!result.first,"Damaged recovery archive was accepted.");
    std::cout<<"PASS: targeted and deferred repair, real Windows lock retry, unrelated helper/game path preserved, idempotent verification and damaged archive refusal.\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
