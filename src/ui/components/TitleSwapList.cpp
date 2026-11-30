#include "ui/components/TitleSwapList.h"
#include "ui/components/Button.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include <cstdio>

namespace rs::ui {
std::string TitleSwapList(const ImRect& bounds, const std::vector<backend::PreparedTitleSwap>& titles) {
    const auto& m=theme::M(); const auto& c=theme::C(); const float scale=theme::Active().scale();
    ImGui::SetCursorScreenPos(bounds.Min);
    if(!BeginScrollArea("##equippedTitlesList", bounds.GetSize())){EndScrollArea();return {};}
    auto* dl=ImGui::GetWindowDrawList();
    const auto origin=ImGui::GetCursorScreenPos();
    const float width=bounds.GetWidth()-m.lg;
    const float height=82.f*scale, stride=height+m.md;
    std::string restore;
    for(size_t i=0;i<titles.size();++i){
        ImRect row(origin.x,origin.y+stride*i,origin.x+width,origin.y+stride*i+height);
        if(!ImGui::IsRectVisible(row.Min,row.Max))continue;
        const auto& title=titles[i];
        draw::Panel(dl,row,c.surface,c.border,m.radiusLg);
        auto inner=Inset(row,m.lg,m.md);
        ButtonOptions action;action.variant=ButtonVariant::Secondary;action.size=ButtonSize::Medium;
        auto button=RightCenter(inner,ImVec2(std::max(ButtonWidth("Revert",action),104.f*scale),ButtonHeight(action.size)));
        inner.Max.x=button.Min.x-m.lg;
        unsigned int rgb=0;
        const auto color=title.visualColor.size()==7&&title.visualColor[0]=='#'&&
            sscanf_s(title.visualColor.c_str()+1,"%x",&rgb)==1 ? theme::Hex(rgb) : c.textPrimary;
        const float nameHeight=type::LineHeight(type::Role::CardTitle);
        const float detailHeight=type::LineHeight(type::Role::Secondary);
        const float y=inner.GetCenter().y-(nameHeight+m.xs+detailHeight)*.5f;
        draw::TextIn(dl,type::Role::CardTitle,ImRect(inner.Min.x,y,inner.Max.x,y+nameHeight),color,title.visualText.c_str());
        const std::string detail=title.sourceText.empty() || title.sourceText==title.visualText
            ? "Title appearance applied" : "Replaces " + title.sourceText;
        draw::TextIn(dl,type::Role::Secondary,ImRect(inner.Min.x,y+nameHeight+m.xs,inner.Max.x,y+nameHeight+m.xs+detailHeight),c.textSecondary,detail.c_str());
        ImGui::PushID(title.sourceId.c_str());
        if(Button("##restoreTitle",button,"Revert",action))restore=title.sourceId;
        ImGui::PopID();
    }
    ReserveSpace(ImVec2(width,titles.empty()?0.f:stride*float(titles.size())+m.xl));
    EndScrollArea();return restore;
}
}
