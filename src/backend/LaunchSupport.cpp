#include "backend/LaunchSupport.h"
#include "app/PrivateBuildArchive.h"
#include "backend/SessionFailure.h"
#include "backend/HelperLaunchError.h"
#include "backend/LaunchPreparation.h"
#include "backend/PreparedConfigFile.h"
#include "backend/SaveProfiles.h"
#include "backend/OverlayConfigEdit.h"
#include "backend/RepairArchive.h"
#include "backend/EpicGameInstall.h"
#include "backend/GameInstallPath.h"
#include "update/GameKeys.h"
#include <windows.h>
#include <tlhelp32.h>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <algorithm>
#include <cstdio>
#include <miniz.h>
#include <shlobj.h>
#include <vector>
#include <sstream>
#include <cctype>
#include <mutex>
#include <optional>
#include <string_view>
#include <nlohmann/json.hpp>

#ifndef ROCKETSWAP_VERSION
#define ROCKETSWAP_VERSION ""
#endif
#ifndef ROCKETSWAP_PRIVATE_BUILD_ID
#define ROCKETSWAP_PRIVATE_BUILD_ID ""
#endif

namespace rs::backend {
namespace {
namespace fs = std::filesystem;
// The release the recovery archive must have been built for.
constexpr std::string_view kRepairExpectedVersion = ROCKETSWAP_VERSION;
constexpr std::string_view kRepairExpectedBuildId = ROCKETSWAP_PRIVATE_BUILD_ID;
fs::path Data() { wchar_t p[32768]{}; GetEnvironmentVariableW(L"LOCALAPPDATA",p,32768); return fs::path(p)/L"RocketSwapRS"; }
fs::path Exe() { wchar_t p[32768]{}; GetModuleFileNameW(nullptr,p,32768); return fs::path(p).parent_path(); }
double seconds=0; bool loaded=false, wasRunning=false;
auto last=std::chrono::steady_clock::now(), saved=last;
void Load() { if(loaded)return; loaded=true; std::ifstream in(Data()/L"playtime.txt"); double value=0; if(in>>value && value>=0 && value<1e12)seconds=value; }
struct GameProcessCheck {
    bool running = false;
    const char* failedApi = nullptr;
    DWORD windowsError = ERROR_SUCCESS;
};
GameProcessCheck CheckGameProcess() {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return {false, "CreateToolhelp32Snapshot", GetLastError()};

    GameProcessCheck check;
    PROCESSENTRY32W entry{sizeof(entry)};
    if (!Process32FirstW(snapshot, &entry)) {
        check = {false, "Process32FirstW", GetLastError()};
    } else {
        do {
            if (_wcsicmp(entry.szExeFile, L"RocketLeague.exe") == 0) {
                check.running = true;
                break;
            }
        } while (Process32NextW(snapshot, &entry));
        if (!check.running) {
            const DWORD error = GetLastError();
            if (error != ERROR_NO_MORE_FILES) check = {false, "Process32NextW", error};
        }
    }
    CloseHandle(snapshot);
    return check;
}
bool GameRunning() {
    const auto check = CheckGameProcess();
    return check.running || check.failedApi;
}
}
void SavePlaytime() {
    Load(); std::error_code ec; fs::create_directories(Data(),ec);
    const auto tmp=Data()/L"playtime.txt.tmp";
    std::ofstream out(tmp); out.precision(16); out<<seconds; out.close();
    if(out)MoveFileExW(tmp.c_str(),(Data()/L"playtime.txt").c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);
}
void TickPlaytime(bool running) {
    Load(); const auto now=std::chrono::steady_clock::now();
    const double elapsed=std::chrono::duration<double>(now-last).count();
    // Ignore suspension gaps; both ends of a sample must have a game process.
    if(running && wasRunning && elapsed<5)seconds+=elapsed;
    last=now; wasRunning=running;
    if(now-saved>=std::chrono::seconds(15)){SavePlaytime();saved=now;}
}
std::string PlaytimeLabel() { Load(); const auto n=static_cast<unsigned long long>(seconds); return std::to_string(n/3600)+"h "+std::to_string(n/60%60)+"m"; }
bool EnsureSessionRecovery(std::string& error) {
    static std::mutex startup;
    std::scoped_lock lock(startup);
    try {
        nlohmann::json owner; std::ifstream(Data()/L"session-owner.json") >> owner;
        if (owner.value("parent", 0u) == GetCurrentProcessId()) {
            HANDLE watcher = OpenProcess(SYNCHRONIZE, FALSE, owner.value("watcher", 0u));
            if (watcher) { const bool alive = WaitForSingleObject(watcher, 0) == WAIT_TIMEOUT; CloseHandle(watcher); if (alive) return true; }
        }
    } catch (...) {}
    const auto helper = Exe()/L"assets"/L"tools"/L"save-data"/L"RocketSwap.SaveDataBridge.exe";
    if (!fs::is_regular_file(helper)) { error="The inventory session recovery helper is missing. Repair RocketSwap before starting a customized game."; return false; }
    const auto name = L"Local\\RocketSwapRS.SaveSessionReady." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64());
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, name.c_str());
    if (!ready) { error="Windows could not create the session recovery event."; return false; }
    std::wstring command = L"\""+helper.wstring()+L"\" --watch-session "+std::to_wstring(GetCurrentProcessId())+L" --ready-event \""+name+L"\""+SaveProfileArguments();
    STARTUPINFOW info{sizeof(info)}; info.dwFlags=STARTF_USESHOWWINDOW; info.wShowWindow=SW_HIDE;
    PROCESS_INFORMATION process{};
    const bool started = CreateProcessW(helper.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
        nullptr, helper.parent_path().c_str(), &info, &process) != FALSE;
    bool armed = false;
    if (started) {
        armed = WaitForSingleObject(ready, 15000) == WAIT_OBJECT_0;
        CloseHandle(process.hThread); CloseHandle(process.hProcess);
    }
    CloseHandle(ready);
    if (!armed) error="Session cleanup could not start. Restart RocketSwap and repair its helpers before starting a customized game.";
    return armed;
}

