#include "app/InstanceHandoff.h"
#include <windows.h>
#include <string>
#include <iostream>
#include <stdexcept>
int wmain(int argc,wchar_t** argv) {
    if (argc == 2 && std::wstring(argv[1]) == L"--hold") { Sleep(350); return 0; }
    try {
        std::wstring error;
        if (rs::app::WaitForPreviousInstance(GetCurrentProcessId(), 0, error)) throw std::runtime_error("Self wait accepted");
        wchar_t module[32768]{}; GetModuleFileNameW(nullptr,module,32768);
        std::wstring command=L"\""+std::wstring(module)+L"\" --hold";
        STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION child{};
        if(!CreateProcessW(module,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&child)) throw std::runtime_error("Could not start isolated fixture");
        CloseHandle(child.hThread);
        const bool early=rs::app::WaitForPreviousInstance(child.dwProcessId,1,error);
        const bool exited=rs::app::WaitForPreviousInstance(child.dwProcessId,5000,error);
        CloseHandle(child.hProcess);
        if(early || !exited)throw std::runtime_error("New instance did not wait for old process exit");
        std::cout<<"Version handoff waits for exit and refuses an unfinished or self handoff.\n";
        return 0;
    } catch(const std::exception& error){std::cerr<<error.what();return 1;}
}
