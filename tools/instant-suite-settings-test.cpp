#include "backend/InstantSuite.h"
#include <windows.h>
#include <filesystem>
#include <chrono>
#include <iostream>
#include <limits>
#include <stdexcept>
int main() {
    namespace fs=std::filesystem;
    const auto root=fs::temp_directory_path()/(L"rs-instant-settings-"+std::to_wstring(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root);
    wchar_t previous[32768]{};GetEnvironmentVariableW(L"LOCALAPPDATA",previous,32768);
    struct Cleanup {fs::path root;std::wstring previous;~Cleanup(){SetEnvironmentVariableW(L"LOCALAPPDATA",previous.empty()?nullptr:previous.c_str());std::error_code ec;fs::remove_all(root,ec);}} cleanup{root,previous};
    SetEnvironmentVariableW(L"LOCALAPPDATA",root.c_str());
    auto check=[](bool result){if(!result)throw std::runtime_error("Instant Suite settings contract failed");};
    auto settings=rs::backend::LoadInstantSuite();
    check(!settings.enabled && settings.queue && !settings.casual && !settings.privateMatches && settings.delay==1.f);
    std::string error;
    settings.enabled=true;settings.queue=false;settings.action="menu";settings.map="Park_P";settings.delay=3.f;
    check(rs::backend::SaveInstantSuite(settings,error));
    auto loaded=rs::backend::LoadInstantSuite();
    check(loaded.enabled && !loaded.queue && loaded.action=="menu" && loaded.map=="current" && loaded.delay==3.f);
    settings.delay=std::numeric_limits<float>::quiet_NaN();check(!rs::backend::SaveInstantSuite(settings,error));
    check(rs::backend::LoadInstantSuite().delay==3.f);
    settings.delay=99.f;check(rs::backend::SaveInstantSuite(settings,error));check(rs::backend::LoadInstantSuite().delay==30.f);
    settings.map="../../unsafe";check(!rs::backend::SaveInstantSuite(settings,error));
    settings.map="current";settings.action="unknown";check(!rs::backend::SaveInstantSuite(settings,error));
    settings.action="freeplay";settings.enabled=false;check(rs::backend::SaveInstantSuite(settings,error));
    check(!rs::backend::LoadInstantSuite().enabled && rs::backend::LoadInstantSuite().delay==30.f);
    std::cout<<"PASS Instant Suite defaults, persistence, off retention, bounds and rejected invalid input\n";
}