static std::pair<bool,std::string> RunInventorySession(const wchar_t* operation) {
    const bool preparing = std::wstring_view(operation) == L"--prepare-session";
    const auto check = CheckGameProcess();
    if (check.running || check.failedApi)
        return {false, InventoryGameCheckFailure(preparing, check.failedApi, check.windowsError)};
    const auto helper = Exe()/L"assets"/L"tools"/L"save-data"/L"RocketSwap.SaveDataBridge.exe";
    SECURITY_ATTRIBUTES security{sizeof(security),nullptr,TRUE}; HANDLE read{},write{};
    if (!CreatePipe(&read,&write,&security,0)) {
        const DWORD error = GetLastError();
        return {false, "Windows could not create the session cleanup channel.\nTechnical cause:\n" +
            InventorySessionEvidence(preparing, "stage=helper_channel api=CreatePipe win32=" + std::to_string(error))};
    }
    SetHandleInformation(read,HANDLE_FLAG_INHERIT,0);
    STARTUPINFOW info{sizeof(info)}; info.dwFlags=STARTF_USESHOWWINDOW|STARTF_USESTDHANDLES;info.wShowWindow=SW_HIDE;
    info.hStdOutput=write;info.hStdError=write;
    PROCESS_INFORMATION process{};std::wstring command=L"\""+helper.wstring()+L"\" "+operation+SaveProfileArguments();
    const bool started=CreateProcessW(helper.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,
        nullptr,helper.parent_path().c_str(),&info,&process)!=FALSE;
    const DWORD launchError = started ? 0 : GetLastError();
    CloseHandle(write);
    if (!started) {
        CloseHandle(read);
        return {false, HelperLaunchError(launchError) + "\nTechnical cause:\n" +
            InventorySessionEvidence(preparing, "stage=helper_start api=CreateProcessW win32=" + std::to_string(launchError))};
    }
    std::string output;char buffer[4096];DWORD count{};const auto deadline=GetTickCount64()+120000;
    bool timeout=false;
    while (true) {
        DWORD available{};
        while(PeekNamedPipe(read,nullptr,0,nullptr,&available,nullptr)&&available) {
            if(!ReadFile(read,buffer,std::min<DWORD>(available,sizeof(buffer)),&count,nullptr)||!count)break;
            AppendSessionOutput(output,buffer,count);
        }
        if(WaitForSingleObject(process.hProcess,25)==WAIT_OBJECT_0)break;
        if(GetTickCount64()>deadline){timeout=true;TerminateProcess(process.hProcess,1);WaitForSingleObject(process.hProcess,5000);break;}
    }
    DWORD available{};
    while(PeekNamedPipe(read,nullptr,0,nullptr,&available,nullptr)&&available) {
        if(!ReadFile(read,buffer,std::min<DWORD>(available,sizeof(buffer)),&count,nullptr)||!count)break;
        AppendSessionOutput(output,buffer,count);
    }
    DWORD code=1;GetExitCodeProcess(process.hProcess,&code);
    CloseHandle(read);CloseHandle(process.hThread);CloseHandle(process.hProcess);
    if (timeout) return {false, "Inventory preparation or cleanup timed out; recovery files were retained.\nTechnical cause:\n" +
        InventorySessionEvidence(preparing, "stage=helper_wait result=timeout limit_ms=120000")};
    auto result = InventorySessionResult(preparing, code, output);
    if (!result.first) {
        // Identify the installed binary even if it is a legacy helper with
        // no build metadata. Failure to read it must not hide the save error.
        try { AddInstalledSaveHelperIdentity(result.second, InstalledSaveHelperSha256(helper), ExpectedSaveBridgeSha256); }
        catch (...) {}
    }
    return result;
}

