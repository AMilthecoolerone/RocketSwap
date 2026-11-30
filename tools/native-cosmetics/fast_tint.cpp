#include <cstdint>
#include <cstddef>
#include <cmath>
#include <algorithm>
extern "C" __declspec(dllexport) void TintDxt(uint8_t* data,size_t size,int stride,const uint16_t* lut) {
 for(size_t at=0;at<size;at+=stride) {
  auto* p=data+at+(stride==8?0:8);
  uint16_t a=p[0]|(p[1]<<8),b=p[2]|(p[3]<<8),x=lut[a],y=lut[b];
  if(a>b && x<=y)x=uint16_t(std::min(65535,int(y)+1));
  else if(a<=b && x>y)x=y;
  p[0]=uint8_t(x);p[1]=uint8_t(x>>8);p[2]=uint8_t(y);p[3]=uint8_t(y>>8);
 }
}
extern "C" __declspec(dllexport) void TintBgra(uint8_t* data,size_t size,int r,int g,int b) {
 bool dark=std::max({r,g,b})<48;
 for(size_t at=0;at<size;at+=4) {
  double l=(.2126*data[at+2]+.7152*data[at+1]+.0722*data[at])/255.;
  int target[3]={b,g,r};
  for(int c=0;c<3;++c) {
   double v=dark?std::nearbyint(target[c]*.75)+std::nearbyint(8+l*28):std::nearbyint(target[c]*(.32+l*.88));
   data[at+c]=uint8_t(std::min(255.,v));
  }
 }
}
