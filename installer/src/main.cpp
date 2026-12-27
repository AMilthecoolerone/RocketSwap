#include "Installer.h"
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <dwmapi.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <gdiplus.h>
#include "DiscordIcon.h"
#include <thread>
#include <mutex>
#include <algorithm>
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"
#include "ui/core/Draw.h"
#include "ui/core/Anim.h"
#include "ui/components/Button.h"
#include "ui/components/Toggle.h"
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND,UINT,WPARAM,LPARAM);
using Microsoft::WRL::ComPtr;
namespace {
HWND window{};bool exitRequested=false;std::atomic_bool busy=false,cancel=false;
bool completed=false,failed=false,shortcut=true;std::thread worker;std::mutex mutex;
rs::Progress progress;rs::Result result;rs::ExistingInstall existing;rs::fs::path destination;
ComPtr<ID3D11ShaderResourceView> logoTexture,discordTexture,stadiumTexture;
ImVec2 stadiumSize;
rs::fs::path previewOutput;
void savePreview(ID3D11Device* device,ID3D11DeviceContext* context,IDXGISwapChain* chain){
 ComPtr<ID3D11Texture2D> buffer;chain->GetBuffer(0,IID_PPV_ARGS(&buffer));
 D3D11_TEXTURE2D_DESC desc{};buffer->GetDesc(&desc);desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
 ComPtr<ID3D11Texture2D> copy;if(FAILED(device->CreateTexture2D(&desc,nullptr,&copy)))throw std::runtime_error("Preview allocation failed.");
 context->CopyResource(copy.Get(),buffer.Get());D3D11_MAPPED_SUBRESOURCE data{};
 if(FAILED(context->Map(copy.Get(),0,D3D11_MAP_READ,0,&data)))throw std::runtime_error("Preview capture failed.");
 Gdiplus::GdiplusStartupInput input;ULONG_PTR token{};Gdiplus::GdiplusStartup(&token,&input,nullptr);
 Gdiplus::Status saved;
 {std::vector<BYTE> pixels(size_t(desc.Width)*desc.Height*4);
 for(UINT y=0;y<desc.Height;++y){auto row=static_cast<const BYTE*>(data.pData)+size_t(y)*data.RowPitch;
  for(UINT x=0;x<desc.Width;++x){auto pixel=pixels.data()+(size_t(y)*desc.Width+x)*4;pixel[0]=row[x*4+2];pixel[1]=row[x*4+1];pixel[2]=row[x*4];pixel[3]=255;}}
 Gdiplus::Bitmap image(desc.Width,desc.Height,desc.Width*4,PixelFormat32bppARGB,pixels.data());
 UINT count=0,bytes=0;Gdiplus::GetImageEncodersSize(&count,&bytes);std::vector<BYTE> storage(bytes);
 auto encoders=reinterpret_cast<Gdiplus::ImageCodecInfo*>(storage.data());Gdiplus::GetImageEncoders(count,bytes,encoders);
 CLSID png{};for(UINT i=0;i<count;++i)if(wcscmp(encoders[i].MimeType,L"image/png")==0)png=encoders[i].Clsid;
 saved=image.Save(previewOutput.c_str(),&png,nullptr);}
 Gdiplus::GdiplusShutdown(token);context->Unmap(copy.Get(),0);
 if(saved!=Gdiplus::Ok)throw std::runtime_error("Preview save failed.");
}
void upload(ID3D11Device* device,Gdiplus::Bitmap& bitmap,ComPtr<ID3D11ShaderResourceView>& view){
 Gdiplus::Rect r(0,0,bitmap.GetWidth(),bitmap.GetHeight());Gdiplus::BitmapData data{};
 if(bitmap.LockBits(&r,Gdiplus::ImageLockModeRead,PixelFormat32bppARGB,&data)!=Gdiplus::Ok)throw std::runtime_error("Could not read installer artwork.");
 D3D11_TEXTURE2D_DESC desc{};desc.Width=r.Width;desc.Height=r.Height;desc.MipLevels=desc.ArraySize=1;desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.SampleDesc.Count=1;desc.Usage=D3D11_USAGE_IMMUTABLE;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
 D3D11_SUBRESOURCE_DATA initial{data.Scan0,UINT(data.Stride),0};ComPtr<ID3D11Texture2D> texture;auto hr=device->CreateTexture2D(&desc,&initial,&texture);bitmap.UnlockBits(&data);
 if(FAILED(hr)||FAILED(device->CreateShaderResourceView(texture.Get(),nullptr,&view)))throw std::runtime_error("Could not load installer artwork.");
}
void artwork(ID3D11Device* device){
 Gdiplus::GdiplusStartupInput input;ULONG_PTR token{};Gdiplus::GdiplusStartup(&token,&input,nullptr);
 {auto resource=FindResourceW(nullptr,MAKEINTRESOURCEW(103),RT_RCDATA);DWORD size=SizeofResource(nullptr,resource);HGLOBAL memory=GlobalAlloc(GMEM_MOVEABLE,size);if(!memory)throw std::bad_alloc();void* bytes=GlobalLock(memory);memcpy(bytes,LockResource(LoadResource(nullptr,resource)),size);GlobalUnlock(memory);
 ComPtr<IStream> stream;if(FAILED(CreateStreamOnHGlobal(memory,TRUE,&stream))){GlobalFree(memory);throw std::runtime_error("Could not load logo.");}
 Gdiplus::Bitmap logo(stream.Get());upload(device,logo,logoTexture);
 Gdiplus::Bitmap discord(96,96,PixelFormat32bppARGB);{Gdiplus::Graphics g(&discord);g.Clear(Gdiplus::Color(0,0,0,0));g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);DrawDiscord(g,0,0,96,Gdiplus::Color(255,255,255,255));}upload(device,discord,discordTexture);}
 {auto resource=FindResourceW(nullptr,MAKEINTRESOURCEW(104),RT_RCDATA);
 if(!resource){Gdiplus::GdiplusShutdown(token);throw std::runtime_error("Stadium artwork is missing.");}
 DWORD size=SizeofResource(nullptr,resource);HGLOBAL memory=GlobalAlloc(GMEM_MOVEABLE,size);if(!memory)throw std::bad_alloc();
 void* bytes=GlobalLock(memory);memcpy(bytes,LockResource(LoadResource(nullptr,resource)),size);GlobalUnlock(memory);
 ComPtr<IStream> stream;if(FAILED(CreateStreamOnHGlobal(memory,TRUE,&stream))){GlobalFree(memory);throw std::runtime_error("Could not load stadium artwork.");}
 Gdiplus::Bitmap stadium(stream.Get());stadiumSize={float(stadium.GetWidth()),float(stadium.GetHeight())};upload(device,stadium,stadiumTexture);}
 Gdiplus::GdiplusShutdown(token);
}
std::string utf8(const std::wstring& w){if(w.empty())return {};int n=WideCharToMultiByte(CP_UTF8,0,w.data(),int(w.size()),nullptr,0,nullptr,nullptr);std::string s(n,0);WideCharToMultiByte(CP_UTF8,0,w.data(),int(w.size()),s.data(),n,nullptr,nullptr);return s;}
void quit(){if(busy)cancel=true;else exitRequested=true;}
void launchApp(const rs::fs::path& exe){
 if(INT_PTR(ShellExecuteW(window,L"open",exe.c_str(),nullptr,exe.parent_path().c_str(),SW_SHOWNORMAL))<=32){std::lock_guard lock(mutex);progress.detail=L"Could not launch RocketSwap. Open it from the install folder.";}
}
void refreshExisting(){
 std::lock_guard lock(mutex);
 existing=rs::DetectExisting(destination);
 failed=false;
 if(existing.found){
  progress={100,L"RocketSwap is already installed",existing.running?L"RocketSwap is currently running. Close it before updating or reinstalling.":L"You can launch your existing installation or click Update / Reinstall.",L""};
 }else{
  progress={};
 }
}
HRESULT browse(){
 ComPtr<IFileOpenDialog> dialog;
 HRESULT hr=CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog));
 if(FAILED(hr))return hr;
 DWORD flags{};
 if(FAILED(hr=dialog->GetOptions(&flags)))return hr;
 if(FAILED(hr=dialog->SetOptions(flags|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST)))return hr;
 dialog->SetTitle(L"Choose a folder for RocketSwapApp");
 ComPtr<IShellItem> folder;
 if(SUCCEEDED(SHCreateItemFromParsingName(destination.parent_path().c_str(),nullptr,IID_PPV_ARGS(&folder))))
     dialog->SetFolder(folder.Get());
 if(FAILED(hr=dialog->Show(window)))return hr;
 ComPtr<IShellItem> selected;
 if(FAILED(hr=dialog->GetResult(&selected)))return hr;
 PWSTR path=nullptr;
 if(FAILED(hr=selected->GetDisplayName(SIGDN_FILESYSPATH,&path)))return hr;
 destination=rs::DestinationForFolder(path);
 CoTaskMemFree(path);
 refreshExisting();
 return S_OK;
}
void start(){
 if(busy)return;
 if(completed){launchApp(result.executable);return;}
 if(worker.joinable())worker.join();cancel=false;busy=true;completed=false;failed=false;progress={0,L"Connecting",L"Checking the latest RocketSwap release.",L""};const bool desktop=shortcut;
 worker=std::thread([desktop]{CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);try{
  auto installed=rs::Install(destination,desktop,cancel,[](rs::Progress p){std::lock_guard lock(mutex);progress=std::move(p);});
  if(!rs::RememberDestination(destination))installed.warning+=L" Setup could not save the install location.";
  std::lock_guard lock(mutex);result=std::move(installed);existing=rs::DetectExisting(destination);completed=true;progress={100,L"Installation complete",result.warning.empty()?L"RocketSwap is ready to launch.":result.warning,L""};
 }catch(const std::exception& e){std::lock_guard lock(mutex);failed=!cancel;progress={0,cancel?L"Installation canceled":L"Installation failed",rs::ErrorText(e),L""};}busy=false;CoUninitialize();});
}
LRESULT CALLBACK proc(HWND h,UINT m,WPARAM w,LPARAM l){if(ImGui::GetCurrentContext()&&ImGui_ImplWin32_WndProcHandler(h,m,w,l))return true;
 if(m==WM_CLOSE){quit();return 0;}if(m==WM_DESTROY){PostQuitMessage(0);return 0;}if(m==WM_ERASEBKGND)return 1;
 if(m==WM_DPICHANGED){auto r=reinterpret_cast<RECT*>(l);SetWindowPos(h,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);return 0;}
 return DefWindowProcW(h,m,w,l);}
