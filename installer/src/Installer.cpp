#include "Installer.h"
#include "update/UpdateSignature.h"
#include <winhttp.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <restartmanager.h>
#include <miniz.h>
#include <fstream>
#include <vector>
#include <set>
#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <cwctype>
#include <cstdio>
#include <memory>

namespace rs {
namespace {
constexpr wchar_t LatestPackageUrl[] = L"https://github.com/AC-Storm-YT/RocketSwap_data/releases/latest/download/rocketswap.zip";
constexpr wchar_t LatestSignatureUrl[] = L"https://github.com/AC-Storm-YT/RocketSwap_data/releases/latest/download/rocketswap.zip.sig";
std::wstring Wide(const std::string& s){if(s.empty())return {};int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),nullptr,0);if(!n)throw std::runtime_error("Invalid UTF-8 in package.");std::wstring out(n,0);MultiByteToWideChar(CP_UTF8,0,s.data(),int(s.size()),out.data(),n);return out;}
void Check(std::atomic_bool& cancel){if(cancel.load())throw std::runtime_error("Installation canceled. Your previous installation is unchanged.");}
void WinError(const char* operation){throw std::runtime_error(std::string(operation)+" (Windows error "+std::to_string(GetLastError())+").");}
struct Internet { HINTERNET h{};explicit Internet(HINTERNET value):h(value){if(!h)WinError("Network setup failed");}~Internet(){WinHttpCloseHandle(h);}Internet(const Internet&)=delete; };
fs::path Known(REFKNOWNFOLDERID id){PWSTR p=nullptr;if(FAILED(SHGetKnownFolderPath(id,KF_FLAG_CREATE,nullptr,&p)))throw std::runtime_error("Windows user folder could not be located.");fs::path path(p);CoTaskMemFree(p);return path;}
std::wstring Unique(){GUID id{};if(FAILED(CoCreateGuid(&id)))throw std::runtime_error("Could not create an installation ID.");wchar_t text[40]{};StringFromGUID2(id,text,40);return text;}
bool Reparse(const fs::path& p){DWORD a=GetFileAttributesW(p.c_str());return a!=INVALID_FILE_ATTRIBUTES&&(a&FILE_ATTRIBUTE_REPARSE_POINT);}
void PlainParents(const fs::path& path){for(auto p=fs::absolute(path);!p.empty();){if(Reparse(p))throw std::runtime_error("Installation cannot use a redirected or linked folder.");auto next=p.parent_path();if(next==p)break;p=next;}}
std::wstring Bytes(std::uint64_t n){wchar_t b[64]{};swprintf_s(b,L"%.1f MB",double(n)/1048576);return b;}
std::string Fetch(const std::wstring& url,const fs::path& destination,std::atomic_bool& cancel,const Report& report){
    URL_COMPONENTS parts{sizeof(parts)};parts.dwHostNameLength=parts.dwUrlPathLength=parts.dwExtraInfoLength=DWORD(-1);
    if(!WinHttpCrackUrl(url.c_str(),0,0,&parts)||parts.nScheme!=INTERNET_SCHEME_HTTPS)throw std::runtime_error("Update URL must use HTTPS.");
    const std::wstring host(parts.lpszHostName,parts.dwHostNameLength),path=std::wstring(parts.lpszUrlPath,parts.dwUrlPathLength)+std::wstring(parts.lpszExtraInfo?parts.lpszExtraInfo:L"",parts.dwExtraInfoLength);
    Internet session(WinHttpOpen(L"RocketSwapInstaller/2.0",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
    WinHttpSetTimeouts(session.h,15000,15000,30000,15000);
    Internet connection(WinHttpConnect(session.h,host.c_str(),parts.nPort,0));
    Internet request(WinHttpOpenRequest(connection.h,L"GET",path.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE));
    DWORD redirects=WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;WinHttpSetOption(request.h,WINHTTP_OPTION_REDIRECT_POLICY,&redirects,sizeof(redirects));
    if(!WinHttpSendRequest(request.h,WINHTTP_NO_ADDITIONAL_HEADERS,0,WINHTTP_NO_REQUEST_DATA,0,0,0)||!WinHttpReceiveResponse(request.h,nullptr))WinError("Could not connect to the update server");
    DWORD status=0,size=sizeof(status);WinHttpQueryHeaders(request.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&size,WINHTTP_NO_HEADER_INDEX);
    if(status!=200)throw std::runtime_error("Update server returned HTTP "+std::to_string(status)+". Please retry later.");
    wchar_t length[64]{};size=sizeof(length);std::uint64_t total=0;
    if(WinHttpQueryHeaders(request.h,WINHTTP_QUERY_CONTENT_LENGTH,WINHTTP_HEADER_NAME_BY_INDEX,length,&size,WINHTTP_NO_HEADER_INDEX))total=_wcstoui64(length,nullptr,10);
    std::ofstream out;if(!destination.empty()){out.open(destination,std::ios::binary|std::ios::trunc);if(!out)throw std::runtime_error("Cannot create the download file.");}
    std::string body;std::vector<char> buffer(128*1024);std::uint64_t received=0;auto start=std::chrono::steady_clock::now(),last=start;
    while(true){Check(cancel);DWORD count=0;if(!WinHttpReadData(request.h,buffer.data(),DWORD(buffer.size()),&count))WinError("Download interrupted");if(!count)break;
        received+=count;if(received>(destination.empty()?4096ULL:16ULL*1024*1024*1024))throw std::runtime_error("Update response exceeds the supported size.");
        if(destination.empty())body.append(buffer.data(),count);else {out.write(buffer.data(),count);if(!out)throw std::runtime_error("Download could not be saved. Check free disk space.");}
        auto now=std::chrono::steady_clock::now();if(now-last>std::chrono::milliseconds(150)){last=now;double elapsed=std::max(.001,std::chrono::duration<double>(now-start).count());wchar_t speed[64];swprintf_s(speed,L"%.1f MB/s",double(received)/1048576/elapsed);
            if(!destination.empty())report({total?int(std::min<std::uint64_t>(65,received*65/total)):5,L"Downloading RocketSwap",Bytes(received)+(total?L" of "+Bytes(total):L" downloaded"),speed});}
    }
    if(total&&total!=received)throw std::runtime_error("The download is incomplete. Retry installation.");
    if(out.is_open()){out.close();if(!out)throw std::runtime_error("Could not finish saving the download.");}return body;
}
fs::path SafeEntry(std::string raw){
    std::replace(raw.begin(),raw.end(),'\\','/');if(raw.empty()||raw.front()=='/'||raw.find(':')!=std::string::npos)throw std::runtime_error("Unsafe package path.");
    fs::path relative(Wide(raw));if(relative.is_absolute()||relative.has_root_name())throw std::runtime_error("Unsafe package path.");
    for(const auto& part:relative){auto name=part.wstring();if(name.empty())continue;if(name==L"."||name==L".."||name.back()==L'.'||name.back()==L' ')throw std::runtime_error("Unsafe package path.");
        for(wchar_t c:name)if(c<32||wcschr(L"<>\"|?*",c))throw std::runtime_error("Invalid package filename.");
        auto base=name.substr(0,name.find('.'));std::transform(base.begin(),base.end(),base.begin(),towupper);
        if(base==L"CON"||base==L"PRN"||base==L"AUX"||base==L"NUL"||(base.size()==4&&(base.starts_with(L"COM")||base.starts_with(L"LPT"))&&base[3]>=L'1'&&base[3]<=L'9'))throw std::runtime_error("Reserved package filename.");
    }return relative;
}
struct Zip {mz_zip_archive archive{};FILE* file{};explicit Zip(const fs::path& p){_wfopen_s(&file,p.c_str(),L"rb");if(!file)throw std::runtime_error("Cannot open the package.");if(!mz_zip_reader_init_cfile(&archive,file,0,0)){fclose(file);file=nullptr;throw std::runtime_error("The package is not a valid ZIP archive.");}}~Zip(){mz_zip_reader_end(&archive);if(file)fclose(file);}};
struct WriteContext {FILE* file;std::atomic_bool* cancel;};
std::string EntryName(mz_zip_archive* z,mz_uint i){const mz_uint n=mz_zip_reader_get_filename(z,i,nullptr,0);if(n<2||n>32768)throw std::runtime_error("Invalid package path length.");std::string s(n,'\0');mz_zip_reader_get_filename(z,i,s.data(),n);s.resize(n-1);return s;}
size_t Write(void* opaque,mz_uint64 offset,const void* data,size_t count){auto& c=*static_cast<WriteContext*>(opaque);if(c.cancel->load()||_fseeki64(c.file,static_cast<__int64>(offset),SEEK_SET))return 0;return fwrite(data,1,count,c.file);}
void Extract(const fs::path& package,const fs::path& root,std::atomic_bool& cancel,const Report& report){
    Zip zip(package);auto& z=zip.archive;const auto count=mz_zip_reader_get_num_files(&z);if(!count||count>150000)throw std::runtime_error("Unexpected number of package entries.");
    std::uint64_t expanded=0;std::set<std::wstring> names;
    for(mz_uint i=0;i<count;++i){mz_zip_archive_file_stat st{};if(!mz_zip_reader_file_stat(&z,i,&st))throw std::runtime_error("Damaged package directory.");auto p=SafeEntry(EntryName(&z,i));auto key=p.wstring();std::transform(key.begin(),key.end(),key.begin(),towlower);if(!names.insert(key).second)throw std::runtime_error("Duplicate package filename.");
        if(((st.m_external_attr>>16)&0170000)==0120000)throw std::runtime_error("Package links are not supported.");
        expanded+=st.m_uncomp_size;if(st.m_uncomp_size>16ULL*1024*1024*1024||expanded>32ULL*1024*1024*1024)throw std::runtime_error("Expanded package is too large.");}
    if(fs::space(root).available<expanded+64*1024*1024)throw std::runtime_error("Not enough free space to install RocketSwap.");
    for(mz_uint i=0;i<count;++i){Check(cancel);mz_zip_archive_file_stat st{};mz_zip_reader_file_stat(&z,i,&st);const auto target=root/SafeEntry(EntryName(&z,i));
        if(mz_zip_reader_is_file_a_directory(&z,i)){fs::create_directories(target);continue;}
        fs::create_directories(target.parent_path());FILE* file=nullptr;_wfopen_s(&file,target.c_str(),L"wb");if(!file)throw std::runtime_error("Cannot extract a package file.");WriteContext writer{file,&cancel};bool ok=mz_zip_reader_extract_to_callback(&z,i,Write,&writer,0)!=0;int closed=fclose(file);Check(cancel);if(!ok||closed)throw std::runtime_error("Package integrity check failed while extracting files.");
        if(i%25==0||i+1==count)report({68+int(25ULL*(i+1)/count),L"Preparing installation",std::to_wstring(i+1)+L" of "+std::to_wstring(count)+L" files",L""});}
}
fs::path Content(const fs::path& root){
    std::vector<fs::path> matches;
    fs::path selected;
    for(const auto& entry:fs::recursive_directory_iterator(root)){
        if(!entry.is_regular_file())continue;
        auto name=entry.path().filename().wstring();std::transform(name.begin(),name.end(),name.begin(),towlower);
        if(name!=L"rocketswap.exe"&&name!=L"rocket swap.exe")continue;
        // Current releases ship the main app and a compatibility launcher together.
        // They form one installation; separate app folders remain ambiguous.
        if(!matches.empty()&&entry.path().parent_path()!=matches.front().parent_path())
            throw std::runtime_error("The package contains multiple RocketSwap installation folders.");
        std::ifstream exe(entry.path(),std::ios::binary);char signature[2]{};exe.read(signature,2);
        if(signature[0]!='M'||signature[1]!='Z')throw std::runtime_error("The RocketSwap application in this package is invalid.");
        matches.push_back(entry.path());
        if(selected.empty()||name==L"rocketswap.exe")selected=entry.path();
    }
    if(selected.empty())throw std::runtime_error("The package does not contain a RocketSwap application executable.");
    return selected;
}
void Shortcut(const fs::path& exe){
    IShellLinkW* link=nullptr;if(FAILED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))))throw std::runtime_error("Could not create the desktop shortcut.");
    link->SetPath(exe.c_str());link->SetWorkingDirectory(exe.parent_path().c_str());link->SetDescription(L"Launch RocketSwap");link->SetIconLocation(exe.c_str(),0);
    IPersistFile* persist=nullptr;HRESULT result=link->QueryInterface(IID_PPV_ARGS(&persist));if(SUCCEEDED(result)){result=persist->Save((Known(FOLDERID_Desktop)/L"Rocket Swap.lnk").c_str(),TRUE);persist->Release();}link->Release();if(FAILED(result))throw std::runtime_error("Installed successfully, but the desktop shortcut could not be saved.");
}

