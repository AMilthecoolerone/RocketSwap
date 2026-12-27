#include "backend/LobbyAppearanceChanged.h"
#include "backend/CustomCars.h"
#include "backend/WheelTrim.h"
#include "backend/Appearance.h"
#include "backend/NativeUnderglow.h"
#include "backend/HelperLaunchError.h"
#include "backend/SkippedFeature.h"
#include "ui/ConsoleLog.h"
#include <windows.h>
#include <fstream>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <nlohmann/json.hpp>
namespace rs::backend { namespace {
using Json = nlohmann::json;
std::filesystem::path Folder() {
    wchar_t local[32768]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA",local,32768))
        throw std::runtime_error("Your settings folder is unavailable.");
    return std::filesystem::path(local)/L"RocketSwapRS/CustomCars";
}
std::wstring Quote(const std::filesystem::path& p) { return L"\""+p.wstring()+L"\""; }
std::pair<bool,std::string> Run(const std::filesystem::path& assets,
    const std::filesystem::path& game, const std::filesystem::path& zip, bool restore, bool wheelTrim=false, bool appearance=false) try {
    const auto folder=appearance?Folder().parent_path()/L"Appearance":wheelTrim?Folder().parent_path()/L"WheelTrim":Folder();
    if (restore && !std::filesystem::exists(folder/L"session.json")) return {true,""};
    const auto helper=assets/L"tools/native-avatar/runtime/RocketSwap.NativeAvatar/RocketSwap.NativeAvatar.exe";
    if (!std::filesystem::is_regular_file(helper)) return {false,"Custom Cars helper is missing. Repair RocketSwap."};
    std::filesystem::create_directories(folder);
    const auto result=folder/(L"result-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L".json");
    std::wstring command=Quote(helper)+(appearance?L" --appearance --state ":wheelTrim?L" --wheel-trim --state ":L" --custom-cars --state ")+Quote(folder)+L" --result "+Quote(result);
    if (restore) command+=L" --restore";
    else if (!zip.empty()) command+=L" --import-car "+Quote(zip);
    else command+=L" --game "+Quote(game)+L" --config "+Quote(folder/L"settings.json")+
        L" --keys "+Quote(assets/L"tools/custom-textures/keys.txt")+L" --parent "+std::to_wstring(GetCurrentProcessId());
#if ROCKETSWAP_LIVE_GAME_BRIDGE
    if(appearance && !restore)command+=L" --live-lobby";
#endif
    STARTUPINFOW startup{sizeof(startup)}; PROCESS_INFORMATION process{};
    startup.dwFlags=STARTF_USESHOWWINDOW; startup.wShowWindow=SW_HIDE;
    if (!CreateProcessW(helper.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,
        helper.parent_path().c_str(),&startup,&process)) return {false,HelperLaunchError(GetLastError())};
    const auto wait=WaitForSingleObject(process.hProcess,180000); DWORD exit=1;
    if (wait==WAIT_OBJECT_0) GetExitCodeProcess(process.hProcess,&exit);
    else { TerminateProcess(process.hProcess,124); WaitForSingleObject(process.hProcess,5000); }
    CloseHandle(process.hThread); CloseHandle(process.hProcess);
    if (wait!=WAIT_OBJECT_0) return {false,"Custom Cars timed out. Your recovery files were kept."};
    Json value; std::ifstream(result)>>value;
    std::error_code ec; std::filesystem::remove(result,ec);
    return {exit==0 && value.value("success",false),value.value("message",std::string("Custom Cars failed."))};
} catch (const std::exception& e) { return {false,e.what()}; }
}
std::vector<CustomCar> LoadCustomCars() {
    std::vector<CustomCar> cars;
    try { Json rows; std::ifstream(Folder()/L"catalog.json")>>rows;
        for (const auto& row:rows) cars.push_back({row.at("id").get<std::string>(),row.at("name").get<std::string>(),row.at("meshPath").get<std::string>(),row.value("bodyId",23)});
    } catch (...) { cars.clear(); }
    return cars;
}
CustomCarSettings LoadCustomCarSettings() {
    CustomCarSettings config;
    try { Json value; std::ifstream(Folder()/L"settings.json")>>value;
        config.enabled=value.value("enabled",false); config.selected=value.value("selected",std::string{});
    } catch (...) {}
    return config;
}
bool SaveCustomCarSettings(const CustomCarSettings& config,std::string& error) try {
    if (config.enabled) {
        const auto cars=LoadCustomCars(); bool found=false;
        for (const auto& car:cars) found|=car.id==config.selected;
        if (!found) { error="Choose an imported car first."; return false; }
    }
    std::filesystem::create_directories(Folder());
    const auto path=Folder()/L"settings.json"; const auto temp=Folder()/L"settings.tmp";
    std::ofstream out(temp,std::ios::binary|std::ios::trunc);
    out<<Json{{"version",1},{"enabled",config.enabled},{"selected",config.selected}}.dump(2); out.close();
    if (!out || !MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) {
        error="Custom car settings could not be saved.";return false;
    }
    return true;
} catch (...) { error="Custom car settings could not be saved."; return false; }
std::pair<bool,std::string> ImportCustomCar(const std::filesystem::path& zip,const std::filesystem::path& assets) { return Run(assets,{},zip,false); }
std::pair<bool,std::string> PrepareCustomCars(const std::filesystem::path& game,const std::filesystem::path& assets) {
    if (!LoadCustomCarSettings().enabled) return {true,""};
#if !ROCKETSWAP_LIVE_GAME_BRIDGE
    const auto glow=LoadNativeUnderglow();
    if (glow.camberEnabled && glow.camberDegrees>0 && (glow.camberAllCars || glow.camberBody=="Body_Octane_SF.upk"))
        return {false,"Turn off Octane wheel camber before using a custom car model."};
#endif
    return Run(assets,game,{},false);
}
std::pair<bool,std::string> RestoreCustomCars(const std::filesystem::path& assets) { return Run(assets,{},{},true); }
WheelTrimSettings LoadWheelTrim() {
    WheelTrimSettings result;
    try {Json j;std::ifstream(Folder().parent_path()/L"WheelTrim/settings.json")>>j;
        result.enabled=j.value("enabled",false);result.rainbow=j.value("mode",std::string("solid"))=="rainbow";
        result.color=j.value("color",std::string("A277FF"));result.period=j.value("period",6.f);
        if(!std::isfinite(result.period))result.period=6.f;
        result.period=std::clamp(result.period,1.f,30.f);
    }catch(...){}return result;
}
bool SaveWheelTrim(const WheelTrimSettings& settings,std::string& error) try {
    if(settings.color.size()!=6||!std::all_of(settings.color.begin(),settings.color.end(),[](unsigned char c){return std::isxdigit(c)!=0;})) {
        error="Enter a six-digit rim color.";return false;
    }
    if(!std::isfinite(settings.period)||settings.period<1.f||settings.period>30.f){error="Choose a cycle between 1 and 30 seconds.";return false;}
    const auto folder=Folder().parent_path()/L"WheelTrim";std::filesystem::create_directories(folder);
    const auto temp=folder/L"settings.tmp";const auto path=folder/L"settings.json";
    std::ofstream out(temp,std::ios::binary|std::ios::trunc);
    out<<Json{{"version",1},{"enabled",settings.enabled},{"mode",settings.rainbow?"rainbow":"solid"},
              {"color",settings.color},{"period",settings.period}}.dump(2);out.close();
    if(!out||!MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){
        error="Wheel Trim settings could not be saved.";return false;
    }NotifyLobbyAppearanceChanged();return true;
}catch(...){error="Wheel Trim settings could not be saved.";return false;}
std::pair<bool,std::string> PrepareWheelTrim(const std::filesystem::path& game,const std::filesystem::path& assets) {
    const auto trim=LoadWheelTrim();
    if(!trim.enabled)return {true,""};
#if ROCKETSWAP_LIVE_GAME_BRIDGE
    return {true,""};
#endif
    return Run(assets,game,{},false,true);
}
std::pair<bool,std::string> RestoreWheelTrim(const std::filesystem::path& assets){return Run(assets,{},{},true,true);}
AppearanceSettings LoadAppearance(){
    AppearanceSettings settings;
    try{Json j;std::ifstream(Folder().parent_path()/L"Appearance/settings.json")>>j;
        settings.creditsEnabled=j.value("creditsEnabled",false);settings.creditsAmount=std::clamp(j.value("creditsAmount",0),0,2000000000);
        settings.tournamentCreditsEnabled=j.value("tournamentCreditsEnabled",false);settings.tournamentCreditsAmount=std::clamp(j.value("tournamentCreditsAmount",0),0,2000000000);
        settings.fakeCreditsDisclaimerAccepted=j.value("fakeCreditsDisclaimerAccepted",false);
        settings.fakeWalletRevision=j.value("fakeWalletRevision",0LL);
        settings.headlightsEnabled=j.value("headlightsEnabled",false);
        settings.headlightsColor=j.value("headlightsColor",std::string("5599FF"));
        settings.flipResetEnabled=j.value("flipResetEnabled",false);
        settings.flipResetColor=j.value("flipResetColor",std::string("C7CAFF"));
        settings.hideDemoSmoke=j.value("hideDemoSmoke",false);
        settings.hideDemoBoomText=j.value("hideDemoBoomText",false);
        settings.carTrimEnabled=j.value("carTrimEnabled",false);
        settings.carTrimRainbow=j.value("carTrimRainbow",false);
        settings.carTrimColor=j.value("carTrimColor",std::string("A277FF"));
        settings.carTrimPeriod=std::clamp(j.value("carTrimPeriod",6.f),1.f,30.f);
        settings.boostColorEnabled=j.value("boostColorEnabled",false);
        settings.boostColorRainbow=j.value("boostColorRainbow",false);
        settings.boostColor=j.value("boostColor",std::string("A277FF"));
        settings.boostColorPeriod=std::clamp(j.value("boostColorPeriod",4.f),1.f,30.f);
    }catch(...){}return settings;
}
bool SaveAppearance(const AppearanceSettings& settings,std::string& error)try{
    if(settings.creditsAmount<0||settings.creditsAmount>2000000000){error="Invalid cosmetic credit amount.";return false;}
    if(settings.tournamentCreditsAmount<0||settings.tournamentCreditsAmount>2000000000){error="Invalid cosmetic tournament credit amount.";return false;}
    for(const auto* color:{&settings.headlightsColor,&settings.flipResetColor,&settings.carTrimColor,&settings.boostColor})
        if(color->size()!=6||!std::all_of(color->begin(),color->end(),[](unsigned char c){return std::isxdigit(c)!=0;})){error="Choose a valid color.";return false;}
    const auto folder=Folder().parent_path()/L"Appearance";std::filesystem::create_directories(folder);
    const auto temp=folder/L"settings.tmp";const auto path=folder/L"settings.json";
    std::ofstream out(temp);out<<Json{{"creditsEnabled",settings.creditsEnabled},{"creditsAmount",settings.creditsAmount},{"tournamentCreditsEnabled",settings.tournamentCreditsEnabled},{"tournamentCreditsAmount",settings.tournamentCreditsAmount},{"fakeCreditsDisclaimerAccepted",settings.fakeCreditsDisclaimerAccepted},{"fakeWalletRevision",settings.fakeWalletRevision},{"headlightsEnabled",settings.headlightsEnabled},{"headlightsColor",settings.headlightsColor},{"flipResetEnabled",settings.flipResetEnabled},{"flipResetColor",settings.flipResetColor},{"hideDemoSmoke",settings.hideDemoSmoke},{"hideDemoBoomText",settings.hideDemoBoomText},{"carTrimEnabled",settings.carTrimEnabled},{"carTrimRainbow",settings.carTrimRainbow},{"carTrimColor",settings.carTrimColor},{"carTrimPeriod",std::clamp(settings.carTrimPeriod,1.f,30.f)},{"boostColorEnabled",settings.boostColorEnabled},{"boostColorRainbow",settings.boostColorRainbow},{"boostColor",settings.boostColor},{"boostColorPeriod",std::clamp(settings.boostColorPeriod,1.f,30.f)}}.dump(2);out.close();
    if(!out||!MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){error="Appearance settings could not be saved.";return false;}NotifyLobbyAppearanceChanged();return true;
}catch(...){error="Appearance settings could not be saved.";return false;}
void ResetFakeWalletBalance(){
    std::error_code ec;
    const auto path=Folder().parent_path()/L"Appearance"/L"fake-wallet-balance.json";
    std::filesystem::remove(path,ec);
}
std::pair<bool,std::string> PrepareAppearance(const std::filesystem::path& game,const std::filesystem::path& assets){
    const auto s=LoadAppearance();
    const bool fakeCreditsActive=s.fakeCreditsDisclaimerAccepted&&(s.creditsEnabled||s.tournamentCreditsEnabled);
#if ROCKETSWAP_LIVE_GAME_BRIDGE
    if(!fakeCreditsActive)return {true,""};
#else
    if(!s.headlightsEnabled&&!fakeCreditsActive)return {true,""};
#endif
    auto result=Run(assets,game,{},false,false,true);
    // Credits are cosmetic: say they were left out and let the launch continue.
    if(const auto skipped=ReadSkippedFeature(result.second);result.first&&skipped)
        rs::ui::LogWarningDetailed("Credits",skipped->message,skipped->detail);
    return result;
}
std::pair<bool,std::string> RestoreAppearance(const std::filesystem::path& assets){return Run(assets,{},{},true,false,true);}

}