void render(){
 using namespace rs;using namespace rs::ui;
 anim::NewFrame(ImGui::GetIO().DeltaTime);
 float scale=GetDpiForWindow(window)/96.f;theme::Active().Rebuild(theme::Surface::Charcoal,0x5E6AD2,scale);ImGui::GetStyle().FontScaleDpi=scale;
 const auto& c=theme::C();const ImVec2 size=ImGui::GetIO().DisplaySize;
 ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize(size);ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{0,0});ImGui::PushStyleColor(ImGuiCol_WindowBg,c.canvas);
 ImGui::Begin("Setup",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoSavedSettings);
 auto dl=ImGui::GetWindowDrawList();auto box=[&](float x,float y,float w,float h){return ImRect(x*scale,y*scale,(x+w)*scale,(y+h)*scale);};
 auto text=[&](type::Role role,ImRect r,ImU32 color,const char* t,draw::Align align=draw::Align::Left){draw::TextIn(dl,role,r,color,t,align);};
 bool done,error,running,alreadyInstalled;Progress p;ExistingInstall ex;{std::lock_guard lock(mutex);done=completed;error=failed;p=progress;running=busy;ex=existing;alreadyInstalled=existing.found&&!done&&!running&&!error;}
 draw::ImageCover(dl,(ImTextureID)(intptr_t)stadiumTexture.Get(),stadiumSize,box(0,0,380,560));
 dl->AddRectFilledMultiColor({0,0},{380*scale,560*scale},IM_COL32(8,12,23,55),IM_COL32(8,12,23,90),IM_COL32(8,12,23,230),IM_COL32(8,12,23,230));
 draw::VDivider(dl,380*scale,0,560*scale,c.borderSubtle);
 dl->AddImage((ImTextureID)(intptr_t)logoTexture.Get(),{32*scale,26*scale},{76*scale,70*scale});
 text(type::Role::SectionTitle,box(88,27,280,24),IM_COL32_WHITE,"RocketSwap");
 text(type::Role::Caption,box(88,53,280,18),IM_COL32(214,222,242,255),"Your Rocket League, personalized.");
 text(type::Role::Display,box(32,370,320,48),IM_COL32_WHITE,"Make it yours.");
 draw::TextWrapped(dl,type::Role::Body,{32*scale,429*scale},300*scale,IM_COL32(224,229,242,255),"A fresh look. Your favorite setup.\nMore ways to enjoy Rocket League.");
 text(type::Role::Overline,box(416,32,448,20),c.accent,"ROCKETSWAP SETUP");
 text(type::Role::Display,box(416,70,448,44),c.textPrimary,done?"You're ready to play.":alreadyInstalled?"Already installed":"Install RocketSwap");
 text(type::Role::Body,box(416,124,448,26),c.textSecondary,done?"Everything is ready. Launch RocketSwap to get started.":alreadyInstalled?"RocketSwap is already on this PC. Launch it or update below.":"Get the latest version and make it yours.");
 draw::Panel(dl,box(416,184,448,142),c.surface,c.borderSubtle,theme::M().radiusLg);
 text(type::Role::Label,box(436,197,408,24),c.textSecondary,alreadyInstalled?"Installed location":"Install location");
 if(!done&&!running){
  ButtonOptions folderButton;folderButton.size=ButtonSize::Small;
  static const auto defaultPath=DefaultDestination();
  if(destination!=defaultPath){
   folderButton.variant=ButtonVariant::Ghost;
   if(Button("default",box(670,194,78,30),"Reset",folderButton)){destination=defaultPath;refreshExisting();}
  }
  folderButton.variant=ButtonVariant::Secondary;
  if(Button("browse",box(754,194,90,30),"Browse",folderButton)){
   const HRESULT hr=browse();
   if(FAILED(hr)&&hr!=HRESULT_FROM_WIN32(ERROR_CANCELLED))
    MessageBoxW(window,L"Could not select a folder. Please try again.",L"RocketSwap Setup",MB_OK|MB_ICONERROR);
  }
 }
 const auto pathBox=box(436,230,408,24);
 std::string pathText=utf8(destination.wstring());
 std::string shownPath=pathText;
 if(alreadyInstalled&&!ex.version.empty())shownPath+="  (v"+utf8(ex.version)+")";
 text(type::Role::BodyStrong,pathBox,c.textPrimary,shownPath.c_str());
 if(ImGui::IsMouseHoveringRect(pathBox.Min,pathBox.Max)){
  ImGui::BeginTooltip();ImGui::PushTextWrapPos(440*scale);ImGui::TextUnformatted(pathText.c_str());ImGui::PopTextWrapPos();ImGui::EndTooltip();
 }
 draw::HDivider(dl,436*scale,844*scale,271*scale,c.borderSubtle);
 text(type::Role::Body,box(436,285,294,26),c.textPrimary,"Desktop shortcut");
 if(done)text(type::Role::Secondary,box(744,285,100,26),c.textSecondary,shortcut?"Requested":"Not added",draw::Align::Right);
 else{ToggleOptions toggle;toggle.disabled=running;Toggle("desktop",box(780,284,64,28),shortcut,toggle);}
 auto status=utf8(p.stage);if(running&&cancel)status="Canceling safely…";
 text(type::Role::SectionTitle,box(416,354,350,26),error?IM_COL32(242,97,122,255):c.textPrimary,done?"Installation complete":status.c_str());
 const auto percent=std::to_string(std::clamp(p.percent,0,100))+"%";
 if(running)text(type::Role::BodyStrong,box(784,354,80,26),c.textSecondary,percent.c_str(),draw::Align::Right);
 static float shown=0;float desired=float(std::clamp(p.percent,0,100));if(desired<shown)shown=desired;
 shown=anim::Approach(shown,desired,9.f,ImGui::GetIO().DeltaTime);if(done)shown=100;
 const ImU32 fill=error?IM_COL32(242,97,122,255):done?IM_COL32(53,199,127,255):c.accent;
 draw::Panel(dl,box(416,393,448,8),c.surfaceInset,c.borderSubtle,4*scale);
 if(shown>0)draw::Rect(dl,box(418,395,std::max(4.f,444*shown/100.f),4),fill,2*scale);
 if(running&&!cancel&&p.percent==0){float t=float(ImGui::GetTime()*0.65);float x=416+(t-int(t))*366;draw::Rect(dl,box(x+2,395,78,4),c.accentHover,2*scale);}
 auto detail=utf8(p.detail);if(running&&!p.speed.empty())detail+="  ·  "+utf8(p.speed);
 ImGui::SetCursorScreenPos({416*scale,416*scale});
 ImGui::BeginChild("installation-detail",{448*scale,52*scale},ImGuiChildFlags_None,ImGuiWindowFlags_NoBackground);
 draw::TextWrapped(ImGui::GetWindowDrawList(),type::Role::Body,ImGui::GetCursorScreenPos(),430*scale,c.textSecondary,detail.c_str());
 ImGui::Dummy({430*scale,draw::TextWrappedHeight(type::Role::Body,430*scale,detail.c_str())});ImGui::EndChild();
 ButtonOptions secondary;secondary.size=ButtonSize::Large;secondary.disabled=running&&cancel;
 if(Button("close",box(416,480,112,46),running?"Cancel":"Close",secondary))quit();
 ButtonOptions primary;primary.variant=ButtonVariant::Primary;primary.size=ButtonSize::Large;primary.disabled=running;
 if(alreadyInstalled){
  ButtonOptions updateBtn;updateBtn.variant=ButtonVariant::Secondary;updateBtn.size=ButtonSize::Large;updateBtn.disabled=running;
  if(Button("update",box(540,480,148,46),"Update / Reinstall",updateBtn))start();
  if(Button("launch",box(700,480,164,46),"Launch RocketSwap",primary))launchApp(ex.executable);
 }else{
  if(Button("install",box(540,480,324,46),done?"Launch RocketSwap":running?"Installing…":error?"Try again":"Install RocketSwap",primary))start();
 }
 ButtonOptions community;community.variant=ButtonVariant::Secondary;community.size=ButtonSize::Large;
 if(Button("discord",box(32,493,316,42),"",community)){
  static constexpr wchar_t invite[] = L"https://discord.gg/tzfbGuDkGP";
  ShellExecuteW(window,L"open",invite,nullptr,nullptr,SW_SHOWNORMAL);}
 dl->AddImage((ImTextureID)(intptr_t)discordTexture.Get(),{107*scale,504*scale},{127*scale,524*scale},{0,0},{1,1},IM_COL32_WHITE);
 text(type::Role::Button,box(139,493,140,42),IM_COL32_WHITE,"Join our Discord");
 ImGui::End();ImGui::PopStyleColor();ImGui::PopStyleVar();
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show){
 CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);int argc=0;auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
 if(argc==3&&wcscmp(argv[1],L"--self-test")==0){int code=rs::SelfTest(argv[2]);LocalFree(argv);CoUninitialize();return code;}
 if(argc==3&&(wcscmp(argv[1],L"--preview")==0||wcscmp(argv[1],L"--preview-complete")==0)){
 previewOutput=argv[2];if(wcscmp(argv[1],L"--preview-complete")==0){completed=true;progress={100,L"Installation complete",L"RocketSwap is ready to launch.",L""};}}LocalFree(argv);
 int code=0;try{
 // Keep personal folder names out of exported previews.
 destination=previewOutput.empty()?rs::InitialDestination():rs::fs::path(L"D:\\Games\\RocketSwapApp");
 if(!completed&&previewOutput.empty())refreshExisting();
 WNDCLASSEXW wc{sizeof(wc)};wc.lpfnWndProc=proc;wc.hInstance=instance;wc.lpszClassName=L"RocketSwapThemeSetup";wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hIcon=wc.hIconSm=LoadIconW(instance,MAKEINTRESOURCEW(1));RegisterClassExW(&wc);
 UINT dpi=GetDpiForSystem();DWORD style=WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX;RECT r{0,0,MulDiv(900,dpi,96),MulDiv(560,dpi,96)};AdjustWindowRectExForDpi(&r,style,FALSE,0,dpi);
 window=CreateWindowExW(WS_EX_APPWINDOW,wc.lpszClassName,L"RocketSwap Setup",style,CW_USEDEFAULT,CW_USEDEFAULT,r.right-r.left,r.bottom-r.top,nullptr,nullptr,instance,nullptr);if(!window)throw std::runtime_error("Could not create setup window.");BOOL dark=TRUE;DwmSetWindowAttribute(window,20,&dark,sizeof(dark));
 DXGI_SWAP_CHAIN_DESC desc{};desc.BufferCount=2;desc.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;desc.OutputWindow=window;desc.SampleDesc.Count=1;desc.Windowed=TRUE;desc.SwapEffect=DXGI_SWAP_EFFECT_DISCARD;
 ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> context;ComPtr<IDXGISwapChain> chain;
 HRESULT hr=D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&desc,&chain,&device,nullptr,&context);
 if(FAILED(hr))hr=D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&desc,&chain,&device,nullptr,&context);if(FAILED(hr))throw std::runtime_error("Could not initialize the installer display.");
 artwork(device.Get());ImGui::CreateContext();auto& io=ImGui::GetIO();io.IniFilename=nullptr;io.LogFilename=nullptr;io.ConfigFlags|=ImGuiConfigFlags_NavEnableKeyboard;
 wchar_t exe[32768]{};GetModuleFileNameW(nullptr,exe,32768);std::string error;if(!rs::type::LoadFonts(utf8((rs::fs::path(exe).parent_path()/L"assets").wstring()),&error))throw std::runtime_error(error);
 ImGui_ImplWin32_Init(window);ImGui_ImplDX11_Init(device.Get(),context.Get());if(previewOutput.empty())ShowWindow(window,show);
 int frames=0;
 ComPtr<ID3D11RenderTargetView> target;int width=0,height=0;
 while(!exitRequested){MSG m;while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){if(m.message==WM_QUIT)exitRequested=true;TranslateMessage(&m);DispatchMessageW(&m);}if(exitRequested)break;if(IsIconic(window)){Sleep(30);continue;}
 RECT client;GetClientRect(window,&client);if(client.right!=width||client.bottom!=height){context->OMSetRenderTargets(0,nullptr,nullptr);target.Reset();width=client.right;height=client.bottom;if(FAILED(chain->ResizeBuffers(0,width,height,DXGI_FORMAT_UNKNOWN,0)))throw std::runtime_error("Display resize failed.");ComPtr<ID3D11Texture2D> buffer;chain->GetBuffer(0,IID_PPV_ARGS(&buffer));if(FAILED(device->CreateRenderTargetView(buffer.Get(),nullptr,&target)))throw std::runtime_error("Display initialization failed.");}
 ImGui_ImplDX11_NewFrame();ImGui_ImplWin32_NewFrame();ImGui::NewFrame();render();ImGui::Render();auto view=target.Get();context->OMSetRenderTargets(1,&view,nullptr);float clear[]={.06f,.067f,.082f,1};context->ClearRenderTargetView(view,clear);ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
 if(!previewOutput.empty()&&++frames>=3){savePreview(device.Get(),context.Get(),chain.Get());exitRequested=true;}
 if(FAILED(chain->Present(1,0)))throw std::runtime_error("The display device stopped responding.");
 }
 if(worker.joinable())worker.join();ImGui_ImplDX11_Shutdown();ImGui_ImplWin32_Shutdown();ImGui::DestroyContext();DestroyWindow(window);
 }catch(const std::exception& e){cancel=true;if(worker.joinable())worker.join();MessageBoxW(nullptr,rs::ErrorText(e).c_str(),L"RocketSwap Setup",MB_OK|MB_ICONERROR);code=1;}
 CoUninitialize();return code;
}
