#include "backend/CarPreset.h"
#include "backend/CarPresetCode.h"
#include "backend/CarColors.h"
#include "backend/SaveProfiles.h"
#include "backend/SaveHelperVersion.h"
#include <windows.h>
#include <fstream>
#include <thread>
#include <atomic>

namespace rs::backend {
namespace {
std::filesystem::path StatePath() {wchar_t path[32768]{};if(!GetEnvironmentVariableW(L"LOCALAPPDATA",path,32768))return {};return std::filesystem::path(path)/L"RocketSwapRS";}
std::wstring Quote(const std::filesystem::path& path){return L"\""+path.wstring()+L"\"";}
std::pair<nlohmann::json,std::string> RunPreset(const nlohmann::json& preset,const std::string& root,const std::filesystem::path& assets,bool capture,
    const nlohmann::json& options=nlohmann::json::object(),bool listing=false) {
    try {
        CarPaletteSnapshot palette;
        if(!listing){palette=ReadCarColors(root,assets);if(!palette.success)return {{},palette.error};}
        const auto folder=StatePath();if(folder.empty())return {{},"Local preset storage is unavailable."};
        std::filesystem::create_directories(folder);
        static std::atomic_uint64_t requestNumber{0};
        const auto request=folder/(L"car-preset-request-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(requestNumber.fetch_add(1))+L".json");
        const auto catalogPath=(assets/L"catalog/items.tsv").u8string();
        nlohmann::json payload{{"palettes",palette.palettes},{"catalog",std::string(reinterpret_cast<const char*>(catalogPath.data()),catalogPath.size())}};
        payload.update(options);
        if(!capture)payload["preset"]=preset;
        {std::ofstream out(request,std::ios::binary|std::ios::trunc);out<<payload.dump();if(!out)return {{},"Could not write the preset request."};}
        struct RemoveRequest{std::filesystem::path path;~RemoveRequest(){std::error_code ec;std::filesystem::remove(path,ec);}} cleanup{request};
        const auto tool=assets/L"tools/save-data/RocketSwap.SaveDataBridge.exe";
        // Applying writes the save; refuse a helper from another release (RS-S05).
        if(!listing&&!capture)if(const auto block=SaveHelperVersionBlock(tool))return {{},*block};
        std::wstring command=Quote(tool)+(listing?L" --list-car-presets ":capture?L" --capture-car-preset ":L" --apply-car-preset ")+Quote(request)+SaveProfileArguments();
        SECURITY_ATTRIBUTES security{sizeof(security),nullptr,TRUE};HANDLE reader=nullptr,writer=nullptr;
        if(!CreatePipe(&reader,&writer,&security,0))return {{},"Could not start preset processing."};
        SetHandleInformation(reader,HANDLE_FLAG_INHERIT,0);
        STARTUPINFOW startup{sizeof(startup)};startup.dwFlags=STARTF_USESTDHANDLES|STARTF_USESHOWWINDOW;startup.wShowWindow=SW_HIDE;startup.hStdOutput=writer;startup.hStdError=writer;
        PROCESS_INFORMATION process{};
        if(!CreateProcessW(tool.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,tool.parent_path().c_str(),&startup,&process)){CloseHandle(reader);CloseHandle(writer);return {{},"The preset helper could not start."};}
        CloseHandle(writer);std::string output;std::thread captureOutput([&]{char bytes[4096];DWORD size;while(ReadFile(reader,bytes,sizeof(bytes),&size,nullptr)&&size)if(output.size()<1024*1024)output.append(bytes,size);});
        const auto waited=WaitForSingleObject(process.hProcess,120000);if(waited!=WAIT_OBJECT_0){TerminateProcess(process.hProcess,1);WaitForSingleObject(process.hProcess,5000);}
        captureOutput.join();CloseHandle(reader);CloseHandle(process.hThread);DWORD exit=1;GetExitCodeProcess(process.hProcess,&exit);CloseHandle(process.hProcess);
        if(waited!=WAIT_OBJECT_0)return {{},"Preset processing timed out. Your recovery backups were kept."};
        const auto result=nlohmann::json::parse(output);
        if(exit!=0||!result.value("success",false)){
            auto error=result.value("message",std::string("The car preset could not be applied."));
            if(result.contains("technicalReason") && result["technicalReason"].is_string())error+="\nTechnical cause:\n"+result["technicalReason"].get<std::string>();
            return {{},error};
        }
        return {result,{}};
    }catch(const std::exception& error){return {{},error.what()};}
}
}
std::pair<nlohmann::json,std::string> CaptureCarPreset(const std::string& root,const std::filesystem::path& assets,int slot){try{auto result=RunPreset({},root,assets,true,{{"targetSlot",slot}});if(result.second.empty())return {result.first.at("preset"),{}};return result;}catch(const std::exception& error){return {{},error.what()};}}
std::pair<nlohmann::json,std::string> ListGameCarPresets(const std::filesystem::path& assets){return RunPreset({},"",assets,true,nlohmann::json::object(),true);}
std::pair<nlohmann::json,std::string> ImportGameCarPreset(const nlohmann::json& preset,int slot,const std::string& revision,bool confirmed,const std::string& root,const std::filesystem::path& assets){ValidateCarPreset(preset);return RunPreset(preset,root,assets,false,{{"targetSlot",slot},{"expectedRevision",revision},{"replaceConfirmed",confirmed}});}
std::pair<bool,std::string> ApplyCarPreset(const nlohmann::json& preset,const std::string& root,const std::filesystem::path& assets){ValidateCarPreset(preset);auto result=RunPreset(preset,root,assets,false);return {result.second.empty(),result.second};}
std::string ActiveCarPresetName(){try{std::ifstream in(StatePath()/L"car-preset-active.json",std::ios::binary);nlohmann::json doc;in>>doc;return doc.at("preset").value("name",std::string{"Imported car preset"});}catch(...){return {};}}
bool DisableCarPreset(){std::error_code ec;const auto folder=StatePath();if(folder.empty())return false;std::filesystem::remove(folder/L"car-preset-active.json",ec);return !ec;}
}
