#include "ui/pages/CustomCarsPage.h"
#include "backend/CustomCars.h"
#include "ui/components/Button.h"
#include "ui/components/Dropdown.h"
#include "ui/components/Panel.h"
#include "ui/components/Toggle.h"
#include "ui/components/Toast.h"
#include "ui/core/Layout.h"
#include "ui/core/Draw.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"
#include <windows.h>
#include <commdlg.h>
#include <chrono>
namespace rs::ui {
void CustomCarsPage::Draw(const ImRect& content, PageContext& context) {
    if (import_.valid() && import_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        const auto result=import_.get();
        PushToast(result.first?ToastTone::Success:ToastTone::Error,"Custom Cars",result.second.c_str());
    }
    const auto& m=theme::M(); const auto& c=theme::C(); const float scale=theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##customCars",content.GetSize())) { EndScrollArea();return; }
    ImRect area=PageColumn(content.GetWidth(),760.f*scale);
    const char* usage="Equip the imported pack's base car, then launch through RocketSwap.";
    const char* support="Model compatibility varies by pack. Original vehicle handling is preserved.";
    const float supportH=draw::TextWrappedHeight(type::Role::Caption,area.GetWidth()-m.xl*2,support);
    auto panel=TakeTop(area,210.f*scale+supportH+m.lg*2); Surface(panel);
    auto body=Inset(panel,m.xl,m.lg); auto* dl=ImGui::GetWindowDrawList();
    auto heading=TakeTop(body,40.f*scale);
    draw::TextIn(dl,type::Role::SectionTitle,heading,c.textPrimary,"Custom Cars");
    ButtonOptions button; button.disabled=import_.valid();button.size=ButtonSize::Small;
    auto action=TakeRight(heading,145.f*scale);
    if (Button("##importCar",action,
               import_.valid()?"Importing...":"Import ZIP",button)) {
        wchar_t path[32768]{}; OPENFILENAMEW dialog{sizeof(dialog)};
        dialog.hwndOwner=static_cast<HWND>(ImGui::GetMainViewport()->PlatformHandleRaw);
        dialog.lpstrFilter=L"Custom car packs (*.zip)\0*.zip\0"; dialog.lpstrFile=path;
        dialog.nMaxFile=32768; dialog.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&dialog)) {
            import_=std::async(std::launch::async,[zip=std::filesystem::path(path),assets=std::filesystem::u8path(context.assetsDir)] {
                return backend::ImportCustomCar(zip,assets);
            });
        }
    }
    SkipTop(body,m.md);
    auto config=backend::LoadCustomCarSettings(); const auto cars=backend::LoadCustomCars();
    std::vector<std::string> choices; int selected=-1;
    for (size_t i=0;i<cars.size();++i) { choices.push_back(cars[i].name); if(cars[i].id==config.selected)selected=static_cast<int>(i); }
    if (choices.empty()) choices.push_back("Import a model pack first");
    auto save=[&]{std::string error;if(!backend::SaveCustomCarSettings(config,error))PushToast(ToastTone::Error,"Custom Cars",error.c_str());};
    DropdownOptions dropdown; dropdown.disabled=cars.empty()||import_.valid(); dropdown.searchable=true;
    if (Dropdown("##customModel",ListRow(Inset(TakeTop(body,50.f*scale),-m.xl,0.f),"Model",nullptr,std::min(320.f*scale,body.GetWidth()*.55f)),choices,selected,dropdown)
        && selected>=0 && selected<static_cast<int>(cars.size())) {config.selected=cars[selected].id;save();}
    bool enabled=config.enabled;
    if (Toggle("##customCarEnabled",ListRow(Inset(TakeTop(body,46.f*scale),-m.xl,0.f),"Enabled",nullptr,ToggleSize().x),enabled)) {
        config.enabled=enabled;save();
    }
    usage="Equip Octane, then launch through RocketSwap. All imported models target Octane.";
    SkipTop(body,m.md);
    draw::TextWrapped(dl,type::Role::Secondary,body.Min,body.GetWidth(),c.textSecondary,
        usage);
    SkipTop(body,draw::TextWrappedHeight(type::Role::Secondary,body.GetWidth(),usage)+m.sm);
    draw::TextWrapped(dl,type::Role::Caption,body.Min,body.GetWidth(),c.textSecondary,
        support);
    ReserveSpace(ImVec2(panel.GetWidth(),panel.GetHeight()+m.lg)); EndScrollArea();
}
}
