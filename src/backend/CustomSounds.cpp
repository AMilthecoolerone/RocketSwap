#include "backend/CustomSounds.h"
#include "backend/CustomSoundBank.h"
#include <windows.h>
#include <tlhelp32.h>
#include <mmsystem.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <bcrypt.h>
#include <nlohmann/json.hpp>
#include <fstream>
#include <cmath>
#include <mutex>
#include <algorithm>
#include <cwctype>
#include <chrono>

namespace rs::backend::sounds {
namespace {
using Json=nlohmann::json;
using Microsoft::WRL::ComPtr;
namespace fs=std::filesystem;
std::mutex operations;
fs::path Folder() {
    wchar_t value[32768]{};
    if(!GetEnvironmentVariableW(L"LOCALAPPDATA",value,32768))throw std::runtime_error("Your local settings folder is unavailable.");
    return fs::path(value)/L"RocketSwapRS"/L"custom-sounds";
}
void Check(HRESULT hr,const char* message) { if(FAILED(hr))throw std::runtime_error(message); }
Bytes Read(const fs::path& file,size_t limit=128*1024*1024) {
    std::ifstream in(file,std::ios::binary|std::ios::ate);
    if(!in)throw std::runtime_error("The sound file could not be opened.");
    const auto length=in.tellg();
    if(length<0 || (size_t)length>limit)throw std::runtime_error("This sound file is too large.");
    Bytes bytes((size_t)length);in.seekg(0);in.read((char*)bytes.data(),bytes.size());
    if(!in)throw std::runtime_error("The sound file could not be read.");return bytes;
}
void Write(const fs::path& file,const Bytes& bytes) {
    fs::create_directories(file.parent_path());
    const auto temporary=fs::path(file.wstring()+L".rs-sound-stage");
    std::ofstream out(temporary,std::ios::binary);out.write((const char*)bytes.data(),bytes.size());out.close();
    if(!out || !MoveFileExW(temporary.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
        throw std::runtime_error("Could not save the sound file. Close Rocket League and check the folder permissions.");
}
std::string Hash(const Bytes& bytes) {
    BCRYPT_ALG_HANDLE alg=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;unsigned char digest[32]{};
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)throw std::runtime_error("Could not verify the audio backup.");
    const auto created=BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0);
    bool success=created>=0 && BCryptHashData(hash,const_cast<PUCHAR>(bytes.data()),(ULONG)bytes.size(),0)>=0 && BCryptFinishHash(hash,digest,32,0)>=0;
    if(hash)BCryptDestroyHash(hash);BCryptCloseAlgorithmProvider(alg,0);
    if(!success)throw std::runtime_error("Could not verify the audio backup.");
    static const char hex[]="0123456789abcdef";std::string out;
    for(auto b:digest){out+=hex[b>>4];out+=hex[b&15];}return out;
}
fs::path ClipPath(const Clip& c) {
    const auto name=fs::u8path(c.file);
    if(c.file.empty() || name.has_parent_path() || name.extension()!=L".wav")throw std::runtime_error("Upload an MP3 first.");
    return Folder()/name;
}
std::string Utf8(const std::wstring& w) {
    const auto n=WideCharToMultiByte(CP_UTF8,0,w.data(),(int)w.size(),nullptr,0,nullptr,nullptr);
    std::string s(n,'\0');WideCharToMultiByte(CP_UTF8,0,w.data(),(int)w.size(),s.data(),n,nullptr,nullptr);return s;
}
bool Running() {
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    if(snapshot==INVALID_HANDLE_VALUE)return true;
    PROCESSENTRY32W process{sizeof(process)};bool found=false;
    if(Process32FirstW(snapshot,&process))do{if(!_wcsicmp(process.szExeFile,L"RocketLeague.exe")){found=true;break;}}while(Process32NextW(snapshot,&process));
    CloseHandle(snapshot);return found;
}
struct Audio { unsigned rate=0,channels=0;Bytes data; };
Bytes Wave(const Audio& a,bool wwise=false) {
    Bytes format;
    auto word=[&](unsigned n){format.push_back((unsigned char)n);format.push_back((unsigned char)(n>>8));};
    word(wwise?0xfffe:1);word(a.channels);Add(format,a.rate);Add(format,a.rate*a.channels*2);word(a.channels*2);word(16);
    if(wwise){word(6);word(16);Add(format,((a.channels==1?4:3)<<12)|0x100|a.channels);}
    Bytes result={'R','I','F','F'};Add(result,0);result.insert(result.end(),{'W','A','V','E'});
    const auto body=Join({{"fmt ",format},{"data",a.data}});result.insert(result.end(),body.begin(),body.end());Put(result,4,(unsigned)result.size()-8);return result;
}
Audio Decode(const fs::path& file) {
    const auto com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    struct ComEnd { HRESULT result;~ComEnd(){if(SUCCEEDED(result))CoUninitialize();} } comEnd{com};
    Check(MFStartup(MF_VERSION),"Windows audio support is unavailable. Install the Media Feature Pack if using Windows N.");
    struct MfEnd {~MfEnd(){MFShutdown();}} mfEnd;
    ComPtr<IMFSourceReader> reader;
    Check(MFCreateSourceReaderFromURL(file.c_str(),nullptr,&reader),"This MP3 could not be opened. Try a different MP3 file.");
    Check(reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS),FALSE),"The audio stream could not be selected.");
    Check(reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM),TRUE),"This file has no audio stream.");
    ComPtr<IMFMediaType> type;Check(MFCreateMediaType(&type),"The audio decoder could not start.");
    type->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Audio);type->SetGUID(MF_MT_SUBTYPE,MFAudioFormat_PCM);type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE,16);
    Check(reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM),nullptr,type.Get()),"This MP3 format could not be decoded.");
    Check(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM),&type),"The audio format could not be read.");
    Audio audio;UINT32 bits=0;
    type->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND,&audio.rate);type->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS,&audio.channels);type->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE,&bits);
    if(bits!=16 || audio.rate<8000 || audio.rate>96000 || audio.channels<1 || audio.channels>2)throw std::runtime_error("Use a mono or stereo MP3 with a standard sample rate.");
    for(;;) {
        DWORD flags=0;ComPtr<IMFSample> sample;
        Check(reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM),0,nullptr,&flags,nullptr,&sample),"The MP3 could not be decoded completely.");
        if(flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)throw std::runtime_error("This MP3 changes audio format. Try a different file.");
        if(sample) {
            ComPtr<IMFMediaBuffer> buffer;Check(sample->ConvertToContiguousBuffer(&buffer),"The MP3 audio could not be read.");
            BYTE* bytes=nullptr;DWORD length=0;Check(buffer->Lock(&bytes,nullptr,&length),"The MP3 audio could not be read.");
            if(audio.data.size()+length>40*1024*1024 || audio.data.size()+length>audio.rate*audio.channels*2ull*180) { buffer->Unlock();throw std::runtime_error("Choose an MP3 no longer than 3 minutes."); }
            audio.data.insert(audio.data.end(),bytes,bytes+length);buffer->Unlock();
        }
        if(flags & MF_SOURCE_READERF_ENDOFSTREAM)break;
    }
    if(audio.data.empty())throw std::runtime_error("This MP3 contains no playable audio.");return audio;
}
Audio Trim(const Clip& clip) {
    const auto wave=Read(ClipPath(clip),40*1024*1024+128);
    if(wave.size()<44 || std::memcmp(wave.data(),"RIFF",4) || std::memcmp(wave.data()+8,"WAVE",4))throw std::runtime_error("The imported sound is damaged. Upload it again.");
    const auto chunks=Chunks(Bytes(wave.begin()+12,wave.end()));Audio audio;Bytes data;
    for(const auto& c:chunks) {
        if(c.tag=="fmt ") {
            if(c.data.size()!=16 || c.data[0]!=1 || c.data[14]!=16)throw std::runtime_error("The imported sound format is not supported.");
            audio.channels=c.data[2];audio.rate=U32(c.data,4);
        } else if(c.tag=="data")data=c.data;
    }
    if(audio.channels<1 || audio.channels>2 || audio.rate<8000 || audio.rate>96000)throw std::runtime_error("The imported sound is damaged. Upload it again.");
    const auto duration=(float)data.size()/(audio.rate*audio.channels*2);
    if(!std::isfinite(clip.start) || !std::isfinite(clip.end) || !std::isfinite(clip.volume) || clip.start<0 || clip.end>duration+.02f || clip.end-clip.start<.0499f || clip.end-clip.start>30.01f || clip.volume<0 || clip.volume>1)
        throw std::runtime_error("Choose a sound segment between 0.05 and 30 seconds.");
    const size_t align=audio.channels*2;
    const size_t start=(size_t)(clip.start*audio.rate)*align,end=std::min(data.size(),(size_t)(clip.end*audio.rate)*align);
    if(end<=start || start>=data.size())throw std::runtime_error("The selected sound segment is empty.");
    audio.data.assign(data.begin()+start,data.begin()+end);
    // Short fades prevent clicks at edited boundaries; preview and game use these same samples.
    const size_t frames=audio.data.size()/align,fade=std::min<size_t>(frames/2,audio.rate/200);
    for(size_t frame=0;frame<frames;++frame) {
        const float edge=fade?std::min(1.f,(float)std::min(frame,frames-1-frame)/(float)fade):1;
        for(unsigned c=0;c<audio.channels;++c) {
            const size_t pos=frame*align+c*2;short value;std::memcpy(&value,audio.data.data()+pos,2);
            value=(short)(value*clip.volume*edge);std::memcpy(audio.data.data()+pos,&value,2);
        }
    } return audio;
}
// A separate PCM voice keeps hit playback independent of the preview sound.
class CrossbarPlayer {
    std::mutex mutex_;
    HWAVEOUT device_=nullptr;
    WAVEHDR header_{};
    Audio audio_;
    bool prepared_=false;
    std::string lastPacket_;
    std::chrono::steady_clock::time_point lastHit_{};
    void Close() {
        if(device_) {
            waveOutReset(device_);
            if(prepared_)waveOutUnprepareHeader(device_,&header_,sizeof(header_));
            waveOutClose(device_);
        }
        device_=nullptr;prepared_=false;header_={};audio_={};lastPacket_.clear();lastHit_={};
    }
public:
    ~CrossbarPlayer(){Close();}
    void Set(Audio audio) {
        std::lock_guard lock(mutex_);Close();
        if(audio.data.empty())return;
        WAVEFORMATEX format{};format.wFormatTag=WAVE_FORMAT_PCM;
        format.nChannels=(WORD)audio.channels;format.nSamplesPerSec=audio.rate;
        format.wBitsPerSample=16;format.nBlockAlign=(WORD)(audio.channels*2);
        format.nAvgBytesPerSec=audio.rate*format.nBlockAlign;
        if(waveOutOpen(&device_,WAVE_MAPPER,&format,0,0,CALLBACK_NULL)!=MMSYSERR_NOERROR) {
            device_=nullptr;throw std::runtime_error("The crossbar sound could not open your audio output.");
        }
        audio_=std::move(audio);header_.lpData=(LPSTR)audio_.data.data();header_.dwBufferLength=(DWORD)audio_.data.size();
        if(waveOutPrepareHeader(device_,&header_,sizeof(header_))!=MMSYSERR_NOERROR) {
            Close();throw std::runtime_error("The crossbar sound could not be prepared.");
        }
        prepared_=true;
    }
    bool Hit(const std::string& packet) {
        std::lock_guard lock(mutex_);
        if(!device_ || !prepared_)return false;
        const auto now=std::chrono::steady_clock::now();
        if(lastHit_.time_since_epoch().count() &&
           (now-lastHit_<std::chrono::milliseconds(60) ||
            (packet==lastPacket_ && now-lastHit_<std::chrono::milliseconds(200))))return false;
        // Replace the previous hit instead of building an unbounded audio queue.
        if(waveOutReset(device_)!=MMSYSERR_NOERROR)return false;
        if(waveOutWrite(device_,&header_,sizeof(header_))!=MMSYSERR_NOERROR)return false;
        lastPacket_=packet;lastHit_=now;return true;
    }
};
fs::path CrossbarState(){return Folder()/L"crossbar-event.json";}
Audio AppliedCrossbar() {
    const auto state=Json::parse(Read(CrossbarState(),8192));
    if(!state.value("enabled",false))return {};
    Clip clip;clip.file=state.at("file").get<std::string>();
    const auto bytes=Read(ClipPath(clip),40*1024*1024+128);
    if(Hash(bytes)!=state.at("hash").get<std::string>())throw std::runtime_error("Upload and enable the crossbar sound again.");
    if(bytes.size()<44 || std::memcmp(bytes.data(),"RIFF",4) || std::memcmp(bytes.data()+8,"WAVE",4))throw std::runtime_error("Invalid crossbar clip.");
    Audio audio;
    for(const auto& chunk:Chunks(Bytes(bytes.begin()+12,bytes.end()))) {
        if(chunk.tag=="fmt ") {
            if(chunk.data.size()!=16 || chunk.data[0]!=1 || chunk.data[14]!=16)throw std::runtime_error("Invalid crossbar clip.");
            audio.channels=chunk.data[2];audio.rate=U32(chunk.data,4);
        }else if(chunk.tag=="data")audio.data=chunk.data;
    }
    if(audio.channels<1 || audio.channels>2 || audio.rate<8000 || audio.rate>96000 || audio.data.empty() || audio.data.size()>audio.rate*audio.channels*2ull*31 || audio.data.size()%(audio.channels*2))throw std::runtime_error("Invalid crossbar clip.");
    return audio;
}
CrossbarPlayer& Crossbar() {
    static CrossbarPlayer player;
    static const bool loaded=[&]{try{player.Set(AppliedCrossbar());}catch(...){}return true;}();
    (void)loaded;return player;
}
fs::path StateFolder(const fs::path& install) {
    const auto normalized=fs::weakly_canonical(install).wstring();
    std::wstring lowered=normalized;std::transform(lowered.begin(),lowered.end(),lowered.begin(),::towlower);
    const auto text=Utf8(lowered);return Folder()/L"backups"/Hash(Bytes(text.begin(),text.end()));
}
fs::path StatePath(const fs::path& install,int kind) { return StateFolder(install)/(std::wstring(SoundTarget(kind).bank)+L".json"); }
Json State(const fs::path& file) {
    if(!fs::is_regular_file(file))return Json::object();
    const auto bytes=Read(file,8192);auto state=Json::parse(bytes,nullptr,false);
    for(const auto* key:{"original","applied","previous"})if(state.contains(key)) {
        const auto hash=state.value(key,"");
        if(hash.size()!=64 || !std::all_of(hash.begin(),hash.end(),[](char c){return (c>='0' && c<='9') || (c>='a' && c<='f');}))throw std::runtime_error("The audio recovery record is damaged. Your game files were kept.");
    }
    if(!state.is_object())throw std::runtime_error("The audio recovery record is damaged. Your game files were kept.");return state;
}
}
const char* Label(int kind) { return kind==0?"Flip reset":kind==1?"Goal scored":"Crossbar hit"; }
Config Load() {
    Config config;
    try {
        const auto path=Folder()/L"sounds.json";if(!fs::is_regular_file(path))return config;
        const auto bytes=Read(path,128*1024);const auto root=Json::parse(bytes,nullptr,false);
        if(!root.is_array())return config;
        for(size_t i=0;i<config.size() && i<root.size();++i) {
            auto& c=config[i];
            try {
            const auto& item=root[i];
            c.file=item.value("file","");c.name=item.value("name","");c.duration=item.value("duration",0.f);
            c.start=item.value("start",0.f);c.end=item.value("end",0.f);c.volume=item.value("volume",1.f);
            c.peaks=item.value("peaks",std::vector<float>{});if(c.peaks.size()>160)c.peaks.resize(160);
            if(c.file.empty())continue;
            if(!fs::is_regular_file(ClipPath(c)) || !std::isfinite(c.duration) || c.duration<=0 || c.duration>180 || !std::isfinite(c.start) || !std::isfinite(c.end) || !std::isfinite(c.volume) || c.start<0 || c.end>c.duration+.02f || c.end-c.start<.049f || c.end-c.start>30.01f || c.volume<0 || c.volume>1) c=Clip{};
            } catch(...) { c=Clip{}; }
        }
    } catch(...) {} return config;
}
Result Save(const Config& config) {
    try {
        Json root=Json::array();for(const auto& c:config)root.push_back({{"file",c.file},{"name",c.name},{"duration",c.duration},{"start",c.start},{"end",c.end},{"volume",c.volume},{"peaks",c.peaks}});
        const auto text=root.dump();Write(Folder()/L"sounds.json",Bytes(text.begin(),text.end()));return {true,"Sound selection saved."};
    }catch(const std::exception& e){return {false,e.what()};}
}
Result Import(int kind,const fs::path& mp3) {
    std::lock_guard lock(operations);
    try {
        SoundTarget(kind);auto ext=mp3.extension().wstring();std::transform(ext.begin(),ext.end(),ext.begin(),::towlower);
        if(ext!=L".mp3" || fs::file_size(mp3)>64*1024*1024)throw std::runtime_error("Choose an MP3 smaller than 64 MB.");
        const auto audio=Decode(mp3);const auto wave=Wave(audio);auto config=Load();Clip clip;
        clip.file="clip-"+std::to_string(kind)+"-"+Hash(wave).substr(0,24)+".wav";
        clip.name=Utf8(mp3.filename().wstring());clip.duration=(float)audio.data.size()/(audio.rate*audio.channels*2);clip.end=std::min(clip.duration,5.f);
        if(clip.duration<.05f)throw std::runtime_error("Choose an MP3 at least 0.05 seconds long.");
        clip.peaks.assign(144,0);
        const size_t samples=audio.data.size()/2;
        for(size_t i=0;i<samples;++i){short value;std::memcpy(&value,audio.data.data()+i*2,2);const size_t bin=std::min<size_t>(143,i*144/samples);clip.peaks[bin]=std::max(clip.peaks[bin],std::abs((int)value)/32768.f);}
        Write(ClipPath(clip),wave);config[kind]=clip;const auto saved=Save(config);if(!saved.first)return saved;
        return {true,"MP3 imported. Choose the start and end, then preview or apply."};
    }catch(const std::exception& e){return {false,e.what()};}
}
void StopPreview() { PlaySoundW(nullptr,nullptr,0); }
Result Preview(const Clip& clip) {
    std::lock_guard lock(operations);
    try {
        StopPreview();const auto path=Folder()/L"preview.wav";Write(path,Wave(Trim(clip)));
        if(!PlaySoundW(path.c_str(),nullptr,SND_FILENAME|SND_ASYNC|SND_NODEFAULT))throw std::runtime_error("The sound preview could not play. Check your audio output.");
        return {true,"Playing the selected segment."};
    }catch(const std::exception& e){return {false,e.what()};}
}
static Result ApplyBank(const fs::path& install,int kind,const Clip& clip,bool restore) {
    std::lock_guard lock(operations);
    try {
        if(Running())return {false,"Close Rocket League before changing its sounds."};
        const auto cooked=fs::weakly_canonical(install/L"TAGame"/L"CookedPCConsole");
        const auto live=cooked/SoundTarget(kind).bank;
        if(install.empty() || !fs::is_regular_file(live))return {false,"Select your Rocket League folder in Settings first."};
        if(GetFileAttributesW(live.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT)throw std::runtime_error("The game sound bank is redirected. No sound files were changed.");
        const auto current=Read(live);const auto currentHash=Hash(current);const auto statePath=StatePath(install,kind);const auto state=State(statePath);
        const auto originalHash=state.value("original","");const auto appliedHash=state.value("applied","");
        if(restore) {
            if(originalHash.empty())return {true,"The original sound is already selected."};
            if(currentHash!=originalHash && currentHash!=appliedHash && currentHash!=state.value("previous",""))throw std::runtime_error("The game audio changed after this sound was applied. Verify the game files to restore its current original sounds.");
            const auto backup=StateFolder(install)/(originalHash+".bnk");const auto original=Read(backup);
            if(Hash(original)!=originalHash)throw std::runtime_error("The original audio backup could not be verified. Your game files were kept.");
            if(currentHash!=originalHash)Write(live,original);
            Write(statePath,Bytes{'{','}'});return {true,"Original sound restored. Start Rocket League again."};
        }
        Bytes original=current;
        if(!appliedHash.empty() && (currentHash==appliedHash || (currentHash==state.value("previous","") && currentHash!=originalHash))) {
            original=Read(StateFolder(install)/(originalHash+".bnk"));
            if(Hash(original)!=originalHash)throw std::runtime_error("The original audio backup could not be verified. Your game files were kept.");
        } else if(!originalHash.empty() && currentHash!=originalHash) {
            // A verified/reinstalled bank can become a new clean base only if PatchBank
            // positively identifies the original Vorbis cue and expected routing below.
        }
        const auto replacement=PatchBank(original,kind,Wave(Trim(clip),true));const auto baseHash=Hash(original),nextHash=Hash(replacement);
        const auto backup=StateFolder(install)/(baseHash+".bnk");
        if(fs::is_regular_file(backup)) {if(Hash(Read(backup))!=baseHash)throw std::runtime_error("The original audio backup could not be verified.");}
        else Write(backup,original);
        // Record recovery before the atomic game-file replacement, including a pending hash.
        Json next={{"original",baseHash},{"applied",nextHash},{"previous",currentHash}};const auto record=next.dump();Write(statePath,Bytes(record.begin(),record.end()));
        try { Write(live,replacement); }
        catch(...) { const auto previous=state.dump();Write(statePath,Bytes(previous.begin(),previous.end()));throw; }
        return {true,"Custom sound applied. Start Rocket League again."};
    }catch(const std::exception& e){return {false,e.what()};}
}
static bool BankApplied(const fs::path& install,int kind) {
    try {const auto state=State(StatePath(install,kind));const auto applied=state.value("applied","");const auto current=Hash(Read(install/L"TAGame"/L"CookedPCConsole"/SoundTarget(kind).bank));return !applied.empty() && (current==applied || (current==state.value("previous","") && current!=state.value("original","")));}catch(...){return false;}
}
Result Apply(const fs::path& install,int kind,const Clip& clip,bool restore) {
    if(kind!=2)return ApplyBank(install,kind,clip,restore);
    try {
        // Recover earlier crossbar bank modifications before allowing event playback.
        const auto state=State(StatePath(install,2));
        if(!state.value("original","").empty()) {
            const auto recovered=ApplyBank(install,2,{},true);
            if(!recovered.first)return recovered;
        }
        std::lock_guard lock(operations);
        auto& player=Crossbar();
        if(restore) {
            Write(CrossbarState(),Bytes{'{','}'});player.Set({});
            return {true,"Crossbar sound disabled. Original game sounds are restored."};
        }
        const auto audio=Trim(clip);const auto wave=Wave(audio);
        const auto hash=Hash(wave);const auto file="crossbar-applied-"+hash.substr(0,24)+".wav";
        Write(Folder()/file,wave);
        player.Set(audio);
        const auto record=Json({{"enabled",true},{"file",file},{"hash",hash}}).dump();
        try{Write(CrossbarState(),Bytes(record.begin(),record.end()));}catch(...){player.Set({});throw;}
        return {true,"Crossbar sound enabled. Keep RocketSwap open while playing."};
    }catch(const std::exception& e){return {false,e.what()};}
}
bool IsApplied(const fs::path& install,int kind) {
    if(kind!=2)return BankApplied(install,kind);
    try{if(!AppliedCrossbar().data.empty())return true;}catch(...){}
    return BankApplied(install,2); // Keep recovery available for older releases.
}
Result Remove(const fs::path& install,int kind) {
    try {
        SoundTarget(kind);
        // Restore the active sound before removing its selection or cached audio.
        if(IsApplied(install,kind)) {
            const auto restored=Apply(install,kind,{},true);
            if(!restored.first)return restored;
        }
        std::lock_guard lock(operations);
        StopPreview();
        auto config=Load();const auto previous=config[kind];config[kind]={};
        const auto saved=Save(config);if(!saved.first)return saved;
        if(!previous.file.empty()) {
            std::error_code error;fs::remove(ClipPath(previous),error);
        }
        return {true,"MP3 removed. Your original file was kept."};
    }catch(const std::exception& e){return {false,e.what()};}
}
bool CrossbarHit(const std::string& packet) {
    try{return Crossbar().Hit(packet);}catch(...){return false;}
}

}

