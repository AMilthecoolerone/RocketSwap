#include "ui/pages/WheelTrimPage.h"
#include "backend/WheelTrim.h"
#include "ui/components/Panel.h"
#include "ui/components/Button.h"
#include "ui/components/ColorWheel.h"
#include "ui/components/Slider.h"
#include "ui/components/Toggle.h"
#include "ui/components/Toast.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"
#include <cstdio>
#include <cmath>
namespace rs::ui {
void WheelTrimPage::Draw(const ImRect& content,PageContext&) {
    const auto& m=theme::M();const auto& c=theme::C();const float scale=theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if(!BeginScrollArea("##wheelTrim",content.GetSize())){EndScrollArea();return;}
    ImRect area=PageColumn(content.GetWidth(),760.f*scale);
    auto config=backend::LoadWheelTrim();
    auto panel=TakeTop(area,(config.rainbow?205.f:405.f)*scale);Surface(panel);auto body=Inset(panel,m.xl,m.lg);
    auto* dl=ImGui::GetWindowDrawList();
    auto save=[&]{std::string error;if(!backend::SaveWheelTrim(config,error))PushToast(ToastTone::Error,"Wheel Trim",error.c_str());};
    auto header=TakeTop(body,40.f*scale);
    draw::TextIn(dl,type::Role::SectionTitle,header,c.textPrimary,"Wheel Trim");
    if(Toggle("##trimEnabled",RightCenter(header,ToggleSize()),config.enabled))save();
    SkipTop(body,m.md);
    auto modes=TakeTop(body,36.f*scale);float half=(modes.GetWidth()-m.sm)*.5f;
    ButtonOptions rainbow;rainbow.selected=config.rainbow;
    ButtonOptions solid;solid.selected=!config.rainbow;
    if(Button("##trimRGB",ImRect(modes.Min,ImVec2(modes.Min.x+half,modes.Max.y)),"Rainbow",rainbow)){config.rainbow=true;save();}
    if(Button("##trimSolid",ImRect(ImVec2(modes.Max.x-half,modes.Min.y),modes.Max),"Custom color",solid)){config.rainbow=false;save();}
    SkipTop(body,m.lg);
    if(config.rainbow){
        float speed=(30.f-config.period)/29.f*100.f;
        SliderOptions options;options.min=0.f;options.max=100.f;options.step=1.f;options.displayScale=1.f;options.format="%.0f%%";
        if(Slider("##trimSpeed",ListRow(Inset(TakeTop(body,48.f*scale),-m.xl,0.f),"Speed",nullptr,300.f*scale),speed,options)){
            config.period=30.f-29.f*(speed/100.f);save();
        }
    }else{
        unsigned int rgb=0xA277FF;std::sscanf(config.color.c_str(),"%x",&rgb);
        float color[3]{((rgb>>16)&255)/255.f,((rgb>>8)&255)/255.f,(rgb&255)/255.f};
        if(ColorWheel("##trimColor",TakeTop(body,258.f*scale),color)){
            char hex[8];std::snprintf(hex,sizeof(hex),"%02X%02X%02X",static_cast<int>(color[0]*255+.5f),static_cast<int>(color[1]*255+.5f),static_cast<int>(color[2]*255+.5f));config.color=hex;save();
        }
    }
    ReserveSpace(ImVec2(panel.GetWidth(),panel.GetHeight()+m.lg));EndScrollArea();
}
}

