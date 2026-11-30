#include "app/DiscordPresence.h"
#include "app/DiscordPresenceProtocol.h"
#include "ui/ConsoleLog.h"
#include <cassert>
#include <cstdint>
#include <iostream>

namespace rs::ui { void Log(LogLevel,const std::string&,const std::string&) {} }
namespace rs::app {
struct DiscordPresenceTest {
    static void Run() {
        assert(!PresenceReplyIsError(nlohmann::json::parse(R"({"cmd":"SET_ACTIVITY","evt":null,"data":null})")));
        assert(!PresenceReplyIsError(nlohmann::json::parse(R"({"cmd":"SET_ACTIVITY","evt":null,"data":{"details":"Freeplay"}})")));
        assert(PresenceReplyIsError(nlohmann::json::parse(R"({"evt":"ERROR","data":{"message":"Rejected"}})")));
        assert(PresenceActionForGame(false,false)==PresenceAction::Clear);
        assert(PresenceActionForGame(false,true)==PresenceAction::Idle);
        assert(PresenceActionForGame(true,true)==PresenceAction::Publish);
        assert(PresenceReadyHasUser(R"({"evt":"READY","data":{"user":{"id":"123"}}})"));
        assert(!PresenceReadyHasUser(R"({"evt":"READY","data":{"user":{"id":""}}})"));
        assert(!PresenceReadyHasUser(R"({"evt":"ERROR","data":{"user":{"id":"123"}}})"));
        assert(!PresenceReadyHasUser(R"({"evt":"READY"})"));
        for(int scenario=0;scenario<3;++scenario) {
            const auto name=L"\\\\.\\pipe\\RocketSwap-presence-test-"+
                std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(scenario);
            HANDLE server=CreateNamedPipeW(name.c_str(),PIPE_ACCESS_DUPLEX,
                PIPE_TYPE_BYTE|PIPE_READMODE_BYTE|PIPE_WAIT,1,4096,4096,0,nullptr);
            assert(server!=INVALID_HANDLE_VALUE);
            DiscordPresence presence;
            presence.enabled_=true;
            presence.pipe_=CreateFileW(name.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr);
            assert(presence.pipe_!=INVALID_HANDLE_VALUE);
            const bool connected=ConnectNamedPipe(server,nullptr)!=0;
            assert(connected || GetLastError()==ERROR_PIPE_CONNECTED);
            std::uint32_t header[2]={1,5}; DWORD written=0;
            assert(WriteFile(server,header,sizeof(header),&written,nullptr));
            if(scenario==1) assert(WriteFile(server,"hello",5,&written,nullptr));
            if(scenario==2) { CloseHandle(server); server=INVALID_HANDLE_VALUE; }
            int opcode=0;std::string payload;
            const auto start=GetTickCount64();
            const bool read=presence.ReadFrame(opcode,payload,150);
            assert(GetTickCount64()-start<1500);
            if(scenario==1) assert(read && opcode==1 && payload=="hello");
            else assert(!read);
            if(server!=INVALID_HANDLE_VALUE) CloseHandle(server);
        }
    }
};
}
int main() { rs::app::DiscordPresenceTest::Run(); std::cout<<"Discord complete, partial and disconnected frame tests passed\n"; }
