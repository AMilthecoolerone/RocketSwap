#pragma once
#include <windows.h>
#include <filesystem>
#include <atomic>
#include <functional>
#include <string>
namespace rs {
namespace fs=std::filesystem;
struct Progress { int percent=0; std::wstring stage=L"Ready to install",detail=L"Download the latest RocketSwap release.",speed; };
using Report=std::function<void(Progress)>;
fs::path DefaultDestination();
fs::path DestinationForFolder(const fs::path& folder);
fs::path InitialDestination();
bool RememberDestination(const fs::path& target);
struct ExistingInstall { bool found=false; fs::path executable; std::wstring version; bool running=false; };
ExistingInstall DetectExisting(const fs::path& destination);
struct Result { fs::path executable; std::wstring warning; };
Result Install(const fs::path& destination,bool shortcut,std::atomic_bool& cancel,const Report& report,const fs::path& localZip={});
std::wstring ErrorText(const std::exception& error);
int SelfTest(const fs::path& root);
}