// ---- Replacing an existing installation ------------------------------------
// The previous app folder is moved aside in one step when Windows allows it.
// Windows refuses to rename a folder while anything inside it is open: security
// software scanning a file, a File Explorer window, a helper still closing.
// Setup retries, then moves the entries one by one, which Windows allows in most
// of those cases. Every move is recorded so a failure restores the previous
// installation exactly, and the message names what is in the way.
std::string Narrow(const std::wstring& s){if(s.empty())return {};int n=WideCharToMultiByte(CP_UTF8,0,s.data(),int(s.size()),nullptr,0,nullptr,nullptr);std::string out(n,'\0');WideCharToMultiByte(CP_UTF8,0,s.data(),int(s.size()),out.data(),n,nullptr,nullptr);return out;}
std::wstring Lower(std::wstring s){std::transform(s.begin(),s.end(),s.begin(),towlower);return s;}
std::wstring Join(const std::vector<std::wstring>& items){std::wstring out;for(size_t i=0;i<items.size();++i)out+=(i?(i+1==items.size()?L" and ":L", "):L"")+items[i];return out;}
bool Locked(DWORD e){return e==ERROR_ACCESS_DENIED||e==ERROR_SHARING_VIOLATION||e==ERROR_LOCK_VIOLATION||e==ERROR_USER_MAPPED_FILE;}
DWORD MoveRetry(const fs::path& from,const fs::path& to,int attempts,std::atomic_bool* cancel=nullptr){
    for(int i=0;;++i){if(MoveFileExW(from.c_str(),to.c_str(),0))return ERROR_SUCCESS;const DWORD e=GetLastError();
        if(!Locked(e)||i+1>=attempts||(cancel&&cancel->load()))return e;Sleep(500);}
}
struct MoveFailure{DWORD error;fs::path path;};
using Moves=std::vector<std::pair<fs::path,fs::path>>;
// Moves every entry of `from` into `to`, descending into folders that cannot be
// moved whole (or already exist there). Only empty folders stay behind.
void MoveContents(const fs::path& from,const fs::path& to,Moves& moves){
    std::error_code ec;fs::create_directory(to,ec);if(ec&&!fs::is_directory(to))throw MoveFailure{DWORD(ec.value()),to};
    std::vector<fs::path> entries;for(const auto& entry:fs::directory_iterator(from))entries.push_back(entry.path());
    for(const auto& entry:entries){const auto destination=to/entry.filename();const DWORD error=MoveRetry(entry,destination,3);
        if(!error){moves.push_back({entry,destination});continue;}
        if(fs::is_directory(entry)&&!Reparse(entry)){MoveContents(entry,destination,moves);continue;}
        throw MoveFailure{error,entry};}
}
bool Undo(Moves& moves){bool ok=true;for(auto it=moves.rbegin();it!=moves.rend();++it){std::error_code ec;fs::create_directories(it->first.parent_path(),ec);
    if(MoveRetry(it->second,it->first,6))ok=false;}moves.clear();return ok;}
