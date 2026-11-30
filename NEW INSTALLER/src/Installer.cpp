#include "Installer.h"
#include <winhttp.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <miniz.h>
#include "UpdateSignature.h"
#include "UpdateSignatureTesting.h"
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
// GitHub redirects this to the newest published (non-draft, non-pre-release) package.
constexpr wchar_t LatestPackageUrl[]=L"https://github.com/AC-Storm-YT/RocketSwap_data/releases/latest/download/rocketswap.zip";
// The owner's signature for that package (see src/update/UpdateSignature.h in the app tree).
constexpr wchar_t LatestSignatureUrl[]=L"https://github.com/AC-Storm-YT/RocketSwap_data/releases/latest/download/rocketswap.zip.sig";
constexpr char UnsignedRelease[]="The latest RocketSwap release is not signed (rocketswap.zip.sig is missing), so it was not installed. Please retry later.";
std::wstring Wide(const std::string& s){if(s.empty())return {};int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),nullptr,0);if(!n)throw std::runtime_error("Invalid UTF-8 in package.");std::wstring out(n,0);MultiByteToWideChar(CP_UTF8,0,s.data(),int(s.size()),out.data(),n);return out;}
void Check(std::atomic_bool& cancel){if(cancel.load())throw std::runtime_error("Installation canceled. Your previous installation is unchanged.");}
void WinError(const char* operation){throw std::runtime_error(std::string(operation)+" (Windows error "+std::to_string(GetLastError())+").");}
struct Internet { HINTERNET h{};explicit Internet(HINTERNET value):h(value){if(!h)WinError("Network setup failed");}~Internet(){WinHttpCloseHandle(h);}Internet(const Internet&)=delete; };
fs::path Known(REFKNOWNFOLDERID id){PWSTR p=nullptr;if(FAILED(SHGetKnownFolderPath(id,KF_FLAG_CREATE,nullptr,&p)))throw std::runtime_error("Windows user folder could not be located.");fs::path path(p);CoTaskMemFree(p);return path;}
std::wstring Unique(){GUID id{};if(FAILED(CoCreateGuid(&id)))throw std::runtime_error("Could not create an installation ID.");wchar_t text[40]{};StringFromGUID2(id,text,40);return text;}
bool Reparse(const fs::path& p){DWORD a=GetFileAttributesW(p.c_str());return a!=INVALID_FILE_ATTRIBUTES&&(a&FILE_ATTRIBUTE_REPARSE_POINT);}
void PlainParents(const fs::path& path){for(auto p=fs::absolute(path);!p.empty();){if(Reparse(p))throw std::runtime_error("Installation cannot use a redirected or linked folder.");auto next=p.parent_path();if(next==p)break;p=next;}}
std::wstring Bytes(std::uint64_t n){wchar_t b[64]{};swprintf_s(b,L"%.1f MB",double(n)/1048576);return b;}
std::string Fetch(const std::wstring& url,const fs::path& destination,std::atomic_bool& cancel,const Report& report,const char* notFound=nullptr){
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
    if(status==404&&notFound)throw std::runtime_error(notFound);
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
    std::vector<fs::path> matches;for(const auto& entry:fs::recursive_directory_iterator(root))if(entry.is_regular_file()&&(entry.path().filename()==L"RocketSwap.exe"||entry.path().filename()==L"Rocket Swap.exe"))matches.push_back(entry.path());
    if(matches.size()!=1)throw std::runtime_error("The package must contain exactly one RocketSwap application executable.");
    std::ifstream exe(matches[0],std::ios::binary);char signature[2]{};exe.read(signature,2);if(signature[0]!='M'||signature[1]!='Z')throw std::runtime_error("The RocketSwap application in this package is invalid.");return matches[0];
}
void Shortcut(const fs::path& exe){
    IShellLinkW* link=nullptr;if(FAILED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))))throw std::runtime_error("Could not create the desktop shortcut.");
    link->SetPath(exe.c_str());link->SetWorkingDirectory(exe.parent_path().c_str());link->SetDescription(L"Launch RocketSwap");link->SetIconLocation(exe.c_str(),0);
    IPersistFile* persist=nullptr;HRESULT result=link->QueryInterface(IID_PPV_ARGS(&persist));if(SUCCEEDED(result)){result=persist->Save((Known(FOLDERID_Desktop)/L"Rocket Swap.lnk").c_str(),TRUE);persist->Release();}link->Release();if(FAILED(result))throw std::runtime_error("Installed successfully, but the desktop shortcut could not be saved.");
}
std::string ReadSignature(const fs::path& path){std::ifstream in(path,std::ios::binary);std::string text;if(!in)return text;text.resize(rs::update::kMaxSignatureBytes+1);in.read(text.data(),std::streamsize(text.size()));text.resize(size_t(in.gcount()));return text;}
void Verify(const fs::path& zip,const std::string& signature,const std::vector<std::string_view>& keys,const Report& report){
    report({66,L"Verifying RocketSwap",L"Checking the release signature",L""});
    const auto check=rs::update::VerifyPackageSignature(zip,signature,keys);if(!check.valid)throw std::runtime_error(check.error);
}
Result InstallWithKeys(const fs::path& destination,bool shortcut,std::atomic_bool& cancel,const Report& report,const fs::path& localZip,const std::vector<std::string_view>& keys);
}
fs::path DefaultDestination(){return Known(FOLDERID_RoamingAppData)/L"RocketSwapApp";}
std::wstring ErrorText(const std::exception& e){try{return Wide(e.what());}catch(...){return L"Installation failed. Check folder permissions and retry.";}}
Result Install(const fs::path& destination,bool shortcut,std::atomic_bool& cancel,const Report& report,const fs::path& localZip){return InstallWithKeys(destination,shortcut,cancel,report,localZip,rs::update::EmbeddedPublicKeys());}
namespace {
Result InstallWithKeys(const fs::path& destination,bool shortcut,std::atomic_bool& cancel,const Report& report,const fs::path& localZip,const std::vector<std::string_view>& keys){
    HANDLE lock=CreateMutexW(nullptr,TRUE,L"Local\\RocketSwapInstaller20-install");
    const DWORD lockError=GetLastError();
    if(!lock||lockError==ERROR_ALREADY_EXISTS){if(lock)CloseHandle(lock);throw std::runtime_error("Another RocketSwap installation is already running.");}
    struct LockGuard{HANDLE h;~LockGuard(){ReleaseMutex(h);CloseHandle(h);}} lockGuard{lock};
    const auto target=fs::absolute(destination).lexically_normal();PlainParents(target);fs::create_directories(target.parent_path());
    const auto temp=target.parent_path()/(L".RocketSwap-install-"+Unique());fs::create_directory(temp);
    struct Cleanup {fs::path p;~Cleanup(){std::error_code e;fs::remove_all(p,e);}} cleanup{temp};
    const auto extracted=temp/L"payload";fs::create_directory(extracted);auto zip=localZip;std::string signature;
    if(zip.empty()){
        report({1,L"Checking latest release",L"Connecting to GitHub",L""});
        // The small signature comes first so an unsigned release fails before the large download.
        signature=Fetch(LatestSignatureUrl,{},cancel,report,UnsignedRelease);
        zip=temp/L"rocketswap.zip";Fetch(LatestPackageUrl,zip,cancel,report);
    }else signature=ReadSignature(fs::path(zip)+=L".sig");
    Check(cancel);Verify(zip,signature,keys,report);
    Extract(zip,extracted,cancel,report);const auto exe=Content(extracted),source=exe.parent_path();
    Check(cancel);report({95,L"Installing RocketSwap",L"Finishing the installation. Please keep this window open.",L""});
    const auto backup=target.parent_path()/(L"RocketSwapApp-backup-"+Unique());bool moved=false;
    if(fs::exists(target)){PlainParents(target);std::error_code error;fs::rename(target,backup,error);if(error)throw std::runtime_error("Close RocketSwap and its helpers, then retry. The existing installation was not changed.");moved=true;}
    try{fs::rename(source,target);}catch(...){if(moved){std::error_code error;fs::rename(backup,target,error);if(error)throw std::runtime_error("Installation stopped. Your previous app is preserved in the adjacent RocketSwapApp-backup folder.");}throw;}
    Result result{target/exe.filename(),{}};
    if(shortcut){try{Shortcut(result.executable);}catch(const std::exception& e){result.warning=ErrorText(e);}}
    if(moved)result.warning+=(result.warning.empty()?L"":L" ")+std::wstring(L"Previous installation kept in ")+backup.filename().wstring()+L".";
    report({100,L"RocketSwap is ready",result.warning.empty()?L"Installation complete. You're ready to launch.":result.warning,L"Complete"});return result;
}
}
int SelfTest(const fs::path& base){
    try{fs::create_directories(base);auto root=base/(L"test-"+Unique());fs::create_directory(root);std::atomic_bool cancel=false;auto report=[](Progress){};
        auto make=[&](const fs::path& path,const char* entry){mz_zip_archive z{};FILE* f=nullptr;_wfopen_s(&f,path.c_str(),L"w+b");if(!f||!mz_zip_writer_init_cfile(&z,f,0))throw std::runtime_error("test zip");const char data[]="MZ-test-fixture";bool ok=mz_zip_writer_add_mem(&z,entry,data,sizeof(data),0)&&mz_zip_writer_finalize_archive(&z);mz_zip_writer_end(&z);fclose(f);if(!ok)throw std::runtime_error("test zip");};
        // Packages are signed with a throwaway key; the build's embedded keys must reject it.
        rs::update::testing::EphemeralSigningKey key,other;if(!key.Valid()||!other.Valid())throw std::runtime_error("test signing key");const std::vector<std::string_view> keys{key.PublicKeyHex()};
        auto sign=[](const fs::path& zip,const rs::update::testing::EphemeralSigningKey& by){auto text=by.Sign(zip,"9.9.9");if(text.empty())throw std::runtime_error("test signature");std::ofstream(fs::path(zip)+=L".sig",std::ios::binary)<<text;};
        auto rejects=[&](const fs::path& zip,const std::vector<std::string_view>& with){try{InstallWithKeys(root/L"Installed",false,cancel,report,zip,with);}catch(...){return true;}return false;};
        auto good=root/L"good.zip";make(good,"RocketSwap-Latest/RocketSwap.exe");sign(good,key);auto target=root/L"Installed";
        auto result=InstallWithKeys(target,false,cancel,report,good,keys);if(!fs::exists(result.executable))throw std::runtime_error("fresh install test");
        std::ofstream(target/L"old-marker")<<"old";InstallWithKeys(target,false,cancel,report,good,keys);if(fs::exists(target/L"old-marker"))throw std::runtime_error("update isolation test");
        auto unsignedZip=root/L"unsigned.zip";make(unsignedZip,"RocketSwap.exe");auto tampered=root/L"tampered.zip";make(tampered,"RocketSwap.exe");sign(tampered,key);std::ofstream(tampered,std::ios::binary|std::ios::app)<<"x";
        auto foreign=root/L"foreign.zip";make(foreign,"RocketSwap.exe");sign(foreign,other);std::ofstream(target/L"old-marker")<<"old";
        if(!rejects(unsignedZip,keys)||!rejects(tampered,keys)||!rejects(foreign,keys)||!rejects(good,rs::update::EmbeddedPublicKeys())||!fs::exists(target/L"old-marker"))throw std::runtime_error("signature rejection test");
        auto bad=root/L"bad.zip";make(bad,"../escape.exe");sign(bad,key);bool rejected=rejects(bad,keys);if(!rejected||!fs::exists(target/L"RocketSwap.exe")||fs::exists(root/L"escape.exe"))throw std::runtime_error("zip traversal test");
        for(const auto raw:{"C:/bad.exe","dir/file:stream","dir/CON.txt","dir/../x","dir/x. "}){rejected=false;try{SafeEntry(raw);}catch(...){rejected=true;}if(!rejected)throw std::runtime_error("unsafe path test");}
        cancel=true;rejected=rejects(good,keys);if(!rejected||!fs::exists(target/L"RocketSwap.exe"))throw std::runtime_error("cancel preservation test");
        std::ofstream(base/L"test-results.txt")<<"PASS: fresh install, nested package, update staging, backup preservation, unsigned/tampered/foreign-key/embedded-key signature rejection, ZIP traversal/ADS/device path rejection, cancellation preserves installed app.\n";return 0;
    }catch(const std::exception& e){std::ofstream(base/L"test-results.txt")<<"FAIL: "<<e.what();return 1;}
}
}
