#include "backend/LiveCarPreset.h"
#include "backend/CarPresetCode.h"
#include <fstream>
#include <iostream>
#include <cassert>

int main(int argc,char** argv) {
    using namespace rs::backend;
    if(argc!=2)return 2;
    const char* names[]={"Unpainted","Crimson","Lime","Black","Sky Blue","Cobalt","Burnt Sienna",
        "Forest Green","Purple","Pink","Orange","Grey","Titanium White","Saffron"};
    std::vector<Paint> paints;
    for(int i=0;i<14;++i){Paint paint;paint.name=names[i];paint.gameId=i;paints.push_back(paint);}
    const auto [preset,error]=CaptureLiveCarPreset(paints);
    if(!error.empty()){std::cerr<<error<<'\n';return 1;}
    auto shared=preset;shared["name"]="Live preset roundtrip";shared["creator"]="Preset test";
    const auto code=EncodeCarPreset(shared);assert(DecodeCarPreset(code)==shared);
    assert(shared["teams"].size()==2);
    for(const auto& team:shared["teams"])assert(team["items"].size()==12);
    std::ofstream output(argv[1]);output<<shared.dump(2);if(!output)return 1;
    std::cout<<"Live C++ client exported both complete teams and preserved every item, color, painted variant, name and creator through one share code.\n";
}
