#include "backend/LiveCarPreset.h"
#include "backend/CarPresetCode.h"
#include "backend/Services.h"
#include <windows.h>
#include <objbase.h>
#include "backend/PresetClipboard.h"
#include <chrono>
#include <mutex>
#include <thread>
#include <stdexcept>
#include <sstream>
#include <iomanip>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <cstring>
#include <new>

namespace rs::backend {
namespace {
std::mutex clipboardRequests;
constexpr size_t MaxReply=256*1024;
struct ClipboardLock {
    bool opened=false;
    ClipboardLock(){for(int i=0;i<40 && !(opened=OpenClipboard(nullptr)!=FALSE);++i)std::this_thread::sleep_for(std::chrono::milliseconds(10));}
    ~ClipboardLock(){if(opened)CloseClipboard();}
};
std::wstring ReadOpenText() {
    HANDLE memory=GetClipboardData(CF_UNICODETEXT);if(!memory)return {};
    const auto bytes=GlobalSize(memory);if(bytes<sizeof(wchar_t)||bytes>(MaxReply+1)*sizeof(wchar_t))return {};
    const wchar_t* value=static_cast<const wchar_t*>(GlobalLock(memory));if(!value)return {};
    const size_t bound=bytes/sizeof(wchar_t);size_t size=0;while(size<bound && value[size])++size;
    std::wstring text;if(size<bound)text.assign(value,size);GlobalUnlock(memory);return text;
}
std::wstring ReadText() { ClipboardLock lock;return lock.opened?ReadOpenText():std::wstring{}; }
void WriteText(const std::wstring& text) {
    if(text.size()>MaxReply)throw std::runtime_error("The preset request is too large.");
    HANDLE memory=GlobalAlloc(GMEM_MOVEABLE,(text.size()+1)*sizeof(wchar_t));if(!memory)throw std::bad_alloc();
    auto* destination=static_cast<wchar_t*>(GlobalLock(memory));if(!destination){GlobalFree(memory);throw std::runtime_error("Clipboard storage is unavailable.");}
    memcpy(destination,text.c_str(),(text.size()+1)*sizeof(wchar_t));GlobalUnlock(memory);
    ClipboardLock lock;if(!lock.opened||!EmptyClipboard()||!SetClipboardData(CF_UNICODETEXT,memory)){
        GlobalFree(memory);throw std::runtime_error("The clipboard is busy. Try importing the preset again.");
    }
}
std::string Utf8(const std::wstring& text) {
    const int size=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),nullptr,0,nullptr,nullptr);
    if(!size)return {};std::string result(size,'\0');WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),result.data(),size,nullptr,nullptr);return result;
}
std::wstring Wide(const std::string& text) {
    const int size=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),nullptr,0);
    if(!size)throw std::runtime_error("Invalid preset text.");std::wstring result(size,L'\0');MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),result.data(),size);return result;
}
std::string Nonce() {
    GUID guid{};if(FAILED(CoCreateGuid(&guid)))throw std::runtime_error("Could not create a preset request.");
    char text[33]{};const auto* bytes=reinterpret_cast<const unsigned char*>(&guid);constexpr char hex[]="0123456789abcdef";
    for(int i=0;i<16;++i){text[i*2]=hex[bytes[i]>>4];text[i*2+1]=hex[bytes[i]&15];}return text;
}
BOOL CALLBACK FindGameWindow(HWND window,LPARAM output) {
    if(!IsWindowVisible(window)||GetWindow(window,GW_OWNER))return TRUE;
    DWORD pid=0;GetWindowThreadProcessId(window,&pid);
    HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);if(!process)return TRUE;
    wchar_t path[32768]{};DWORD length=32768;
    const bool queried=QueryFullProcessImageNameW(process,0,path,&length)!=FALSE;CloseHandle(process);
    const wchar_t* leaf=wcsrchr(path,L'\\');
    if(queried && leaf && _wcsicmp(leaf+1,L"RocketLeague.exe")==0){*reinterpret_cast<HWND*>(output)=window;return FALSE;}
    return TRUE;
}
nlohmann::json Exchange(const std::string& action,const std::string& payload={}) {
    std::lock_guard requestLock(clipboardRequests);
    HWND gameWindow=nullptr;EnumWindows(FindGameWindow,reinterpret_cast<LPARAM>(&gameWindow));
    if(!gameWindow)throw std::runtime_error("Open Rocket League and Customize Car before using a live preset.");
    const HWND previousWindow=GetForegroundWindow();DWORD previousOwner=0;GetWindowThreadProcessId(previousWindow,&previousOwner);
    struct FocusCleanup {
        HWND game,previous;bool restore;
        ~FocusCleanup(){if(restore && IsWindow(previous) && GetForegroundWindow()==game)SetForegroundWindow(previous);}
    } focus{gameWindow,previousWindow,action=="EXPORT" && previousOwner==GetCurrentProcessId()};
    // Scaleform pauses its timer while the game is unfocused. This is the
    // application's normal foreground handoff, with no synthetic key presses.
    if(IsIconic(gameWindow))ShowWindowAsync(gameWindow,SW_RESTORE);
    SetForegroundWindow(gameWindow);
    const auto nonce=Nonce();const auto request=Wide("RSP1|"+nonce+"|"+action+"|"+payload);
    const auto prefix=Wide("RSPR1|"+nonce+"|");
    struct Cleanup {
        std::wstring request,prefix;
        PresetClipboardSnapshot previous;
        Cleanup(std::wstring r,std::wstring p):request(std::move(r)),prefix(std::move(p)){
            ClipboardLock lock;if(!lock.opened)throw std::runtime_error("The clipboard is busy. Please try exporting again.");
            previous.CaptureOpen();
        }
        ~Cleanup(){
            try{ClipboardLock lock;if(!lock.opened)return;const auto current=ReadOpenText();
                if(current==request||current.starts_with(prefix))previous.RestoreOpen();
            }catch(...){}
        }
    } cleanup{request,prefix};
    WriteText(request);
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(90);
    while(std::chrono::steady_clock::now()<deadline){
        std::this_thread::sleep_for(std::chrono::milliseconds(25));const auto text=ReadText();
        if(!text.starts_with(prefix))continue;
        auto result=nlohmann::json::parse(Utf8(text.substr(prefix.size())));
        if(!result.is_object() || !result.contains("success") || !result["success"].is_boolean())throw std::runtime_error("The game returned an invalid preset response.");
        return result;
    }
    throw std::runtime_error("The game did not answer. Launch through RocketSwap and open Customize Car, then try again.");
}
std::string Hex(unsigned value){std::ostringstream out;out<<std::uppercase<<std::hex<<std::setfill('0')<<std::setw(6)<<(value&0xffffffu);return out.str();}
int PaintId(const std::string& name,const std::vector<Paint>& paints){if(name.empty())return 0;for(const auto& paint:paints)if(paint.name==name)return paint.gameId;throw std::runtime_error("The game returned an unsupported painted variant: "+name);}
}
std::pair<nlohmann::json,std::string> CaptureLiveCarPreset(const std::vector<Paint>& paints) {
    try {
        const auto reply=Exchange("EXPORT");if(!reply.at("success").get<bool>())throw std::runtime_error(reply.value("error",std::string{"The current car could not be read."}));
        nlohmann::json preset{{"version",1},{"name","My car preset"},{"teams",nlohmann::json::array()}};
        std::unordered_map<int,nlohmann::json> descriptors;
        for(const auto& item:reply.at("products"))descriptors.emplace(item.at("hash").get<int>(),item);
        for(int team=0;team<2;++team){const auto& paint=reply.at("teams").at(team);nlohmann::json design{{"primary",Hex(paint.at("primary").get<unsigned>())},{"secondary",Hex(paint.at("secondary").get<unsigned>())},{"items",nlohmann::json::array()}};
            for(int slot:CarPresetSlots){int hash=0;if(slot==7||slot==12)hash=paint.at(slot==7?"finish":"customFinish").get<int>();else for(const auto& entry:reply.at("slots"))if(entry.at(0)==slot)hash=entry.at(team+1).get<int>();
                if(!hash){design["items"].push_back({slot,0,0});continue;}
                const auto found=descriptors.find(hash);if(found==descriptors.end())throw std::runtime_error("The game did not return every equipped item. Please try exporting again.");
                design["items"].push_back({slot,found->second.at("id").get<int>(),PaintId(found->second.value("paint",std::string{}),paints)});
            }preset["teams"].push_back(std::move(design));
        }ValidateCarPreset(preset);return {preset,{}};
    }catch(const std::exception& error){return {{},error.what()};}
}
std::pair<bool,std::string> ApplyLiveCarPreset(const nlohmann::json& preset,const std::vector<Paint>& paints,
    ILoadoutService& loadouts,const std::vector<Item>& catalog) {
    try {
        ValidateCarPresetCatalog(preset,catalog);std::string payload;
        for(const auto& team:preset["teams"]){if(!payload.empty())payload+=';';payload+=team["primary"].get<std::string>()+","+team["secondary"].get<std::string>();
            for(int slot:CarPresetSlots)for(const auto& item:team["items"])if(item[0]==slot){const int color=item[2].get<int>();std::string name;
                if(color){bool found=false;for(const auto& paint:paints)if(paint.gameId==color){name=paint.name;found=true;break;}if(!found)throw std::runtime_error("Unknown paint in the preset.");}
                if(name.find_first_of(",;|")!=std::string::npos)throw std::runtime_error("Unsupported paint label.");
                payload+=","+std::to_string(slot)+","+std::to_string(item[1].get<int>())+","+name;
            }
        }
        std::unordered_set<unsigned long long> delivered;
        for(int attempt=0;attempt<3;++attempt){
            const auto reply=Exchange("IMPORT",payload);
            if(reply.at("success").get<bool>()){
                if(!reply.value("verified",false))throw std::runtime_error("The game did not confirm every preset item and color.");return {true,{}};
            }
            const auto error=reply.value("error",std::string{"The game could not equip the preset."});
            if(!reply.value("missingVerified",false) || !reply.contains("missing") || (reply.contains("restored")&&!reply.value("restored",false)))throw std::runtime_error(error);
            const auto& missing=reply.at("missing");if(!missing.is_array()||missing.empty()||missing.size()>24)throw std::runtime_error(error);
            std::vector<std::pair<Item,int>> variants;
            for(const auto& entry:missing){
                const int id=entry.at("id").get<int>(),paint=PaintId(entry.at("paint").get<std::string>(),paints);
                bool expected=false;for(const auto& team:preset["teams"])for(const auto& item:team["items"])if(item[1]==id&&item[2]==paint)expected=true;
                if(!expected)throw std::runtime_error("The game requested an item outside this preset.");
                const auto found=std::find_if(catalog.begin(),catalog.end(),[id](const Item& item){return item.productId==id;});
                if(found==catalog.end())throw std::runtime_error("A preset item is missing from the catalogue.");
                const auto key=(static_cast<unsigned long long>(id)<<32)|static_cast<unsigned>(paint);
                if(delivered.insert(key).second)variants.emplace_back(*found,paint);
            }
            if(variants.empty()||attempt==2)throw std::runtime_error(error);
            std::size_t added=0,skipped=0;if(!loadouts.SpawnItemVariants(variants,added,skipped))throw std::runtime_error(loadouts.LastError());
            std::this_thread::sleep_for(std::chrono::milliseconds(750));
        }
        throw std::runtime_error("The live preset could not be verified.");
    }catch(const std::exception& error){return {false,error.what()};}
}
}