std::vector<std::pair<DWORD,std::wstring>> RunningFrom(const fs::path& folder){
    std::vector<std::pair<DWORD,std::wstring>> found;const auto prefix=Lower(folder.wstring())+L"\\";
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);if(snapshot==INVALID_HANDLE_VALUE)return found;
    PROCESSENTRY32W entry{sizeof(entry)};
    if(Process32FirstW(snapshot,&entry))do{HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,entry.th32ProcessID);if(!process)continue;
        wchar_t image[32768]{};DWORD size=32768;if(QueryFullProcessImageNameW(process,0,image,&size)&&Lower(image).starts_with(prefix))found.push_back({entry.th32ProcessID,entry.szExeFile});
        CloseHandle(process);}while(Process32NextW(snapshot,&entry));
    CloseHandle(snapshot);return found;
}
bool GameRunning(){HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);if(snapshot==INVALID_HANDLE_VALUE)return false;
    PROCESSENTRY32W entry{sizeof(entry)};bool found=false;if(Process32FirstW(snapshot,&entry))do{if(_wcsicmp(entry.szExeFile,L"RocketLeague.exe")==0){found=true;break;}}while(Process32NextW(snapshot,&entry));
    CloseHandle(snapshot);return found;}
// Programs Windows reports as holding the file open (Restart Manager).
std::vector<std::wstring> Holders(const fs::path& file){
    std::vector<std::wstring> names;DWORD session=0;wchar_t key[CCH_RM_SESSION_KEY+1]{};
    if(fs::is_directory(file)||RmStartSession(&session,0,key)!=ERROR_SUCCESS)return names;
    const std::wstring path=file.wstring();LPCWSTR files[]{path.c_str()};
    if(RmRegisterResources(session,1,files,0,nullptr,0,nullptr)==ERROR_SUCCESS){UINT needed=0,count=0;DWORD reasons=0;std::vector<RM_PROCESS_INFO> info;
        DWORD status=RmGetList(session,&needed,&count,nullptr,&reasons);
        if(status==ERROR_MORE_DATA){info.resize(needed);count=needed;status=RmGetList(session,&needed,&count,info.data(),&reasons);}
        if(status==ERROR_SUCCESS)for(UINT i=0;i<count;++i){std::wstring name=info[i].strAppName;
            if(info[i].Process.dwProcessId!=GetCurrentProcessId()&&!name.empty()&&std::find(names.begin(),names.end(),name)==names.end())names.push_back(name);}}
    RmEndSession(session);return names;
}
std::runtime_error Blocked(const MoveFailure& failure,const fs::path& root){
    std::error_code ec;auto shown=failure.path.lexically_relative(root);if(shown.empty()||shown.native().starts_with(L".."))shown=failure.path.filename();
    const std::string code=" (Windows error "+std::to_string(failure.error)+": "+Narrow(shown.wstring())+")";
    const auto holders=Holders(failure.path);
    if(!holders.empty())return std::runtime_error("Setup could not replace RocketSwap because "+Narrow(Join(holders))+
        " is using its files. Close it, or add an exclusion for the RocketSwapApp folder in your antivirus, then retry. The existing installation was not changed."+code);
    return std::runtime_error("Setup could not replace RocketSwap because its folder is in use. Close any File Explorer windows showing the RocketSwap folder and allow RocketSwap in your antivirus, then retry. The existing installation was not changed."+code);
}
// RocketSwap's helpers run from inside the app folder. They finish on their own
// shortly after RocketSwap closes, but stay open while Rocket League runs so they
// can restore game files afterwards. They are never forced closed: some of them
// change Windows proxy settings and must clean up themselves.
void WaitForHelpers(const fs::path& target,std::atomic_bool& cancel,const Report& report){
    for(int i=0;i<120;++i){const auto running=RunningFrom(target);if(running.empty())return;Check(cancel);
        std::vector<std::wstring> names;for(const auto& [id,name]:running)if(std::find(names.begin(),names.end(),name)==names.end())names.push_back(name);
        if(GameRunning())throw std::runtime_error("Close Rocket League, then retry. RocketSwap's helpers ("+Narrow(Join(names))+") stay open while the game runs so they can restore your game files. The existing installation was not changed.");
        if(i==119)throw std::runtime_error("Close RocketSwap ("+Narrow(Join(names))+" is still running), then retry. The existing installation was not changed.");
        report({95,L"Waiting for RocketSwap to close",Join(names)+L" is still finishing up.",L""});Sleep(500);}
}
// A damaged installation may still have the updater or bundled tools.
bool HasInstallMarker(const fs::path& folder){
    std::error_code ec;
    for(const auto name:{L"RocketSwap.exe",L"Rocket Swap.exe",L"RocketSwap.UpdateBootstrap.exe"}){
        const auto file=folder/name;
        if(!Reparse(file)&&fs::is_regular_file(file,ec))return true;
    }
    const auto assets=folder/L"assets",tools=assets/L"tools";
    return !Reparse(assets)&&!Reparse(tools)&&fs::is_directory(tools,ec);
}
void ValidateTarget(const fs::path& target){
    PlainParents(target);
    if(fs::exists(target)&&(!fs::is_directory(target)||(!fs::is_empty(target)&&!HasInstallMarker(target))))
        throw std::runtime_error("RocketSwapApp contains unrelated files. Browse to another folder.");
}
void PruneBackups(const fs::path& parent,const fs::path& keep){
    std::error_code ec;std::vector<fs::path> old;
    for(const auto& entry:fs::directory_iterator(parent,ec)){const auto name=entry.path().filename().wstring();
        GUID id{};
        if(name.starts_with(L"RocketSwapApp-backup-{")&&name.ends_with(L"}")&&
           SUCCEEDED(IIDFromString(name.c_str()+name.find(L'{'),&id))&&entry.path()!=keep&&
           entry.is_directory(ec)&&!Reparse(entry.path())&&HasInstallMarker(entry.path()))old.push_back(entry.path());}
    for(const auto& path:old)fs::remove_all(path,ec);
}
std::wstring FileVersion(const fs::path& exe){
    DWORD handle=0;const DWORD size=GetFileVersionInfoSizeW(exe.c_str(),&handle);
    if(!size)return {};
    std::vector<BYTE> buf(size);
    if(!GetFileVersionInfoW(exe.c_str(),0,size,buf.data()))return {};
    VS_FIXEDFILEINFO* info=nullptr;UINT len=0;
    if(!VerQueryValueW(buf.data(),L"\\",&reinterpret_cast<void*&>(info),&len)||!info||len<sizeof(VS_FIXEDFILEINFO))return {};
    const unsigned maj=HIWORD(info->dwFileVersionMS),min=LOWORD(info->dwFileVersionMS),pat=HIWORD(info->dwFileVersionLS);
    if(!maj&&!min&&!pat)return {};
    return std::to_wstring(maj)+L"."+std::to_wstring(min)+L"."+std::to_wstring(pat);
}
}
fs::path DefaultDestination(){return Known(FOLDERID_RoamingAppData)/L"RocketSwapApp";}
fs::path DestinationForFolder(const fs::path& folder){
    return _wcsicmp(folder.filename().c_str(),L"RocketSwapApp")==0 ? folder : folder/L"RocketSwapApp";
}
constexpr wchar_t SetupKey[]=L"Software\\RocketSwap\\Setup";
static fs::path ReadDestination(const wchar_t* key){
    wchar_t saved[32768]{};
    DWORD bytes=sizeof(saved);
    if(RegGetValueW(HKEY_CURRENT_USER,key,L"InstallLocation",RRF_RT_REG_SZ,nullptr,saved,&bytes)==ERROR_SUCCESS){
        fs::path target(saved);
        if(target.is_absolute()&&DestinationForFolder(target)==target)return target;
    }
    return DefaultDestination();
}
static bool WriteDestination(const wchar_t* key,const fs::path& target){
    return RegSetKeyValueW(HKEY_CURRENT_USER,key,L"InstallLocation",REG_SZ,target.c_str(),
                          DWORD((target.native().size()+1)*sizeof(wchar_t)))==ERROR_SUCCESS;
}
fs::path InitialDestination(){return ReadDestination(SetupKey);}
bool RememberDestination(const fs::path& target){return WriteDestination(SetupKey,target);}
ExistingInstall DetectExisting(const fs::path& destination){
    ExistingInstall out;
    std::error_code ec;
    const auto root=fs::absolute(destination,ec).lexically_normal();
    if(ec||!fs::is_directory(root,ec)||Reparse(root))return out;
    for(const wchar_t* name:{L"RocketSwap.exe",L"Rocket Swap.exe"}){
        const auto candidate=root/name;
        if(!fs::is_regular_file(candidate,ec)||Reparse(candidate))continue;
        std::ifstream f(candidate,std::ios::binary);char sig[2]{};f.read(sig,2);
        if(sig[0]!='M'||sig[1]!='Z')continue;
        out.found=true;out.executable=candidate;out.version=FileVersion(candidate);
        out.running=!RunningFrom(root).empty();
        break;
    }
    return out;
}
std::wstring ErrorText(const std::exception& e){try{return Wide(e.what());}catch(...){return L"Installation failed. Check folder permissions and retry.";}}
Result Install(const fs::path& destination,bool shortcut,std::atomic_bool& cancel,const Report& report,const fs::path& localZip){
    HANDLE lock=CreateMutexW(nullptr,TRUE,L"Local\\RocketSwapInstaller20-install");
    const DWORD lockError=GetLastError();
    if(!lock||lockError==ERROR_ALREADY_EXISTS){if(lock)CloseHandle(lock);throw std::runtime_error("Another RocketSwap installation is already running.");}
    struct LockGuard{HANDLE h;~LockGuard(){ReleaseMutex(h);CloseHandle(h);}} lockGuard{lock};
    const auto target=fs::absolute(destination).lexically_normal();ValidateTarget(target);fs::create_directories(target.parent_path());
    const auto temp=target.parent_path()/(L".RocketSwap-install-"+Unique());fs::create_directory(temp);
    struct Cleanup {fs::path p;~Cleanup(){std::error_code e;fs::remove_all(p,e);}} cleanup{temp};
    const auto extracted=temp/L"payload";fs::create_directory(extracted);auto zip=localZip;
    if(zip.empty()){
        report({1,L"Downloading RocketSwap",L"Connecting to the release server",L""});
        zip=temp/L"rocketswap.zip";Fetch(LatestPackageUrl,zip,cancel,report);
        Check(cancel);report({68,L"Verifying download",L"Checking the release signature.",L""});
        const auto signature=Fetch(LatestSignatureUrl,{},cancel,report);
        const auto verified=rs::update::VerifyPackageSignature(zip,signature);
        if(!verified.valid)throw std::runtime_error(verified.error.empty()?"The downloaded RocketSwap package failed signature verification.":verified.error);
    }
    Extract(zip,extracted,cancel,report);const auto exe=Content(extracted),source=exe.parent_path();
    Check(cancel);report({95,L"Installing RocketSwap",L"Finishing the installation. Please keep this window open.",L""});
    const auto backup=target.parent_path()/(L"RocketSwapApp-backup-"+Unique());bool moved=false,partial=false;Moves previous;
    if(fs::exists(target)){ValidateTarget(target);WaitForHelpers(target,cancel,report);
        const DWORD error=MoveRetry(target,backup,20,&cancel);
        if(!error)moved=true;
        else{Check(cancel);if(!Locked(error))throw Blocked({error,target},target.parent_path());
            report({95,L"Installing RocketSwap",L"Some files are in use. Replacing them one by one.",L""});
            try{MoveContents(target,backup,previous);}
            catch(const MoveFailure& failure){const bool restored=Undo(previous);std::error_code ec;if(restored)fs::remove_all(backup,ec);
                if(!restored)throw std::runtime_error("Installation stopped. Some previous files remain in "+Narrow(backup.filename().wstring())+" beside the RocketSwapApp folder.");
                throw Blocked(failure,target);}
            moved=partial=true;}
    }
    try{
        if(!partial)fs::rename(source,target);
        else{Moves added;try{MoveContents(source,target,added);}catch(const MoveFailure& failure){Undo(added);throw Blocked(failure,source);}}
    }catch(...){if(moved){bool restored=true;std::error_code error;
            if(partial){restored=Undo(previous);if(restored)fs::remove_all(backup,error);}
            else{fs::rename(backup,target,error);restored=!error;}
            if(!restored)throw std::runtime_error("Installation stopped. Your previous app is preserved in the adjacent RocketSwapApp-backup folder.");}throw;}
    if(moved)PruneBackups(target.parent_path(),backup);
    Result result{target/exe.filename(),{}};
    if(shortcut){try{Shortcut(result.executable);}catch(const std::exception& e){result.warning=ErrorText(e);}}
    if(moved)result.warning+=(result.warning.empty()?L"":L" ")+std::wstring(L"Previous installation kept in ")+backup.filename().wstring()+L".";
    report({100,L"RocketSwap is ready",result.warning.empty()?L"Installation complete. You're ready to launch.":result.warning,L"Complete"});return result;
}
int SelfTest(const fs::path& base){
    try{fs::create_directories(base);auto root=base/(L"test-"+Unique());fs::create_directory(root);std::atomic_bool cancel=false;auto report=[](Progress){};
        auto make=[&](const fs::path& path,const char* entry,const char* second=nullptr){mz_zip_archive z{};FILE* f=nullptr;_wfopen_s(&f,path.c_str(),L"w+b");if(!f||!mz_zip_writer_init_cfile(&z,f,0))throw std::runtime_error("test zip");const char data[]="MZ-test-fixture";bool ok=mz_zip_writer_add_mem(&z,entry,data,sizeof(data),0)!=0;if(second)ok=ok&&mz_zip_writer_add_mem(&z,second,data,sizeof(data),0);ok=ok&&mz_zip_writer_finalize_archive(&z);mz_zip_writer_end(&z);fclose(f);if(!ok)throw std::runtime_error("test zip");};
        auto good=root/L"good.zip";make(good,"RocketSwap-Latest/RocketSwap.exe");
        auto target=DestinationForFolder(root);
        if(target!=root/L"RocketSwapApp"||DestinationForFolder(target)!=target)throw std::runtime_error("folder selection test");
        if(DetectExisting(target).found)throw std::runtime_error("missing install detection test");
        const auto testKey=L"Software\\RocketSwapSetupTest-"+Unique();
        const auto custom=fs::absolute(DestinationForFolder(root/L"Other games"));
        const bool saved=WriteDestination(testKey.c_str(),custom)&&ReadDestination(testKey.c_str())==custom;
        const bool invalid=WriteDestination(testKey.c_str(),L"relative")&&ReadDestination(testKey.c_str())==DefaultDestination();
        RegDeleteKeyW(HKEY_CURRENT_USER,testKey.c_str());
        if(!saved||!invalid)throw std::runtime_error("remembered install folder test");
        auto occupied=DestinationForFolder(root/L"Other games");
        fs::create_directories(occupied);std::ofstream(occupied/L"keep.txt")<<"keep";
        bool blocked=false;try{Install(occupied,false,cancel,report,good);}catch(...){blocked=true;}
        if(!blocked||!fs::exists(occupied/L"keep.txt"))throw std::runtime_error("occupied folder test");
        auto result=Install(target,false,cancel,report,good);if(!fs::exists(result.executable))throw std::runtime_error("fresh install test");
        auto detected=DetectExisting(target);if(!detected.found||detected.executable.filename()!=L"RocketSwap.exe")throw std::runtime_error("existing install detection test");
        // Repair with each marker alone. The following update must prune the damaged backup.
        fs::remove(target/L"RocketSwap.exe");
        std::ofstream(target/L"RocketSwap.UpdateBootstrap.exe")<<"updater";
        Install(target,false,cancel,report,good);
        if(!fs::is_regular_file(target/L"RocketSwap.exe"))throw std::runtime_error("repair from updater test");
        fs::remove(target/L"RocketSwap.exe");
        fs::create_directories(target/L"assets"/L"tools");
        Install(target,false,cancel,report,good);
        if(!fs::is_regular_file(target/L"RocketSwap.exe"))throw std::runtime_error("repair from tools test");
        std::ofstream(target/L"old-marker")<<"old";Install(target,false,cancel,report,good);if(fs::exists(target/L"old-marker"))throw std::runtime_error("update isolation test");
        auto dual=root/L"dual.zip";make(dual,"RocketSwap-Latest/Rocket Swap.exe","RocketSwap-Latest/RocketSwap.exe");
        result=Install(target,false,cancel,report,dual);
        if(result.executable.filename()!=L"RocketSwap.exe"||!fs::exists(target/L"Rocket Swap.exe"))throw std::runtime_error("dual launcher package test");
        auto legacy=root/L"legacy.zip";make(legacy,"Rocket Swap.exe");
        auto legacyResult=Install(root/L"Legacy",false,cancel,report,legacy);
        if(legacyResult.executable.filename()!=L"Rocket Swap.exe")throw std::runtime_error("legacy launcher package test");
        auto ambiguous=root/L"ambiguous.zip";make(ambiguous,"one/RocketSwap.exe","two/Rocket Swap.exe");
        bool ambiguousRejected=false;try{Install(target,false,cancel,report,ambiguous);}catch(...){ambiguousRejected=true;}
        if(!ambiguousRejected||!fs::exists(target/L"RocketSwap.exe")||!fs::exists(target/L"Rocket Swap.exe"))throw std::runtime_error("ambiguous package preservation test");
        auto bad=root/L"bad.zip";make(bad,"../escape.exe");bool rejected=false;try{Install(target,false,cancel,report,bad);}catch(...){rejected=true;}if(!rejected||!fs::exists(target/L"RocketSwap.exe")||fs::exists(root/L"escape.exe"))throw std::runtime_error("zip traversal test");
        for(const auto raw:{"C:/bad.exe","dir/file:stream","dir/CON.txt","dir/../x","dir/x. "}){rejected=false;try{SafeEntry(raw);}catch(...){rejected=true;}if(!rejected)throw std::runtime_error("unsafe path test");}
        cancel=true;rejected=false;try{Install(target,false,cancel,report,good);}catch(...){rejected=true;}if(!rejected||!fs::exists(target/L"RocketSwap.exe"))throw std::runtime_error("cancel preservation test");
        cancel=false;
        auto backups=[&]{std::vector<fs::path> found;for(const auto& entry:fs::directory_iterator(root))if(entry.path().filename().wstring().starts_with(L"RocketSwapApp-backup-"))found.push_back(entry.path());return found;};
        // A file open in another program that still allows deletion (antivirus
        // scanning, a viewer): the folder cannot move whole, so entries move one by one.
        const auto tools=target/L"assets"/L"tools";fs::create_directories(tools);std::ofstream(tools/L"held.txt")<<"old";std::ofstream(target/L"old-marker")<<"old";
        HANDLE held=CreateFileW((tools/L"held.txt").c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
        if(held==INVALID_HANDLE_VALUE)throw std::runtime_error("held file fixture");
        try{result=Install(target,false,cancel,report,good);}catch(...){CloseHandle(held);throw;}CloseHandle(held);
        if(!fs::exists(result.executable)||fs::exists(target/L"old-marker")||fs::exists(tools/L"held.txt"))throw std::runtime_error("in-use file replacement test");
        auto kept=backups();if(kept.size()!=1||!fs::exists(kept.front()/L"assets"/L"tools"/L"held.txt")||!fs::exists(kept.front()/L"old-marker"))throw std::runtime_error("one backup kept with the in-use file test");
        // A file open without delete sharing cannot move: the install stops, the
        // previous files are put back, and the message gives the cause and file.
        std::ofstream(target/L"old-marker")<<"old";
        HANDLE locked=CreateFileW((target/L"old-marker").c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
        if(locked==INVALID_HANDLE_VALUE)throw std::runtime_error("locked file fixture");
        std::wstring message;try{Install(target,false,cancel,report,dual);}catch(const std::exception& e){message=ErrorText(e);}CloseHandle(locked);
        if(message.find(L"Windows error 32: old-marker")==std::wstring::npos||message.find(L"File Explorer")==std::wstring::npos||
           !fs::exists(target/L"old-marker")||!fs::exists(target/L"RocketSwap.exe")||fs::exists(target/L"Rocket Swap.exe"))
            throw std::runtime_error("locked file restore test: "+Narrow(message));
        if(backups().size()!=1)throw std::runtime_error("failed install leaves no extra backup test");
        // Repeated updates keep only the newest backup.
        Install(target,false,cancel,report,good);Install(target,false,cancel,report,good);
        if(backups().size()!=1)throw std::runtime_error("backup pruning test");
        std::ofstream(base/L"test-results.txt")<<"PASS: fresh install, nested package, dual launcher release selects main app and preserves compatibility launcher, legacy launcher, ambiguous folders rejected without changing installed app, update staging, backup preservation, ZIP traversal/ADS/device path rejection, cancellation preserves installed app, in-use files replaced one by one, locked file restores the previous app with its cause, only the newest backup kept.\n";return 0;
    }catch(const std::exception& e){std::ofstream(base/L"test-results.txt")<<"FAIL: "<<e.what();return 1;}
}
}