std::pair<bool,std::string> RestoreRuntimeSession() { return RunInventorySession(L"--restore-session"); }
std::pair<bool,std::string> PrepareRuntimeSession() {
    std::string error;
    // Never prepare a save session with a helper from another release (RS-S05).
    // Recovery still runs with whatever helper is installed.
    if (const auto block = SaveHelperVersionBlock(Exe()/L"assets"/L"tools"/L"save-data"/L"RocketSwap.SaveDataBridge.exe"))
        return {false, *block};
    if (!EnsureSessionRecovery(error)) return {false,error};
    return RunInventorySession(L"--prepare-session");
}
namespace {
std::vector<fs::path> OverlayConfigFiles() {
    std::vector<fs::path> documents, files;
    PWSTR known=nullptr;
    if(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents,0,nullptr,&known))) { documents.emplace_back(known); CoTaskMemFree(known); }
    for(const auto variable:{L"USERPROFILE",L"OneDrive",L"OneDriveConsumer",L"OneDriveCommercial"}) {
        wchar_t path[32768]{}; if(GetEnvironmentVariableW(variable,path,32768)) documents.push_back(fs::path(path)/L"Documents");
    }
    for(const auto& doc:documents) {
        const auto file=doc/L"My Games"/L"Rocket League"/L"TAGame"/L"Config"/L"TAInput.ini";
        if(fs::is_regular_file(file) && std::find(files.begin(),files.end(),file)==files.end()) files.push_back(file);
    }
    return files;
}
std::string ReadOverlayConfig(const fs::path& file) {
    std::ifstream in(file,std::ios::binary);
    if(!in) throw std::runtime_error("Could not read the overlay configuration.");
    std::string body((std::istreambuf_iterator<char>(in)),{});
    if(in.bad() || body.find('\0')!=std::string::npos) throw std::runtime_error("The overlay configuration could not be read safely. No changes were made to this file.");
    return body;
}
void WriteOverlayConfig(const fs::path& file,const std::string& body) {
    const auto temporary=fs::path(file.wstring()+L".rocketswap_tmp");
    std::ofstream out(temporary,std::ios::binary);out<<body;out.close();
    if(!out || !MoveFileExW(temporary.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
        throw std::runtime_error("Could not save the overlay configuration. Close Rocket League and check that the file is writable.");
}
}
std::pair<bool,std::string> RepairTrackingConfig() {
    try {
        if(GameRunning()) return {false,"Close Rocket League before fixing overlays."};
        const auto files=OverlayConfigFiles();
        if(files.empty()) return {false,"Launch Rocket League once, close it, then try Fix overlays again."};
        for(const auto& file:files) {
            const auto body=ReadOverlayConfig(file);
            const auto updated=EditOverlayPacketRate(body);
            if(updated==body) continue;
            const auto backup=fs::path(file.wstring()+L".rocketswap-overlay-backup");
            if(!fs::exists(backup)) fs::copy_file(file,backup);
            WriteOverlayConfig(file,updated);
        }
        std::error_code ec;
        fs::remove(Data()/L"overlay-config-reverted",ec);
        if(ec) return {false,"Overlay settings were fixed, but the revert preference could not be cleared. Check folder permissions."};
        return {true,"Overlay settings fixed. Restart Rocket League. Use Revert to restore the previous packet rate."};
    } catch(const std::exception& e) { return {false,e.what()}; }
}
std::pair<bool,std::string> RevertTrackingConfig() {
    try {
        if(GameRunning()) return {false,"Close Rocket League before reverting overlay settings."};
        int restored=0;
        for(const auto& file:OverlayConfigFiles()) {
            auto backup=fs::path(file.wstring()+L".rocketswap-overlay-backup");
            if(!fs::is_regular_file(backup)) backup=fs::path(file.wstring()+L".rocketswap-backup");
            if(!fs::is_regular_file(backup)) continue;
            const auto body=ReadOverlayConfig(file), original=ReadOverlayConfig(backup);
            const auto updated=EditOverlayPacketRate(body,&original);
            if(updated!=body) WriteOverlayConfig(file,updated);
            ++restored;
        }
        if(!restored) return {false,"No previous overlay settings were found to restore."};
        fs::create_directories(Data());
        std::ofstream flag(Data()/L"overlay-config-reverted",std::ios::binary);flag<<"1";flag.close();
        if(!flag) return {false,"Previous settings were restored, but the revert preference could not be saved."};
        return {true,"Previous overlay packet rate restored. Your other game settings were kept. Restart Rocket League."};
    } catch(const std::exception& e) { return {false,e.what()}; }
}
static bool IsHelperReplaceBlocked(DWORD error) {
    return error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION || error == ERROR_ACCESS_DENIED;
}

static std::pair<bool,std::string> RepairHelperFiles(bool titlesOnly, bool resumePending = false,
                                                      const std::function<void(float)>& onProgress = {}) {
    static std::mutex repairMutex;
    std::scoped_lock lock(repairMutex);
    try {
        const auto executable = Exe();
        const auto assets = executable / L"assets";
        const auto repair = assets / L"repair";
        const auto pending = repair / L"pending-repair.txt";
        for (const auto& path : {assets, repair, pending}) {
            const DWORD attributes = GetFileAttributesW(path.c_str());
            if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
                return {false, "Repair cannot follow redirected recovery files."};
        }
        std::optional<bool> pendingTitlesOnly;
        {
            std::ifstream input(pending, std::ios::binary);
            char scope[8]{};
            input.read(scope, sizeof(scope));
            const std::string_view value(scope, static_cast<size_t>(input.gcount()));
            if (value == "titles") pendingTitlesOnly = true;
            else if (value == "all") pendingTitlesOnly = false;
        }
        if (resumePending) {
            if (!pendingTitlesOnly) return {true, {}};
            titlesOnly = *pendingTitlesOnly;
        }
        bool idle = false;
        if (!launchPreparing.compare_exchange_strong(idle, true))
            return {false, "Wait for RocketSwap to finish preparing the game, then retry Repair."};
        struct ReleasePreparation { ~ReleasePreparation() { launchPreparing.store(false); } } releasePreparation;
        if(GameRunning())return {false,"Close Rocket League before repairing files."};
        const auto root = assets / L"tools";
        // Check the archive before replacing anything: one from another release
        // or build must not roll helpers back. The release file covers every
        // helper, so it applies to title repair (and its resume) too; the save
        // helper fingerprint matters only to full Repair, which replaces it.
        if (auto block = RepairArchiveReleaseBlock(repair / L"helpers.zip", kRepairExpectedVersion, kRepairExpectedBuildId))
            return {false, *block};
        if (!titlesOnly)
            if (auto block = ArchiveSaveHelperVersionBlock(repair / L"helpers.zip")) return {false, *block};
        FILE* file=nullptr; _wfopen_s(&file,(repair/L"helpers.zip").c_str(),L"rb");
        if(!file)return {false,"Recovery files are missing. Install the complete RocketSwap update, including assets/repair."};
        mz_zip_archive zip{};
        if(!mz_zip_reader_init_cfile(&zip,file,0,0)){fclose(file);return {false,"The recovery archive is damaged. Reinstall the complete update."};}
        struct Guard { mz_zip_archive* z; FILE* f; ~Guard(){mz_zip_reader_end(z);fclose(f);} } guard{&zip,file};
        int repaired=0, checked=0;
        const mz_uint totalEntries = mz_zip_reader_get_num_files(&zip);
        for(mz_uint i=0;i<totalEntries;++i){
            if (onProgress && totalEntries > 0)
                onProgress(static_cast<float>(i + 1) / static_cast<float>(totalEntries));
            mz_zip_archive_file_stat st{}; if(!mz_zip_reader_file_stat(&zip,i,&st))throw std::runtime_error("Cannot read recovery manifest.");
            if(mz_zip_reader_is_file_a_directory(&zip,i))continue;
            if(std::string_view(st.m_filename)==kRepairReleaseEntry)continue;  // Describes the archive; not a helper.
            const auto relative=fs::u8path(st.m_filename);
            if(relative.is_absolute() || relative.has_root_name())throw std::runtime_error("Invalid recovery path.");
            for(const auto& part:relative)if(part==L"..")throw std::runtime_error("Invalid recovery path.");
            if (titlesOnly && (relative.empty() || *relative.begin() != L"title-proxy")) continue;
            ++checked;
            const auto target=root/relative;
            // Never traverse a junction out of the installed helper directory.
            for(auto p=target;p!=executable && !p.empty();p=p.parent_path()) {
                DWORD a=GetFileAttributesW(p.c_str());
                if(a!=INVALID_FILE_ATTRIBUTES && (a&FILE_ATTRIBUTE_REPARSE_POINT))throw std::runtime_error("Repair cannot follow redirected helper folders.");
            }
            bool matches=false;
            if(fs::is_regular_file(target) && fs::file_size(target)==st.m_uncomp_size){
                std::ifstream in(target,std::ios::binary); char buffer[65536]; mz_ulong crc=0;
                while(in){in.read(buffer,sizeof(buffer));crc=mz_crc32(crc,reinterpret_cast<const unsigned char*>(buffer),static_cast<size_t>(in.gcount()));}
                matches=in.eof() && crc==st.m_crc32;
            }
            if(matches){
                std::error_code staleError; fs::remove(fs::path(target.wstring()+L".repairing"),staleError);
                continue;
            }
            fs::create_directories(target.parent_path());
            const auto tmp = fs::path(target.wstring() + L".repairing-" +
                std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
            struct RemoveStage {
                const fs::path& path;
                ~RemoveStage() { std::error_code ignored; fs::remove(path, ignored); }
            } removeStage{tmp};
            FILE* out=nullptr; _wfopen_s(&out,tmp.c_str(),L"wb");
            if(!out)throw std::runtime_error("Cannot write helper files. Check folder permissions.");
            const bool ok=mz_zip_reader_extract_to_cfile(&zip,i,out,0)!=0; fclose(out);
            if(!ok)throw std::runtime_error("A recovery file failed verification.");
            DWORD error = ERROR_SUCCESS;
            for (int attempt = 0; attempt < 6; ++attempt) {
                if (GameRunning()) return {false, "Close Rocket League before repairing files."};
                if (MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                    error = ERROR_SUCCESS;
                    break;
                }
                error = GetLastError();
                if (!IsHelperReplaceBlocked(error) || attempt == 5) break;
                Sleep(100);
            }
            if (error != ERROR_SUCCESS) {
                const bool fullRepair = !titlesOnly || (pendingTitlesOnly && !*pendingTitlesOnly);
                const bool queued = IsHelperReplaceBlocked(error) && WritePreparedConfig(pending, fullRepair ? "all" : "titles");
                const bool avBlocked = (error == ERROR_VIRUS_INFECTED || error == ERROR_VIRUS_DELETED);
                const std::string fileLabel = fs::path(st.m_filename).filename().string();
                const std::string message = avBlocked
                    ? "Windows Security blocked " + fileLabel + ". Open Windows Security -> Protection history, allow it, then retry Repair. [RS-F04]"
                    : queued
                        ? (resumePending
                            ? "Windows still cannot replace " + fileLabel + ". Close other RocketSwap copies and check folder permissions, then retry Repair. [RS-F04]"
                            : "Windows could not replace " + fileLabel + ". Restart RocketSwap to finish Repair. [RS-F04]")
                        : "Windows could not replace " + fileLabel + ". Close other RocketSwap copies and check folder permissions, then retry Repair. [RS-F04]";
                return {false, message + "\nTechnical cause:\nstage=helper_repair_replace helper=" +
                    st.m_filename + " win32=" + std::to_string(error) + " retry_on_restart=" +
                    (queued ? "yes" : "no")};
            }
            ++repaired;
        }
        if (checked == 0) return {false,"The recovery archive does not contain the required files. Install the complete RocketSwap update."};
        // Repair restores helpers from this install's archive. If that archive
        // came from another release, the save helper still will not match.
        if (!titlesOnly) {
            const auto saveHelper = root / L"save-data" / L"RocketSwap.SaveDataBridge.exe";
            if (SaveHelperVersionBlock(saveHelper))
                return {false, "RocketSwap's recovery files are from a different version. Reinstall the complete RocketSwap update. [RS-S07]"
                    "\nTechnical cause:\nstage=helper_repair_version " +
                    SaveHelperVersionEvidence(InstalledSaveHelperSha256(saveHelper), ExpectedSaveBridgeSha256)};
        }
        const auto pathFile=Data()/L"game-path.txt"; std::ifstream pathInput(pathFile); std::string path; std::getline(pathInput,path); pathInput.close();
        bool reset=false;
        if(!titlesOnly && !path.empty() && (!fs::is_directory(fs::u8path(path)/L"TAGame") || !fs::is_directory(fs::u8path(path)/L"Binaries"))){
            const auto backup=Data()/L"game-path.invalid.txt";
            if(!MoveFileExW(pathFile.c_str(),backup.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Could not reset the invalid game path.");
            reset=true;
        }
        if (pendingTitlesOnly && (!titlesOnly || *pendingTitlesOnly)) {
            std::error_code ignored;
            fs::remove(pending, ignored);
        }
        if (repaired == 0)
            return {true, reset
                ? "All helper files passed verification; no repair was needed. The invalid game location was reset."
                : "All helper files passed verification; no repair was needed. This error has another cause. Retry the feature and report its error code if it continues."};
        return {true, std::to_string(repaired) +
            (repaired == 1 ? " helper file restored. " : " helper files restored. ") +
            (reset ? "The invalid game location was reset. " : "") +
            "Restart RocketSwap before retrying the feature."};
    }catch(const std::exception& e){return {false,e.what()};}
}
std::pair<bool,std::string> RepairLaunchFiles() { return RepairHelperFiles(false); }
std::pair<bool,std::string> RepairTitleRuntimeFiles() { return RepairHelperFiles(true); }
std::pair<bool,std::string> ResumePendingHelperRepair() { return RepairHelperFiles(false, true); }

namespace {
fs::path EnvFolder(const wchar_t* name) {
    wchar_t value[32768]{};
    const DWORD length = GetEnvironmentVariableW(name, value, static_cast<DWORD>(std::size(value)));
    return (length > 0 && length < std::size(value)) ? fs::path(value) : fs::path{};
}

std::wstring ReadRegString(HKEY root, const wchar_t* subkey, const wchar_t* valueName) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &key) != ERROR_SUCCESS) return {};
    wchar_t buf[32768]{};
    DWORD type = 0;
    DWORD bytes = sizeof(buf) - sizeof(wchar_t);
    const LONG rc = RegQueryValueExW(key, valueName, nullptr, &type, reinterpret_cast<LPBYTE>(buf), &bytes);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) return {};
    return std::wstring(buf);
}

std::optional<fs::path> DetectEpicInstallRoot() {
    const fs::path found = FindEpicGameFolder(
        EnvFolder(L"PROGRAMDATA"),
        EnvFolder(L"ProgramFiles"),
        EnvFolder(L"USERPROFILE"));
    return found.empty() ? std::nullopt : std::optional<fs::path>(found);
}

std::optional<fs::path> DetectSteamInstallRoot() {
    std::wstring steamPath = ReadRegString(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath");
    if (steamPath.empty()) {
        steamPath = ReadRegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath");
    }
    if (steamPath.empty()) return std::nullopt;

    const fs::path steam(steamPath);
    std::vector<fs::path> libraries{steam};
    const fs::path libraryFile = steam / L"steamapps" / L"libraryfolders.vdf";
    const HANDLE file = CreateFileW(libraryFile.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        const DWORD size = GetFileSize(file, nullptr);
        if (size != INVALID_FILE_SIZE && size < 4 * 1024 * 1024) {
            std::string text(size, '\0');
            DWORD read = 0;
            if (ReadFile(file, text.data(), size, &read, nullptr)) {
                text.resize(read);
                size_t pos = 0;
                while ((pos = text.find("\"path\"", pos)) != std::string::npos) {
                    pos = text.find('"', pos + 6);
                    if (pos == std::string::npos) break;
                    const size_t end = text.find('"', ++pos);
                    if (end == std::string::npos) break;
                    std::string path = text.substr(pos, end - pos);
                    for (size_t slash = 0; (slash = path.find("\\\\", slash)) != std::string::npos;) {
                        path.replace(slash, 2, "\\");
                    }
                    libraries.emplace_back(fs::u8path(path));
                    pos = end + 1;
                }
            }
        }
        CloseHandle(file);
    }
    for (const auto& library : libraries) {
        const fs::path root = NormalizeGameInstallRoot(library / L"steamapps" / L"common" / L"rocketleague");
        if (!root.empty()) return root;
    }
    return std::nullopt;
}

enum class JsonHealth { Valid, Unreadable, Corrupt };

JsonHealth CheckJsonFileHealth(const fs::path& file) {
    try {
        std::ifstream in(file, std::ios::binary);
        if (!in) return JsonHealth::Unreadable;
        std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (in.bad()) return JsonHealth::Unreadable;
        if (bytes.empty()) return JsonHealth::Corrupt;
        if (bytes.find('\0') != std::string::npos) return JsonHealth::Corrupt;
        (void)nlohmann::json::parse(bytes);
        return JsonHealth::Valid;
    } catch (const nlohmann::json::parse_error&) {
        return JsonHealth::Corrupt;
    } catch (...) {
        return JsonHealth::Unreadable;
    }
}
}  // namespace

RepairCheckOutcome RepairCheckInstallLocation() {
    std::error_code ec;
    const fs::path exeDir = Exe();
    wchar_t tempBuf[32768]{};
    const DWORD tempLen = GetTempPathW(static_cast<DWORD>(std::size(tempBuf)), tempBuf);
    if (tempLen > 0 && tempLen < std::size(tempBuf)) {
        std::wstring exeW = exeDir.lexically_normal().wstring();
        std::wstring tempW = fs::path(tempBuf).lexically_normal().wstring();
        for (wchar_t& ch : exeW) if (ch == L'/') ch = L'\\';
        for (wchar_t& ch : tempW) if (ch == L'/') ch = L'\\';
        while (!tempW.empty() && tempW.back() == L'\\') tempW.pop_back();
        if (!tempW.empty() && exeW.size() >= tempW.size() &&
            _wcsnicmp(exeW.c_str(), tempW.c_str(), tempW.size()) == 0 &&
            (exeW.size() == tempW.size() || exeW[tempW.size()] == L'\\')) {
            return {false, false, "RocketSwap is running inside a temporary/ZIP folder. Extract the full folder first."};
        }
    }
    if (!fs::is_directory(exeDir / L"assets", ec)) {
        return {false, false, "The assets folder is missing next to RocketSwap.exe. Reinstall the complete release."};
    }
    return {true, false, "RocketSwap installation folder is valid."};
}

RepairCheckOutcome RepairCheckHelperFiles(const std::function<void(float)>& onProgress) {
    const auto res = RepairHelperFiles(false, false, onProgress);
    const bool fixed = res.first && res.second.find("restored") != std::string::npos;
    std::string summary = res.second;
    if (const auto nl = summary.find('\n'); nl != std::string::npos) {
        summary.resize(nl);
    }
    if (res.first && !fixed) {
        summary = "All helper files verified.";
    }
    return {res.first, fixed, summary};
}

RepairCheckOutcome RepairCheckGameKeys(const fs::path& assetsDir) {
    if (update::HaveGameKeys(assetsDir)) {
        return {true, false, "Game keys are present and verified."};
    }
    const auto dl = update::EnsureGameKeys(assetsDir);
    if (dl.ok && update::HaveGameKeys(assetsDir)) {
        return {true, true, "Game keys downloaded and verified."};
    }
    return {false, false, dl.message.empty()
        ? "Could not download game keys. Check your internet connection or VPN."
        : dl.message};
}

RepairCheckOutcome RepairCheckGameFolder() {
    std::error_code ec;
    const fs::path pathFile = Data() / L"game-path.txt";
    std::string savedText;
    {
        std::ifstream in(pathFile);
        std::getline(in, savedText);
    }
    while (!savedText.empty() && (savedText.back() == '\r' || savedText.back() == '\n')) savedText.pop_back();
    const fs::path savedPath = savedText.empty() ? fs::path{} : NormalizeGameInstallRoot(fs::u8path(savedText));
    const bool savedValid = !savedPath.empty();

    if (savedValid) {
        return {true, false, "Rocket League folder is valid."};
    }

    const auto epic = DetectEpicInstallRoot();
    const auto steam = DetectSteamInstallRoot();
    const std::optional<fs::path> detected = epic ? epic : steam;

    if (detected) {
        fs::create_directories(pathFile.parent_path(), ec);
        const auto u8 = detected->u8string();
        const std::string text(reinterpret_cast<const char*>(u8.c_str()), u8.size());
        const fs::path tmp = pathFile.wstring() + L".tmp";
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << text;
        out.close();
        if (out && MoveFileExW(tmp.c_str(), pathFile.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return {true, true, "Updated Rocket League folder to " + text};
        }
    }
    return {false, false, "Rocket League folder is invalid. Select your Rocket League folder in Settings."};
}

RepairCheckOutcome RepairCheckSavedState() {
    std::error_code ec;
    const fs::path root = Data();
    const fs::path targets[] = {
        root / L"spawned-local-products.json",
        root / L"title-swaps.json",
        root / L"preferences.json",
        root / L"Appearance" / L"settings.json",
        root / L"Appearance" / L"fake-wallet-balance.json",
    };
    int checked = 0;
    int recovered = 0;
    for (const auto& file : targets) {
        if (!fs::is_regular_file(file, ec)) continue;
        ++checked;
        const JsonHealth health = CheckJsonFileHealth(file);
        if (health != JsonHealth::Corrupt) continue;
        const fs::path bak = fs::path(file.wstring() + L".bak");
        if (fs::is_regular_file(bak, ec) && CheckJsonFileHealth(bak) == JsonHealth::Valid) {
            if (MoveFileExW(bak.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                ++recovered;
                continue;
            }
        }
        const fs::path corrupt = fs::path(file.wstring() + L".corrupt");
        if (MoveFileExW(file.c_str(), corrupt.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            ++recovered;
        }
    }
    // Safely clear stale WatchdogRuntime cache & leftover .tmp/.repairing files when RL is closed.
    if (!GameRunning()) {
        const fs::path watchdogDir = root / L"WatchdogRuntime";
        if (fs::is_directory(watchdogDir, ec)) {
            std::error_code rmEc;
            if (fs::remove_all(watchdogDir, rmEc) > 0 && !rmEc) ++recovered;
        }
        for (const auto& entry : fs::directory_iterator(root, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            const std::wstring name = entry.path().filename().wstring();
            if (name.ends_with(L".tmp") || name.find(L".repairing-") != std::wstring::npos) {
                std::error_code rmEc;
                if (fs::remove(entry.path(), rmEc) && !rmEc) ++recovered;
            }
        }
    }
    if (recovered > 0) {
        return {true, true, "Cleaned/recovered " + std::to_string(recovered) +
            (recovered == 1 ? " stale or corrupted state item." : " stale or corrupted state items.")};
    }
    return {true, false, "All " + std::to_string(checked) + " saved state files are healthy."};
}

namespace {
std::string ProcessNameForPid(DWORD pid) {
    if (pid == 0) return "System";
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return "PID " + std::to_string(pid);
    PROCESSENTRY32W pe{sizeof(pe)};
    std::string result;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == pid) {
                const int len = WideCharToMultiByte(CP_UTF8, 0, pe.szExeFile, -1, nullptr, 0, nullptr, nullptr);
                if (len > 1) {
                    result.resize(static_cast<size_t>(len - 1));
                    WideCharToMultiByte(CP_UTF8, 0, pe.szExeFile, -1, result.data(), len, nullptr, nullptr);
                }
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return result.empty() ? ("PID " + std::to_string(pid)) : result;
}
}  // namespace

RepairCheckOutcome RepairCheckLocalPorts() {
    struct TcpRowOwnerPid {
        DWORD dwState;
        DWORD dwLocalAddr;
        DWORD dwLocalPort;
        DWORD dwRemoteAddr;
        DWORD dwRemotePort;
        DWORD dwOwningPid;
    };
    struct TcpTableOwnerPid {
        DWORD dwNumEntries;
        TcpRowOwnerPid table[1];
    };
    using GetExtendedTcpTableFn = DWORD(WINAPI*)(PVOID, PDWORD, BOOL, ULONG, int, ULONG);
    const HMODULE iphlp = LoadLibraryW(L"iphlpapi.dll");
    if (!iphlp) return {true, false, "Local port check skipped."};
    struct FreeLib { HMODULE m; ~FreeLib() { FreeLibrary(m); } } guard{iphlp};
    const auto fn = reinterpret_cast<GetExtendedTcpTableFn>(GetProcAddress(iphlp, "GetExtendedTcpTable"));
    if (!fn) return {true, false, "Local port check skipped."};

    constexpr ULONG kAfInet = 2;
    constexpr int kTcpTableOwnerPidListener = 3;
    DWORD size = 0;
    fn(nullptr, &size, FALSE, kAfInet, kTcpTableOwnerPidListener, 0);
    if (size == 0) return {true, false, "Required local ports (443, 8025) are free."};

    std::vector<unsigned char> buf(size);
    if (fn(buf.data(), &size, FALSE, kAfInet, kTcpTableOwnerPidListener, 0) != NO_ERROR) {
        return {true, false, "Required local ports (443, 8025) are free."};
    }

    const DWORD selfPid = GetCurrentProcessId();
    const auto* tbl = reinterpret_cast<const TcpTableOwnerPid*>(buf.data());
    for (DWORD i = 0; i < tbl->dwNumEntries; ++i) {
        const auto& row = tbl->table[i];
        const unsigned short port = static_cast<unsigned short>(((row.dwLocalPort & 0xFFu) << 8) | ((row.dwLocalPort >> 8) & 0xFFu));
        if ((port == 443 || port == 8025) && row.dwOwningPid != selfPid && row.dwOwningPid != 0) {
            // RocketSwap's HttpListener on port 8025 runs in kernel-mode http.sys (System / PID 4).
            if (port == 8025 && row.dwOwningPid == 4) continue;
            const std::string proc = ProcessNameForPid(row.dwOwningPid);
            if (_stricmp(proc.c_str(), "RocketSwap.exe") == 0 ||
                _stricmp(proc.c_str(), "RocketSwap.TitleProxyHost.exe") == 0) {
                continue;
            }
            return {false, false,
                "Port " + std::to_string(port) + " is in use by " + proc +
                " (PID " + std::to_string(row.dwOwningPid) + "). Close that app and retry. [RS-H01]"};
        }
    }
    return {true, false, "Required local ports (443, 8025) are free."};
}
}
