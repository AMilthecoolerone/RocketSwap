#include "backend/PresetClipboard.h"
#include <cassert>
#include <iostream>
#include <thread>
#include <chrono>
using rs::backend::PresetClipboardSnapshot;
struct Lock { bool open=false;Lock(){for(int i=0;i<40&&!(open=OpenClipboard(nullptr)!=FALSE);++i)std::this_thread::sleep_for(std::chrono::milliseconds(10));assert(open);}~Lock(){CloseClipboard();} };
void put(UINT format,const void* bytes,size_t size){auto h=GlobalAlloc(GMEM_MOVEABLE,size);assert(h);void* p=GlobalLock(h);assert(p);memcpy(p,bytes,size);GlobalUnlock(h);assert(SetClipboardData(format,h));}
std::wstring text(){auto h=GetClipboardData(CF_UNICODETEXT);if(!h)return {};auto p=static_cast<const wchar_t*>(GlobalLock(h));assert(p);std::wstring value=p;GlobalUnlock(h);return value;}
int main(){
 PresetClipboardSnapshot original;
 {Lock lock;original.CaptureOpen();}
 struct Restore {PresetClipboardSnapshot& saved;~Restore(){Lock lock;const auto current=text();if(current.starts_with(L"RS-CLIPBOARD-TEST"))saved.RestoreOpen();}} restore{original};
 const std::wstring before=L"RS-CLIPBOARD-TEST original";
 const unsigned char binary[]={0,1,2,0,254,255,11};
 const UINT format=RegisterClipboardFormatW(L"RocketSwap Clipboard Regression");assert(format);
 {Lock lock;assert(EmptyClipboard());put(CF_UNICODETEXT,before.c_str(),(before.size()+1)*sizeof(wchar_t));put(format,binary,sizeof(binary));}
 // Capture on a worker and restore repeatedly from independent owned bytes.
 std::thread worker([&]{PresetClipboardSnapshot saved;{Lock lock;saved.CaptureOpen();}
  for(int i=0;i<1000;++i){Lock lock;assert(EmptyClipboard());const std::wstring request=L"RS-CLIPBOARD-TEST request";put(CF_UNICODETEXT,request.c_str(),(request.size()+1)*sizeof(wchar_t));assert(saved.RestoreOpen());assert(text()==before);auto h=GetClipboardData(format);assert(h&&GlobalSize(h)>=sizeof(binary));auto p=GlobalLock(h);assert(p&&memcmp(p,binary,sizeof(binary))==0);GlobalUnlock(h);}
 });worker.join();
 std::cout<<"1000 worker clipboard restore cycles passed, preserving Unicode text and registered binary format with independent ownership. Original clipboard restored.\n";
}
