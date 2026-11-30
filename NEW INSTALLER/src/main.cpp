#include "Installer.h"
#include <objbase.h>
#include <shellapi.h>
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
rs::Progress progress;rs::Result result;rs::fs::path destination;
ComPtr<ID3D11ShaderResourceView> logoTexture,discordTexture;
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
 Gdiplus::GdiplusShutdown(token);
}
std::string utf8(const std::wstring& w){if(w.empty())return {};int n=WideCharToMultiByte(CP_UTF8,0,w.data(),int(w.size()),nullptr,0,nullptr,nullptr);std::string s(n,0);WideCharToMultiByte(CP_UTF8,0,w.data(),int(w.size()),s.data(),n,nullptr,nullptr);return s;}
void quit(){if(busy)cancel=true;else exitRequested=true;}
void start(){
 if(busy)return;
 if(completed){if(INT_PTR(ShellExecuteW(window,L"open",result.executable.c_str(),nullptr,result.executable.parent_path().c_str(),SW_SHOWNORMAL))<=32){std::lock_guard lock(mutex);progress.detail=L"Could not launch RocketSwap. Open it from the install folder.";}return;}
 if(worker.joinable())worker.join();cancel=false;busy=true;completed=false;failed=false;progress={0,L"Connecting",L"",L""};const bool desktop=shortcut;
 worker=std::thread([desktop]{CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);try{
  auto installed=rs::Install(destination,desktop,cancel,[](rs::Progress p){std::lock_guard lock(mutex);progress=std::move(p);});
  std::lock_guard lock(mutex);result=std::move(installed);completed=true;progress={100,L"Installation complete",result.warning.empty()?L"RocketSwap is ready to launch.":result.warning,L""};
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
 bool done,error,running;Progress p;{std::lock_guard lock(mutex);done=completed;error=failed;p=progress;running=busy;}
 dl->AddImage((ImTextureID)(intptr_t)logoTexture.Get(),{40*scale,43*scale},{100*scale,103*scale});
 text(type::Role::PageTitle,box(120,36,440,42),c.textPrimary,done?"You're ready to play.":"Install RocketSwap");
 text(type::Role::Body,box(120,86,440,24),c.textSecondary,"Your Rocket League, personalized.");
 draw::Panel(dl,box(40,138,520,146),c.surface,c.borderSubtle,theme::M().radiusLg);
 text(type::Role::SectionTitle,box(60,155,480,24),c.textPrimary,"Install location");
 const auto path=utf8(destination.wstring());text(type::Role::Body,box(60,189,480,24),c.textSecondary,path.c_str());
 draw::HDivider(dl,60*scale,540*scale,229*scale,c.borderSubtle);
 text(type::Role::Body,box(60,240,390,26),c.textPrimary,"Desktop shortcut");
 ToggleOptions toggle;toggle.disabled=running||done;Toggle("desktop",box(476,239,64,28),shortcut,toggle);
 auto status=utf8(p.stage);if(running)status=cancel?"Canceling safely…":status+"  ·  "+std::to_string(std::clamp(p.percent,0,100))+"%"+(p.speed.empty()?"":"  ·  "+utf8(p.speed));
 text(type::Role::Body,box(40,307,520,24),error?IM_COL32(242,97,122,255):c.textSecondary,status.c_str());
 static float shown=0;float desired=float(std::clamp(p.percent,0,100));if(desired<shown)shown=desired;
 shown=anim::Approach(shown,desired,9.f,ImGui::GetIO().DeltaTime);if(done)shown=100;
 const ImU32 fill=error?IM_COL32(242,97,122,255):done?IM_COL32(53,199,127,255):c.accent;
 draw::Panel(dl,box(40,342,520,10),c.surfaceInset,c.borderSubtle,5*scale);
 if(shown>0)draw::Rect(dl,box(42,344,std::max(6.f,516*shown/100.f),6),fill,3*scale);
 if(running&&!cancel&&p.percent==0){float t=float(ImGui::GetTime()*0.65);float x=40+(t-int(t))*432;draw::Rect(dl,box(x+2,344,84,6),c.accentHover,3*scale);}
 auto detail=utf8(p.detail);draw::TextWrapped(dl,type::Role::Secondary,{40*scale,361*scale},520*scale,c.textSecondary,detail.c_str());
 ButtonOptions ghost;ghost.variant=ButtonVariant::Ghost;ghost.size=ButtonSize::Large;
 if(Button("discord",box(40,422,164,44),"",ghost))ShellExecuteW(window,L"open",L"https://discord.gg/tzfbGuDkGP",nullptr,nullptr,SW_SHOWNORMAL);
 dl->AddImage((ImTextureID)(intptr_t)discordTexture.Get(),{52*scale,434*scale},{72*scale,454*scale},{0,0},{1,1},c.textSecondary);
 text(type::Role::Button,box(82,422,112,44),c.textSecondary,"Join Discord");
 ButtonOptions secondary;secondary.size=ButtonSize::Large;secondary.disabled=running&&cancel;
 if(Button("close",box(290,422,112,44),done?"Close":"Cancel",secondary))quit();
 ButtonOptions primary;primary.variant=ButtonVariant::Primary;primary.size=ButtonSize::Large;primary.disabled=running;
 if(Button("install",box(418,422,142,44),done?"Launch":running?"Installing…":error?"Retry":"Install",primary))start();
 ImGui::End();ImGui::PopStyleColor();ImGui::PopStyleVar();
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show){
 CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);int argc=0;auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
 if(argc==3&&wcscmp(argv[1],L"--self-test")==0){int code=rs::SelfTest(argv[2]);LocalFree(argv);CoUninitialize();return code;}LocalFree(argv);
 int code=0;try{
 destination=rs::DefaultDestination();WNDCLASSEXW wc{sizeof(wc)};wc.lpfnWndProc=proc;wc.hInstance=instance;wc.lpszClassName=L"RocketSwapThemeSetup";wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hIcon=wc.hIconSm=LoadIconW(instance,MAKEINTRESOURCEW(1));RegisterClassExW(&wc);
 UINT dpi=GetDpiForSystem();DWORD style=WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX;RECT r{0,0,MulDiv(600,dpi,96),MulDiv(506,dpi,96)};AdjustWindowRectExForDpi(&r,style,FALSE,0,dpi);
 window=CreateWindowExW(WS_EX_APPWINDOW,wc.lpszClassName,L"RocketSwap Setup",style,CW_USEDEFAULT,CW_USEDEFAULT,r.right-r.left,r.bottom-r.top,nullptr,nullptr,instance,nullptr);if(!window)throw std::runtime_error("Could not create setup window.");BOOL dark=TRUE;DwmSetWindowAttribute(window,20,&dark,sizeof(dark));
 DXGI_SWAP_CHAIN_DESC desc{};desc.BufferCount=2;desc.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;desc.OutputWindow=window;desc.SampleDesc.Count=1;desc.Windowed=TRUE;desc.SwapEffect=DXGI_SWAP_EFFECT_DISCARD;
 ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> context;ComPtr<IDXGISwapChain> chain;
 HRESULT hr=D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&desc,&chain,&device,nullptr,&context);
 if(FAILED(hr))hr=D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&desc,&chain,&device,nullptr,&context);if(FAILED(hr))throw std::runtime_error("Could not initialize the installer display.");
 artwork(device.Get());ImGui::CreateContext();auto& io=ImGui::GetIO();io.IniFilename=nullptr;io.LogFilename=nullptr;io.ConfigFlags|=ImGuiConfigFlags_NavEnableKeyboard;
 wchar_t exe[32768]{};GetModuleFileNameW(nullptr,exe,32768);std::string error;if(!rs::type::LoadFonts(utf8((rs::fs::path(exe).parent_path()/L"assets").wstring()),&error))throw std::runtime_error(error);
 ImGui_ImplWin32_Init(window);ImGui_ImplDX11_Init(device.Get(),context.Get());ShowWindow(window,show);
 ComPtr<ID3D11RenderTargetView> target;int width=0,height=0;
 while(!exitRequested){MSG m;while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){if(m.message==WM_QUIT)exitRequested=true;TranslateMessage(&m);DispatchMessageW(&m);}if(exitRequested)break;if(IsIconic(window)){Sleep(30);continue;}
 RECT client;GetClientRect(window,&client);if(client.right!=width||client.bottom!=height){context->OMSetRenderTargets(0,nullptr,nullptr);target.Reset();width=client.right;height=client.bottom;if(FAILED(chain->ResizeBuffers(0,width,height,DXGI_FORMAT_UNKNOWN,0)))throw std::runtime_error("Display resize failed.");ComPtr<ID3D11Texture2D> buffer;chain->GetBuffer(0,IID_PPV_ARGS(&buffer));if(FAILED(device->CreateRenderTargetView(buffer.Get(),nullptr,&target)))throw std::runtime_error("Display initialization failed.");}
 ImGui_ImplDX11_NewFrame();ImGui_ImplWin32_NewFrame();ImGui::NewFrame();render();ImGui::Render();auto view=target.Get();context->OMSetRenderTargets(1,&view,nullptr);float clear[]={.06f,.067f,.082f,1};context->ClearRenderTargetView(view,clear);ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());if(FAILED(chain->Present(1,0)))throw std::runtime_error("The display device stopped responding.");
 }
 if(worker.joinable())worker.join();ImGui_ImplDX11_Shutdown();ImGui_ImplWin32_Shutdown();ImGui::DestroyContext();DestroyWindow(window);
 }catch(const std::exception& e){cancel=true;if(worker.joinable())worker.join();MessageBoxW(nullptr,rs::ErrorText(e).c_str(),L"RocketSwap Setup",MB_OK|MB_ICONERROR);code=1;}
 CoUninitialize();return code;
}
