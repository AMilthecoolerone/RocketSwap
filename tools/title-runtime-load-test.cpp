#include <winsock2.h>
#include <windows.h>
#include <filesystem>
#include <iostream>
#include <cstdint>
using Init = int(__cdecl*)(int,const wchar_t**,const void*,void**);
using Delegate = int(__cdecl*)(void*,int,void**);
using Load = int(__cdecl*)(const wchar_t*,const wchar_t*,const wchar_t*,const wchar_t*,void*,void**);
int wmain(int argc,wchar_t** argv) {
    if(argc!=2 && argc!=3)return 2;
    auto folder=std::filesystem::absolute(argv[1]);
    auto dll=folder/L"RocketSwap.TitleProxyHost.dll";
    auto module=LoadLibraryW((folder/L"hostfxr.dll").c_str()); if(!module)return 3;
    auto init=reinterpret_cast<Init>(GetProcAddress(module,"hostfxr_initialize_for_dotnet_command_line"));
    auto get=reinterpret_cast<Delegate>(GetProcAddress(module,"hostfxr_get_runtime_delegate"));
    struct Params {size_t size;const wchar_t* host;const wchar_t* root;} params{sizeof(Params),dll.c_str(),folder.c_str()};
    const wchar_t* args[]={dll.c_str()};void* context{};void* loader{};
    if(!init||!get||init(1,args,&params,&context)!=0||!context)return 4;
    if(get(context,5,&loader)!=0||!loader)return 5;
    auto load=reinterpret_cast<Load>(loader);
    void* repair{};
    for(auto name:{L"StartTitleProxy",L"CleanupTitleProxy",L"RepairTitleProxy"}) {
        void* entry{};
        if(load(dll.c_str(),L"RocketSwap.NativeTitleProxyBridge, RocketSwap.TitleProxyHost",name,
            reinterpret_cast<const wchar_t*>(intptr_t{-1}),nullptr,&entry)!=0||!entry)return 6;
        if(std::wstring(name)==L"RepairTitleProxy")repair=entry;
    }
    if(argc==3 && std::wstring(argv[2])==L"--busy-port") {
        WSADATA data{};if(WSAStartup(MAKEWORD(2,2),&data)!=0)return 7;
        SOCKET occupied=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);BOOL exclusive=TRUE;
        setsockopt(occupied,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<char*>(&exclusive),sizeof(exclusive));
        sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);address.sin_port=htons(443);
        if(bind(occupied,reinterpret_cast<sockaddr*>(&address),sizeof(address))!=0||listen(occupied,1)!=0)return 8;
        using Repair=int(__cdecl*)(const wchar_t*,wchar_t*,int);
        wchar_t output[32768]{};
        int code=reinterpret_cast<Repair>(repair)(L"unused-test-config.json",output,32768);
        const std::wstring result(output);
        if(code!=0 || result.find(L"\"success\":false")==std::wstring::npos ||
            result.find(L"Another app is using")==std::wstring::npos || result.find(L"Local port 443")==std::wstring::npos) {
            std::cout<<"FAIL: protected recovery response contract.\n";ExitProcess(9);
        }
        closesocket(occupied);WSACleanup();
        std::cout<<"PASS: protected recovery export refuses occupied port and preserves JSON field names and readable advice.\n";
        ExitProcess(0);
    }
    std::cout<<"PASS: bundled title runtime initialized and bridge entry points loaded. No proxy/certificate operations invoked.\n";
    // Avoid running managed ProcessExit handlers: this test never started a proxy.
    ExitProcess(0);
}
