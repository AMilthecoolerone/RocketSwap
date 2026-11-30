#include "ui/pages/SettingsPage.h"

#include <algorithm>
#include "backend/LaunchSupport.h"
#include "backend/LaunchPreparation.h"
#include "backend/GameInstallPath.h"
#include "backend/SaveHelperVersion.h"
#include "ui/ConsoleLog.h"
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shellapi.h>
#include <miniz.h>
#include <nlohmann/json.hpp>

#include "ui/components/Button.h"
#include "ui/components/Dropdown.h"
#include "ui/components/PageHeader.h"
#include "ui/components/Modal.h"
#include "ui/components/Panel.h"
#include "ui/components/SegmentedControl.h"
#include "ui/components/StatusBadge.h"
#include "ui/components/Toast.h"
#include "ui/components/Toggle.h"
#include "ui/components/Tooltip.h"
#include "ui/core/Anim.h"
#include "ui/core/AnimatedBackground.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"
#include "app/Localization.h"
#include "app/DiagnosticReporting.h"

namespace rs::ui {
namespace {

struct Section {
    const char* label;
};

constexpr std::array<Section, 4> kSections{{
    {"Settings"},
    {"Language"},
    {"Feature checks"},
    {"Backgrounds"},
}};

std::filesystem::path DataRoot() {
    wchar_t local[MAX_PATH]{};
    return GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)
        ? std::filesystem::path(local) / L"RocketSwapRS" : std::filesystem::path();
}
std::filesystem::path ExeRoot() {
    wchar_t path[32768]{}; GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    return std::filesystem::path(path).parent_path();
}
bool ContainsText(const std::filesystem::path& path, const std::string& text) {
    try { std::ifstream in(path, std::ios::binary); std::string body{std::istreambuf_iterator<char>(in),{}}; return body.find(text)!=std::string::npos; } catch (...) { return false; }
}
struct Check { const char* name; std::string detail; bool good; bool warning; };

void CheckRow(ImRect row, const Check& check) {
    const auto& c=theme::C(); const auto& m=theme::M(); auto* dl=ImGui::GetWindowDrawList();
    dl->AddCircleFilled(ImVec2(row.Min.x+m.xl,row.GetCenter().y),4.0f,
        check.good?c.success:check.warning?c.warning:c.error);
    ImRect text=row;text.Min.x+=m.xl*2;
    draw::TextIn(dl,type::Role::BodyStrong,ImRect(text.Min.x,text.Min.y,text.Min.x+190.0f*theme::Active().scale(),text.Max.y),c.textPrimary,check.name,draw::Align::Left);
    draw::TextIn(dl,type::Role::Secondary,ImRect(text.Min.x+200.0f*theme::Active().scale(),text.Min.y,text.Max.x-m.xl,text.Max.y),check.good?c.textSecondary:check.warning?c.warning:c.error,check.detail.c_str(),draw::Align::Left);
}

std::wstring SaveZipDialog() { wchar_t file[32768]{};const unsigned int suffix=static_cast<unsigned int>((GetTickCount64()^(static_cast<ULONGLONG>(GetCurrentProcessId())<<11)^reinterpret_cast<ULONG_PTR>(file))%1000);swprintf_s(file,L"RocketSwap-%03u.zip",suffix);OPENFILENAMEW o{sizeof(o)};o.hwndOwner=GetActiveWindow();o.lpstrFile=file;o.nMaxFile=32768;o.lpstrFilter=L"RocketSwap preset (*.zip)\0*.zip\0\0";o.lpstrDefExt=L"zip";o.Flags=OFN_OVERWRITEPROMPT|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;return GetSaveFileNameW(&o)?file:L""; }
std::wstring OpenZipDialog() { wchar_t file[32768]{}; OPENFILENAMEW o{sizeof(o)};o.hwndOwner=GetActiveWindow();o.lpstrFile=file;o.nMaxFile=32768;o.lpstrFilter=L"RocketSwap preset (*.zip)\0*.zip\0\0";o.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;return GetOpenFileNameW(&o)?file:L""; }
bool ExportPreset(const std::filesystem::path& zipPath,PageContext& context,std::string& error){
    mz_zip_archive zip{};if(!mz_zip_writer_init_file(&zip,zipPath.string().c_str(),0)){error="Could not create the ZIP file.";return false;}
    nlohmann::json doc={{"format",2},{"app","RocketSwap"}};
    doc["overlays"]=nlohmann::json::array();for(const auto&o:context.services.overlays->Overlays())doc["overlays"].push_back({{"name",o.name},{"enabled",o.enabled},{"opacity",o.opacity},{"scale",o.scale},{"x",o.posX},{"y",o.posY}});
    doc["loadouts"]=nlohmann::json::array();for(const auto&l:context.services.loadouts->Loadouts()){nlohmann::json out={{"id",l.id},{"name",l.name},{"active",l.active},{"items",nlohmann::json::array()}};for(const auto&s:l.slots)out["items"].push_back({{"category",static_cast<int>(s.category)},{"item",s.itemId},{"paint",s.paintId}});doc["loadouts"].push_back(std::move(out));}
    doc["itemSwaps"]=nlohmann::json::array();for(const auto&s:context.services.swaps->Active())doc["itemSwaps"].push_back({{"original",s.targetName},{"replacement",s.donorName},{"slot",s.slot},{"paint",s.paint}});
    const std::string manifest=doc.dump(2);bool ok=mz_zip_writer_add_mem(&zip,"RocketSwapPreset.json",manifest.data(),manifest.size(),MZ_BEST_COMPRESSION)!=0;
    ok=ok&&mz_zip_writer_finalize_archive(&zip)!=0;mz_zip_writer_end(&zip);if(!ok)error="The preset ZIP could not be completed.";return ok;
}
bool ImportPreset(const std::filesystem::path& zipPath,PageContext& context,std::string& error){
    mz_zip_archive zip{};if(!mz_zip_reader_init_file(&zip,zipPath.string().c_str(),0)){error="This is not a readable ZIP preset.";return false;}
    int index=mz_zip_reader_locate_file(&zip,"RocketSwapPreset.json",nullptr,0);if(index<0){mz_zip_reader_end(&zip);error="This ZIP is not a current RocketSwap preset.";return false;}mz_zip_archive_file_stat stat{};if(!mz_zip_reader_file_stat(&zip,index,&stat)||stat.m_uncomp_size>1024*1024){mz_zip_reader_end(&zip);error="The preset file is invalid or too large.";return false;}std::string body(static_cast<size_t>(stat.m_uncomp_size),'\0');bool extracted=mz_zip_reader_extract_to_mem(&zip,index,body.data(),body.size(),0)!=0;mz_zip_reader_end(&zip);if(!extracted){error="The preset could not be read.";return false;}
    try{auto doc=nlohmann::json::parse(body);if(doc.value("app","")!="RocketSwap"||doc.value("format",0)!=2){error="This preset version is not supported.";return false;}if(auto it=doc.find("overlays");it!=doc.end()&&it->is_array())for(const auto&saved:*it)for(auto&o:context.services.overlays->Overlays())if(o.name==saved.value("name","")){o.enabled=saved.value("enabled",o.enabled);o.opacity=std::clamp(saved.value("opacity",o.opacity),.2f,1.f);o.scale=std::clamp(saved.value("scale",o.scale),.6f,1.8f);o.posX=std::clamp(saved.value("x",o.posX),0.f,1.f);o.posY=std::clamp(saved.value("y",o.posY),0.f,1.f);}if(auto it=doc.find("loadouts");it!=doc.end()&&it->is_array())for(const auto&loadout:*it){std::string id=loadout.value("id","");if(loadout.value("active",false))context.services.loadouts->SetActive(id);if(auto items=loadout.find("items");items!=loadout.end()&&items->is_array())for(const auto&slot:*items){int category=slot.value("category",-1);if(category<0||category>=static_cast<int>(backend::ItemCategory::COUNT_))continue;context.services.loadouts->Equip(id,static_cast<backend::ItemCategory>(category),slot.value("item",""),slot.value("paint",""));}}
    if(auto it=doc.find("itemSwaps");it!=doc.end()&&it->is_array())for(const auto&saved:*it){const std::string original=saved.value("original",""),replacement=saved.value("replacement",""),paintName=saved.value("paint","");const backend::Item*target=nullptr,*donor=nullptr;for(const auto&item:context.services.items->All()){if(!target&&item.name==original)target=&item;if(!donor&&item.name==replacement)donor=&item;}const backend::Paint*paint=context.services.items->FindPaint("none");for(const auto&candidate:context.services.items->Paints())if(candidate.id==paintName||candidate.name==paintName){paint=&candidate;break;}if(!target||!donor||!paint){error="A shared item swap references an item that is not in this catalog.";return false;}if(!context.services.swaps->Apply(*target,*donor,*paint)){error=context.services.swaps->LastError();return false;}}
    return true;}catch(...){error="The preset JSON is damaged.";return false;}
}
std::filesystem::path PickFolder(){IFileOpenDialog* dialog=nullptr;if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))return{};DWORD flags=0;dialog->GetOptions(&flags);dialog->SetOptions(flags|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM);dialog->SetTitle(L"Select the rocketleague folder");std::filesystem::path result;if(SUCCEEDED(dialog->Show(GetActiveWindow()))){IShellItem* item=nullptr;if(SUCCEEDED(dialog->GetResult(&item))){PWSTR path=nullptr;if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))){result=path;CoTaskMemFree(path);}item->Release();}}dialog->Release();return result;}
bool ValidGameFolder(const std::filesystem::path& folder){return !backend::NormalizeGameInstallRoot(folder).empty();}
bool SaveGameFolder(const std::filesystem::path& folder){const auto game=backend::NormalizeGameInstallRoot(folder);if(game.empty())return false;std::error_code ec;std::filesystem::create_directories(DataRoot(),ec);std::ofstream out(DataRoot()/L"game-path.txt",std::ios::binary|std::ios::trunc);const auto path=game.u8string();out.write(reinterpret_cast<const char*>(path.data()),static_cast<std::streamsize>(path.size()));return static_cast<bool>(out);}

// Reserves a settings panel of the given row heights and paints the surface.
ImRect BeginSettingsPanel(ImRect& area, float contentHeight) {
    const theme::Metrics& m = theme::M();
    const ImRect panel = TakeTop(area, contentHeight + m.md * 2.0f);
    Surface(panel);
    return Inset(panel, 0.0f, m.md);
}

}  // namespace

std::wstring ShowSavePresetDialog() { return SaveZipDialog(); }
std::wstring ShowOpenPresetDialog() { return OpenZipDialog(); }
bool ExportPresetArchive(const std::filesystem::path& path, PageContext& context,
                         std::string& error) { return ExportPreset(path, context, error); }
bool ImportPresetArchive(const std::filesystem::path& path, PageContext& context,
                         std::string& error) { return ImportPreset(path, context, error); }

void SettingsPage::DrawSectionNav(const ImRect& bounds, PageContext& context) {
    app::SettingsState& s = context.state->settings;
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    for (size_t i = 0; i < kSections.size(); ++i) {
        const ImRect row(bounds.Min.x, bounds.Min.y + (m.navItemHeight + m.xxs) * i,
                         bounds.Max.x,
                         bounds.Min.y + (m.navItemHeight + m.xxs) * i + m.navItemHeight);
        char id[48];
        std::snprintf(id, sizeof(id), "##settingsSection%zu", i);
        const Interaction state = Interactive(id, Snap(row));
        const bool selected = static_cast<int>(i) == s.sectionIndex;
        const float on = anim::Value(state.id, 24, selected ? 1.0f : 0.0f,
                                     theme::Active().motion().selection);

        draw::Rect(dl, state.bounds,
                   theme::Mix(theme::WithAlpha(c.surfaceHover, state.hover * 0.85f),
                              c.navSelected, on),
                   m.radiusSm + 1.0f);
        draw::FocusRing(dl, state.bounds, m.radiusSm + 1.0f, state.focus);

        const ImU32 label = theme::Mix(theme::Mix(c.textSecondary, c.textPrimary, state.hover),
                                       c.textPrimary, on);

        ImRect text = state.bounds;
        text.Min.x += m.lg;
        draw::TextIn(dl, type::Role::NavItem, text, label, app::Tr(kSections[i].label), draw::Align::Left);

        if (state.pressed) {
            s.sectionIndex = static_cast<int>(i);
        }
    }
}

void SettingsPage::DrawSettings(ImRect& area, PageContext& context) {
    if(repairing_ && repairTask_.valid() && repairTask_.wait_for(std::chrono::seconds(0))==std::future_status::ready){
        const auto result=repairTask_.get(); repairing_=false; repairStatus_=result.second;
        const bool wasFixingItems = fixingItems_;
        if (wasFixingItems) { itemsFixStatus_ = result.second; fixingItems_ = false; }
        context.services.game->Refresh(); context.services.launch->Refresh();
        if(!wasFixingItems && !context.services.game->Status().installed)repairStatus_+=" Select your Rocket League folder in Settings.";
        const bool verifiedOnly = result.first && repairStatus_.starts_with("All helper files passed verification");
        PushToast(result.first?ToastTone::Success:ToastTone::Error,
                  wasFixingItems ? (result.first ? "Items and titles ready" : "Connection needs attention") :
                  result.first ? (verifiedOnly ? "Helpers verified" : "Repair complete") : "Repair needs attention",
                  repairStatus_.c_str());
        if(result.first)LogInfo("Repair",repairStatus_);else LogError("Repair",repairStatus_);
    }
    app::Preferences& p = context.state->preferences;
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    const float width = area.GetWidth();
    const auto& c=theme::C();
    const auto game=context.services.game->Status();
    SkipTop(area,m.xl);


        {
            const bool sideBySide=width>=760.f*scale;
            const float cardHeight=m.rowHeight+m.md*2.0f;
            const float cardWidth=sideBySide?(width-m.lg)*.5f:width;
            ImRect playtime(area.Min.x,area.Min.y,area.Min.x+cardWidth,area.Min.y+cardHeight);
            ImRect repairBox=sideBySide
                ? ImRect(playtime.Max.x+m.lg,area.Min.y,area.Max.x,area.Min.y+cardHeight)
                : ImRect(area.Min.x,playtime.Max.y+m.lg,area.Max.x,playtime.Max.y+m.lg+cardHeight);
            Surface(playtime); auto play=Inset(playtime,m.xl,m.md);
            draw::TextIn(ImGui::GetWindowDrawList(),type::Role::BodyStrong,play,c.textPrimary,"RocketSwap playtime");
            draw::TextIn(ImGui::GetWindowDrawList(),type::Role::BodyStrong,
                RightCenter(play,ImVec2(std::round(116.f*scale),play.GetHeight())),
                c.accent,backend::PlaytimeLabel().c_str(),draw::Align::Right);

            Surface(repairBox); auto repairInner=Inset(repairBox,m.xl,m.md);
            ButtonOptions repair;repair.variant=ButtonVariant::Secondary;repair.size=ButtonSize::Small;
            repair.disabled=game.running||repairing_;
            const auto button=RightCenter(repairInner,ImVec2(112.f*scale,ButtonHeight(repair.size))); repairInner.Max.x=button.Min.x-m.lg;
            draw::TextIn(ImGui::GetWindowDrawList(),type::Role::BodyStrong,repairInner,c.textPrimary,"Repair RocketSwap");
            if(Button("##repairLaunch",button,repairing_&&!fixingItems_?"Repairing...":"Repair",repair)) {
                repairing_=true;repairTask_=std::async(std::launch::async,backend::RepairLaunchFiles);
            }
            SkipTop(area,sideBySide?cardHeight:cardHeight*2+m.lg);
        }
    SkipTop(area,m.lg);
    {
        const char* description = "Repair the item and title connection. Close Rocket League first.";
        const float textWidth=width-m.xl*2.0f-120.f*scale-m.lg;
        const float textHeight=type::LineHeight(type::Role::BodyStrong)+m.sm+
            draw::TextWrappedHeight(type::Role::Secondary,textWidth,description);
        auto box=TakeTop(area,std::max(m.rowHeight,textHeight)+m.md*2.0f); Surface(box); auto inner=Inset(box,m.xl,m.md);
        ButtonOptions fix; fix.size=ButtonSize::Small; fix.disabled=game.running||repairing_;
        const auto button=RightCenter(inner,ImVec2(120.f*scale,ButtonHeight(fix.size)));
        inner.Max.x=button.Min.x-m.lg;
        draw::TextIn(ImGui::GetWindowDrawList(),type::Role::BodyStrong,TakeTop(inner,type::LineHeight(type::Role::BodyStrong)+m.sm),c.textPrimary,"Fix items and titles");
        draw::TextWrapped(ImGui::GetWindowDrawList(),type::Role::Secondary,inner.Min,inner.GetWidth(),c.textSecondary,description);
        if(Button("##fixItemsAndTitles",button,fixingItems_?"Fixing...":"Fix connection",fix)) {
            repairing_=true; fixingItems_=true; itemsFixStatus_.clear();
            auto* titles=context.services.titles;
            repairTask_=std::async(std::launch::async,[titles]{return titles->FixItemsAndTitles();});
        }
        if (!itemsFixStatus_.empty()) {
            SkipTop(area,m.md);
            const float height=draw::TextWrappedHeight(type::Role::Secondary,width,itemsFixStatus_.c_str());
            draw::TextWrapped(ImGui::GetWindowDrawList(),type::Role::Secondary,area.Min,width,c.textSecondary,itemsFixStatus_.c_str());
            SkipTop(area,height);
        }
    }
    SkipTop(area,m.xl);

    {
        SectionHeading(TakeTop(area,SectionHeadingHeight("JoyToKey",nullptr,width)+m.lg),"JoyToKey",nullptr);
        if(GetTickCount64()>=joyToKeyCheckAt_){context.services.launch->Refresh();joyToKeyCheckAt_=GetTickCount64()+5000;}
        const bool detected=context.services.launch->JoyToKeyInstalled();
        const bool enabled=context.services.launch->JoyToKeyEnabled();
        ImRect panel=TakeTop(area,88.f*scale);Surface(panel);ImRect inner=Inset(panel,m.xl,m.md);
        ButtonOptions companion;companion.variant=enabled?ButtonVariant::Primary:ButtonVariant::Secondary;
        companion.disabled=!detected||game.running||repairing_;
        const char* label=enabled?"Launch with JoyToKey: On":"Launch with JoyToKey: Off";
        const auto button=RightCenter(inner,ImVec2(ButtonWidth(label,companion),ButtonHeight(companion.size)));inner.Max.x=button.Min.x-m.lg;
        draw::TextIn(ImGui::GetWindowDrawList(),type::Role::BodyStrong,TakeTop(inner,26.f*scale),detected?c.success:c.textSecondary,detected?"Detected":"Not detected");
        draw::TextIn(ImGui::GetWindowDrawList(),type::Role::Caption,inner,c.textSecondary,"Restart JoyToKey automatically when launching Rocket League.");
        if(Button("##joyToKeySetting",button,label,companion))context.services.launch->SetJoyToKeyEnabled(!enabled);
        SkipTop(area,m.x4l);
    }

    // Linear Dark is the single authored interface. Keep installation details
    // here instead of presenting appearance controls that no longer vary.
    {
        context.services.game->Refresh();
        SectionHeading(TakeTop(area, SectionHeadingHeight("Rocket League location", nullptr, width) + m.lg),
                       "Rocket League location", nullptr);
        ImRect panel = TakeTop(area, m.rowHeight + m.md * 2.0f);
        Surface(panel);
        ImRect row = Inset(panel, 0.0f, m.md);
        ButtonOptions pick;
        pick.variant = ButtonVariant::Secondary;
        pick.leadingIcon = icons::Icon::Folder;
        const float buttonWidth = ButtonWidth("Change folder", pick);
        if (Button("##selectRlFolder",
                   ListRow(row, "Rocket League folder",
                           game.installPath.empty() ? "Not selected" : game.installPath.c_str(),
                           buttonWidth),
                   "Change folder", pick))
            context.state->settings.folderSetupOpen = true;
        SkipTop(area, m.x4l);
    }
    {
        SectionHeading(TakeTop(area, SectionHeadingHeight("Certificate", nullptr, width) + m.lg),
                       "Certificate", nullptr);
        const char* description = "Off: approve once and keep it installed. On: remove it when the game closes; Windows asks again next launch.";
        const float textWidth = width - std::round(240.0f * scale);
        const float height = ListRowHeight(description, textWidth);
        ImRect cursor = BeginSettingsPanel(area, height);
        const ImRect row = TakeTop(cursor, height);
        Toggle("##automaticCertificateRemoval",
               ListRow(row, "Automatic certificate removal", description, ToggleSize().x),
               p.automaticCertificateRemoval);
        SkipTop(area, m.x4l);
    }
    {
        SectionHeading(TakeTop(area, SectionHeadingHeight("Discord", nullptr, width) + m.lg),
                       "Discord", nullptr);
        ImRect cursor = BeginSettingsPanel(area, m.rowHeight);
        const ImRect row = TakeTop(cursor, m.rowHeight);
        Toggle("##discordPresence", ListRow(row, "Rich Presence", nullptr, ToggleSize().x),
               p.discordRichPresence);
        SkipTop(area, m.x4l);
    }
    DrawErrorReports(area);
}

namespace {

// "2026-11-26T12:00:00Z" -> "2026-11-26 12:00 UTC".
std::string ReportTime(const std::string& iso) {
    if (iso.size() < 16 || iso[10] != 'T') return iso;
    return iso.substr(0, 10) + " " + iso.substr(11, 5) + " UTC";
}

bool OpenLink(const std::string& url) {
    const int size = MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, nullptr, 0);
    if (size <= 1) return false;
    std::wstring wide(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, wide.data(), size);
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr,
                                                   SW_SHOWNORMAL)) > 32;
}

}  // namespace

void SettingsPage::DrawErrorReports(ImRect& area) {
    const auto& m = theme::M();
    const float width = area.GetWidth();
    const char* intro = "When something goes wrong, RocketSwap prepares a report on this PC. Nothing is sent "
                        "automatically: copy a report, or open it as a GitHub issue to ask for help. Reports list "
                        "your PC's specs and RocketSwap settings, never file paths or account names.";
    SectionHeading(TakeTop(area, SectionHeadingHeight("Error reports", intro, width) + m.lg),
                   "Error reports", intro);
    const ULONGLONG now = GetTickCount64();
    if (now >= reportsRefreshAt_) {
        reports_ = app::RecentDiagnosticReports();
        reportsRefreshAt_ = now + 1000;
    }
    if (reports_.empty()) {
        ImRect cursor = BeginSettingsPanel(area, m.rowHeight);
        ListRow(TakeTop(cursor, m.rowHeight), "No errors recorded", nullptr, 0.0f);
        SkipTop(area, m.x4l);
        return;
    }
    ButtonOptions copy;
    copy.size = ButtonSize::Small;
    ButtonOptions issue = copy;
    issue.variant = ButtonVariant::Subtle;
    const float copyWidth = ButtonWidth("Copy", copy);
    const float issueWidth = ButtonWidth("Report on GitHub", issue);
    const float controls = copyWidth + m.sm + issueWidth;
    const float textWidth = std::max(40.0f, width - m.xl * 2.0f - controls - m.x3l);
    const size_t shown = std::min<size_t>(reports_.size(), 5);
    std::vector<std::string> titles(shown), details(shown);
    std::vector<float> heights(shown);
    float total = 0.0f;
    for (size_t i = 0; i < shown; ++i) {
        const auto& report = reports_[i];
        titles[i] = (report.errorCode.empty() ? std::string{} : report.errorCode + " \xC2\xB7 ") + report.source;
        details[i] = report.message + "\n" + ReportTime(report.occurredAt) +
            (report.occurrences > 1 ? " \xC2\xB7 " + std::to_string(report.occurrences) + " times" : std::string{});
        heights[i] = ListRowHeight(details[i].c_str(), textWidth);
        total += heights[i];
    }
    ImRect cursor = BeginSettingsPanel(area, total);
    for (size_t i = 0; i < shown; ++i) {
        const auto& report = reports_[i];
        const ImRect box = ListRow(TakeTop(cursor, heights[i]), titles[i].c_str(), details[i].c_str(),
                                   controls, false, ButtonHeight(ButtonSize::Small));
        char id[48];
        std::snprintf(id, sizeof(id), "##copyReport%zu", i);
        if (Button(id, ImRect(box.Min, ImVec2(box.Min.x + copyWidth, box.Max.y)), "Copy", copy)) {
            ImGui::SetClipboardText(report.json.c_str());
            PushToast(ToastTone::Success, "Report copied", "Paste it wherever you are asking for help.");
        }
        std::snprintf(id, sizeof(id), "##issueReport%zu", i);
        if (Button(id, ImRect(ImVec2(box.Max.x - issueWidth, box.Min.y), box.Max), "Report on GitHub", issue)) {
            bool includesReport = false;
            const std::string url = app::DiagnosticIssueUrl(report, includesReport);
            if (!includesReport) ImGui::SetClipboardText(report.json.c_str());
            if (!OpenLink(url))
                PushToast(ToastTone::Error, "Could not open your browser", "Copy the report and paste it into a new GitHub issue.");
            else if (!includesReport)
                PushToast(ToastTone::Info, "Report copied", "It is too long for the link. Paste it into the issue.");
        }
    }
    SkipTop(area, m.md);
    ButtonOptions clear;
    clear.variant = ButtonVariant::Ghost;
    clear.size = ButtonSize::Small;
    const ImRect clearRow = TakeTop(area, ButtonHeight(ButtonSize::Small));
    if (Button("##clearReports", ImRect(clearRow.Min, ImVec2(clearRow.Min.x + ButtonWidth("Clear reports", clear), clearRow.Max.y)),
               "Clear reports", clear)) {
        if (app::ClearDiagnosticReports()) {
            reports_.clear();
            PushToast(ToastTone::Success, "Reports cleared", "Saved error reports were deleted from this PC.");
        } else {
            PushToast(ToastTone::Error, "Could not clear reports", "Check your Windows profile and retry.");
        }
    }
    SkipTop(area, m.x4l);
}

void SettingsPage::DrawHealth(ImRect& area, PageContext& context) {
    const auto& metrics = theme::M();
    if (Button("##checkInstallation", TakeTop(area, ButtonHeight(ButtonSize::Medium)), "Check installation")) {
        installationResults_.clear();
        context.services.game->Refresh();
        const auto status = context.services.game->Status();
        const auto cooked = std::filesystem::u8path(status.installPath) / L"TAGame" / L"CookedPCConsole";
        auto add = [&](const char* name, bool ok, const char* pass, const char* fail) {
            installationResults_.push_back({name, ok ? pass : fail, ok});
        };
        std::error_code ec;
        add("Game folder", status.installed, "Ready [RS-D01]", "Select your Rocket League folder. [RS-D01]");
        add("Game state", true, status.running ? "Game running; live item spawning available. Package edits require exiting the game. [RS-D02]" : "Game closed; save and package editing available. [RS-D02]", "");
        bool packages = true;
        for (const auto* file : {L"Startup.upk", L"TAGame.upk", L"GFX_PlayMenuV4_SF.upk"})
            packages &= std::filesystem::is_regular_file(cooked / file, ec);
        add("Game packages", packages, "Required packages found. [RS-D03]", "Verify game files in your launcher. [RS-D03]");
        PWSTR documents = nullptr;
        std::filesystem::path save;
        std::vector<std::filesystem::path> documentFolders;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &documents))) {
            documentFolders.emplace_back(documents);
            CoTaskMemFree(documents);
        }
        if (const auto profile = std::getenv("USERPROFILE")) {
            documentFolders.push_back(std::filesystem::path(profile) / L"Documents");
            documentFolders.push_back(std::filesystem::path(profile) / L"OneDrive/Documents");
        }
        for (const char* key : {"OneDrive", "OneDriveConsumer", "OneDriveCommercial"})
            if (const auto folder = std::getenv(key)) documentFolders.push_back(std::filesystem::path(folder) / L"Documents");
        auto newest = std::filesystem::file_time_type::min();
        for (const auto& documentFolder : documentFolders) {
            const auto base = documentFolder / L"My Games/Rocket League/TAGame";
            for (const auto* platform : {L"SaveDataEpic", L"SaveData"}) {
                const auto folder = base / platform / L"DBE_Production";
                for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
                    if (it->path().extension() == L".save" && it->is_regular_file(ec)) {
                        const auto modified = it->last_write_time(ec);
                        if (!ec && modified > newest) { save = it->path(); newest = modified; }
                    }
                ec.clear();
            }
        }
        add("Save location", !save.empty(), "Save found in your Documents location. [RS-D04]", "Open the game to the main menu, then close it. [RS-D04]");
        auto accessible = [](const std::filesystem::path& path, DWORD access) {
            HANDLE file = CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
            if (file == INVALID_HANDLE_VALUE) return false;
            CloseHandle(file); return true;
        };
        const bool permission = !save.empty() && accessible(save, GENERIC_READ | GENERIC_WRITE) &&
            accessible(save.parent_path(), FILE_ADD_FILE) && accessible(cooked, FILE_ADD_FILE) &&
            accessible(cooked / L"GFX_PlayMenuV4_SF.upk", GENERIC_READ | GENERIC_WRITE);
        add("Permissions", permission, "Save and package access checks passed. [RS-D05]", "Folder access unavailable; check Windows protection settings. [RS-D05]");
        const auto tools = ExeRoot() / L"assets" / L"tools";
        bool helpers = true;
        for (const auto* file : {L"save-data/RocketSwap.SaveDataBridge.exe", L"rank/RocketSwap.RankSpoofBridge.exe",
             L"rank/backend/rank_spoof.exe", L"rank/backend/keys.txt", L"rank/backend/items.json", L"rank/backend/texconv.exe",
             L"rocketswap-textures/RocketSwap.Textures.exe", L"custom-textures/runtime/rocketswap_custom_texture_injector.exe"})
            helpers &= std::filesystem::is_regular_file(tools / file, ec);
        const bool saveHelperCurrent = !helpers ||
            !backend::SaveHelperVersionBlock(tools / L"save-data" / L"RocketSwap.SaveDataBridge.exe");
        add("Feature helpers", helpers && saveHelperCurrent, "Required helper files found. [RS-D06]",
            helpers ? "Save helper is from a different version; use Repair. [RS-D06]"
                    : "Reinstall the complete RocketSwap update. [RS-D06]");
        bool runtimes = true;
        for (const auto* folder : {L"rank", L"rocketswap-textures", L"name-spoof"})
            for (const auto* file : {L"hostfxr.dll", L"hostpolicy.dll", L"coreclr.dll"})
                runtimes &= std::filesystem::is_regular_file(tools / folder / file, ec);
        add("Bundled runtimes", runtimes, "Bundled runtime files found. [RS-D07]", "Runtime files missing; reinstall the update. [RS-D07]");
    }
    SkipTop(area, metrics.md);
    for (const auto& result : installationResults_) {
        const auto row = TakeTop(area, metrics.rowHeight);
        Surface(row);
        CheckRow(row, {result.name.c_str(), result.detail, result.good, !result.good});
    }
    SkipTop(area, metrics.xl);
    const auto&m=theme::M();const float width=area.GetWidth();const auto data=DataRoot();
    context.services.game->Refresh();const auto game=context.services.game->Status();
    const auto root=std::filesystem::u8path(game.installPath);const auto stats=std::filesystem::path(std::getenv("USERPROFILE")?std::getenv("USERPROFILE"):"")/L"Documents"/L"My Games"/L"Rocket League"/L"TAGame"/L"Config"/L"TAStatsAPI.ini";
    bool trackerConnected=false;try{std::ifstream in(data/L"tracker.tsv");std::string line;std::getline(in,line);trackerConnected=line.size()>=2&&line.ends_with("\t1");}catch(...){}
    std::vector<Check> checks{
      {"Rocket League folder",game.installed?game.installPath:"Select the folder containing TAGame and Binaries.",game.installed,false},
      {"Game packages",game.installed&&std::filesystem::is_directory(root/L"TAGame"/L"CookedPCConsole")?"CookedPCConsole is available.":"TAGame\\CookedPCConsole was not found.",game.installed&&std::filesystem::is_directory(root/L"TAGame"/L"CookedPCConsole"),false},
      {"Stats API",ContainsText(stats,"PacketSendRate=15")&&ContainsText(stats,"Port=49123")?"Configured for local match data.":"Launch once through RocketSwap to configure it; restart Rocket League afterward.",ContainsText(stats,"PacketSendRate=15")&&ContainsText(stats,"Port=49123"),true},
      {"Live tracker",trackerConnected?"Rocket League is sending match data.":game.running?"Game is open but no match data is connected yet.":"Starts when Rocket League is launched.",trackerConnected,!game.running},
      {"Overlay runtime","Built into RocketSwap and tied to the app lifecycle.",true,false},
      {"Overlay settings",std::filesystem::is_regular_file(data/L"overlays.tsv")?"Overlay configuration is readable.":"Open Overlays once to create its configuration.",std::filesystem::is_regular_file(data/L"overlays.tsv"),true},
      {"Title swaps",std::filesystem::is_regular_file(data/L"title-swaps.json")?"Title preset data is available.":"No title swap has been prepared yet.",std::filesystem::is_regular_file(data/L"title-swaps.json"),true},
    };
    SectionHeading(TakeTop(area,SectionHeadingHeight("Feature checks","RocketSwap verifies each dependency and explains what needs attention.",width)+m.lg),"Feature checks","RocketSwap verifies each dependency and explains what needs attention.");
    ImRect panel=TakeTop(area,m.rowHeight*checks.size()+m.md*2);Surface(panel);ImRect rows=Inset(panel,0,m.md);for(size_t i=0;i<checks.size();++i){ImRect row=TakeTop(rows,m.rowHeight);CheckRow(row,checks[i]);if(i+1<checks.size())RowDivider(ImRect(panel.Min.x+m.xl,row.Max.y,panel.Max.x-m.xl,row.Max.y));}
    SkipTop(area,PageBottomPadding());
}

void SettingsPage::DrawPresets(ImRect& area, PageContext& context) {
    const auto&m=theme::M();const float width=area.GetWidth();
    SectionHeading(TakeTop(area,SectionHeadingHeight("Portable presets","Create a ZIP you can keep, send to a friend, or import on another PC.",width)+m.lg),"Portable presets","Create a ZIP you can keep, send to a friend, or import on another PC.");
    ImRect panel=TakeTop(area,std::round(188.f*theme::Active().scale()));Surface(panel);ImRect body=Inset(panel,m.xl,m.lg);auto*dl=ImGui::GetWindowDrawList();draw::TextIn(dl,type::Role::Body,TakeTop(body,std::round(48.f*theme::Active().scale())),theme::C().textSecondary,"Includes overlays, FPS overlay, equipped items and title presets. Account identifiers, logs, match history and proxy data are never exported.",draw::Align::Left,false);SkipTop(body,m.lg);
    ButtonOptions primary;primary.variant=ButtonVariant::Primary;primary.leadingIcon=icons::Icon::Package;ButtonOptions secondary;secondary.variant=ButtonVariant::Secondary;secondary.leadingIcon=icons::Icon::Folder;float a=ButtonWidth("Export preset ZIP",primary),b=ButtonWidth("Import preset ZIP",secondary);ImRect buttons=TakeTop(body,ButtonHeight(primary.size));if(Button("##exportPreset",ImRect(buttons.Min.x,buttons.Min.y,buttons.Min.x+a,buttons.Max.y),"Export preset ZIP",primary)){auto file=SaveZipDialog();if(!file.empty()){std::string error;if(ExportPreset(file,context,error))PushToast(ToastTone::Success,"Preset exported","Overlays and equipped items were saved.");else PushToast(ToastTone::Error,"Preset export failed",error.c_str());}}if(Button("##importPreset",ImRect(buttons.Min.x+a+m.md,buttons.Min.y,buttons.Min.x+a+m.md+b,buttons.Max.y),"Import preset ZIP",secondary)){auto file=OpenZipDialog();if(!file.empty()){std::string error;if(ImportPreset(file,context,error))PushToast(ToastTone::Success,"Preset imported","Equipped items and visual settings were applied.");else PushToast(ToastTone::Error,"Preset import failed",error.c_str());}}
    SkipTop(area,m.x3l);SectionHeading(TakeTop(area,SectionHeadingHeight("Share safely",nullptr,width)+m.lg),"Share safely",nullptr);ImRect note=TakeTop(area,std::round(104.f*theme::Active().scale()));Surface(note);draw::TextIn(dl,type::Role::Body,Inset(note,m.xl,m.lg),theme::C().textSecondary,"Preset imports use a strict file whitelist. Extra files inside a ZIP are ignored, and files are limited in size before extraction.",draw::Align::Left,false);SkipTop(area,PageBottomPadding());
}

void SettingsPage::DrawFolderSetup(PageContext& context) {
    auto&s=context.state->settings;if(s.folderSetupOpen){OpenModal("Rocket League folder");s.folderSetupOpen=false;}
    bool required=true;{std::ifstream saved(DataRoot()/L"game-path.txt",std::ios::binary);std::string selected;std::getline(saved,selected);if(!selected.empty())required=!ValidGameFolder(std::filesystem::u8path(selected));}
    ModalOptions options;options.title="Select the rocketleague folder";options.description="Choose the folder named rocketleague that contains TAGame and Binaries. RocketSwap can check the usual Epic Games and Steam locations for you.";options.icon=icons::Icon::Folder;options.width=620.0f*theme::Active().scale();options.showCloseButton=!required;options.closeOnEscape=!required;
    const auto&m=theme::M();const float bodyHeight=m.rowHeight*3+m.md*2;const ModalFrame frame=BeginModal("Rocket League folder",options,bodyHeight,ButtonHeight(ButtonSize::Medium));if(!frame.open){EndModal(frame);return;}
    auto save=[&](const std::filesystem::path& folder,const char* source){
        // A launch in progress keeps the folder it started with.
        if(backend::LaunchSelectionLocked()){PushToast(ToastTone::Error,"Launch in progress","Wait for RocketSwap to finish preparing the game, then change the Rocket League folder.");return;}
        if(!SaveGameFolder(folder)){PushToast(ToastTone::Error,"Rocket League folder not found",(std::string(source)+" was checked, but TAGame and Binaries were not found there.").c_str());return;}context.services.game->Refresh();PushToast(ToastTone::Success,"Rocket League folder saved","Rocket League's game folder is ready.");CloseModal();};
    ImRect body=frame.body;struct Location{const char* name;const char* path;std::filesystem::path folder;};const Location locations[]={{"Epic Games","C:\\Program Files\\Epic Games\\rocketleague",L"C:\\Program Files\\Epic Games\\rocketleague"},{"Steam","C:\\Program Files (x86)\\Steam\\steamapps\\common\\rocketleague",L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\rocketleague"}};
    ButtonOptions use;use.variant=ButtonVariant::Secondary;for(int i=0;i<2;++i){ImRect row=TakeTop(body,m.rowHeight);const float bw=ButtonWidth("Auto-detect",use);char id[32];std::snprintf(id,sizeof(id),"##autoFolder%d",i);if(Button(id,ListRow(row,locations[i].name,locations[i].path,bw),"Auto-detect",use))save(locations[i].folder,locations[i].name);RowDivider(ImRect(frame.body.Min.x,row.Max.y,frame.body.Max.x,row.Max.y));}
    ImRect other=TakeTop(body,m.rowHeight);ButtonOptions browse;browse.variant=ButtonVariant::Secondary;browse.leadingIcon=icons::Icon::Folder;const float browseW=ButtonWidth("Browse...",browse);if(Button("##browseRlFolder",ListRow(other,"Another location","Select the folder named rocketleague.",browseW),"Browse...",browse)){auto folder=PickFolder();if(!folder.empty())save(folder,"The selected folder");}
    if(!required){ButtonOptions later;later.variant=ButtonVariant::Ghost;const float laterW=ButtonWidth("Cancel",later);if(Button("##folderLater",ImRect(frame.footer.Max.x-laterW,frame.footer.Min.y,frame.footer.Max.x,frame.footer.Max.y),"Cancel",later))CloseModal();}EndModal(frame);
}

#if 0  // Hidden until these preferences have real application-level implementations.
void SettingsPage::DrawApplication(ImRect& area, PageContext& context) {
    app::Preferences& p = context.state->preferences;
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    const float width = area.GetWidth();

    struct Row {
        const char* title;
        const char* description;
        bool* value;
    };
    const Row rows[] = {
        {"Launch on sign in", "Start RocketSwap automatically when you sign in to Windows.",
         &p.launchOnStartup},
        {"Minimise to the notification area",
         "Closing the window keeps RocketSwap running in the background.", &p.minimiseToTray},
        {"Confirm destructive actions",
         "Ask before restoring files or removing installed content.", &p.confirmDestructive},
    };

    SectionHeading(TakeTop(area, SectionHeadingHeight("Preferences", nullptr, width) + m.lg),
                   "Preferences", nullptr);

    const float textWidth = width - std::round(240.0f * scale);
    float height = 0.0f;
    for (const Row& row : rows) {
        height += ListRowHeight(row.description, textWidth);
    }
    ImRect cursor = BeginSettingsPanel(area, height);

    for (size_t i = 0; i < std::size(rows); ++i) {
        const ImRect row = TakeTop(cursor, ListRowHeight(rows[i].description, textWidth));
        char id[48];
        std::snprintf(id, sizeof(id), "##pref%zu", i);
        Toggle(id, ListRow(row, rows[i].title, rows[i].description, ToggleSize().x),
               *rows[i].value);
        if (i + 1 < std::size(rows)) {
            RowDivider(ImRect(area.Min.x + m.xl, row.Max.y, area.Max.x - m.xl, row.Max.y));
        }
    }
    SkipTop(area, m.x4l);
}

void SettingsPage::DrawLanguage(ImRect& area, PageContext& context) {
    app::Preferences& p = context.state->preferences;
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    const float width = area.GetWidth();

    SectionHeading(
        TakeTop(area, SectionHeadingHeight(
                          "Language",
                          "Interface language. Rocket League content keeps the game's own "
                          "naming.",
                          width) +
                          m.lg),
        "Language",
        "Interface language. Rocket League content keeps the game's own naming.");

    ImRect cursor = BeginSettingsPanel(area, m.rowHeight);
    const ImRect row = TakeTop(cursor, m.rowHeight);
    DropdownOptions options;
    options.leadingIcon = icons::Icon::Globe;
    options.maxMenuHeight = std::round(280.0f * scale);
    if (Dropdown("##language", ListRow(row, "Display language", nullptr,
                                       std::round(260.0f * scale)),
                 Languages(), p.languageIndex, options)) {
        PushToast(ToastTone::Info, "Language selected",
                  "Translations are applied once the localisation files are ported.");
    }
    SkipTop(area, m.x4l);
}

#endif

void SettingsPage::DrawAbout(ImRect& area, PageContext& context) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    const float width = area.GetWidth();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    SectionHeading(TakeTop(area, SectionHeadingHeight("About", nullptr, width) + m.lg), "About",
                   nullptr);

    // --- identity card -----------------------------------------------------
    {
        const ImRect panel = TakeTop(area, std::round(104.0f * scale));
        Surface(panel);
        ImRect inner = Inset(panel, m.x3l, m.xxl);

        const float mark = std::round(48.0f * scale);
        const ImRect markBox = LeftCenter(inner, ImVec2(mark, mark));
        const platform::Texture logo = context.Image("images/logo.png");
        if (logo.valid()) {
            draw::ImageCover(dl, logo.id, logo.size, markBox, m.radiusMd);
        } else {
            draw::Rect(dl, markBox, c.accent, m.radiusMd);
        }
        inner.Min.x = markBox.Max.x + m.xl;

        const float titleHeight = type::LineHeight(type::Role::SectionTitle);
        const float captionHeight = type::LineHeight(type::Role::Secondary);
        float y = std::round(inner.GetCenter().y - (titleHeight + captionHeight) * 0.5f);
        draw::Text(dl, type::Role::SectionTitle, ImVec2(inner.Min.x, y), c.textPrimary,
                   "RocketSwap");
        draw::Text(dl, type::Role::Secondary, ImVec2(inner.Min.x, y + titleHeight),
                   c.textSecondary, "Version 2.3.2");

        BadgeOptions badge;
        badge.tone = BadgeTone::Accent;
        badge.compact = true;
        const float badgeWidth = BadgeWidth("Desktop", badge);
        StatusBadgeIn(RightCenter(inner, ImVec2(badgeWidth, BadgeHeight(badge))), "Desktop",
                      badge);
        SkipTop(area, m.x3l);
    }

    // --- build details -----------------------------------------------------
    {
        const float rowHeight = type::LineHeight(type::Role::Body) + m.md;
        ImRect cursor = BeginSettingsPanel(area, rowHeight * 4.0f + m.md * 2.0f);
        cursor = Inset(cursor, m.xl, m.md);

        char imguiVersion[64];
        std::snprintf(imguiVersion, sizeof(imguiVersion), "Dear ImGui %s", IMGUI_VERSION);

        KeyValue(TakeTop(cursor, rowHeight), "Renderer", "Direct3D 11");
        KeyValue(TakeTop(cursor, rowHeight), "Interface layer", imguiVersion);
        KeyValue(TakeTop(cursor, rowHeight), "Typeface", "Inter (SIL Open Font License)");
        KeyValue(TakeTop(cursor, rowHeight), "Platform", "Windows x64");
        SkipTop(area, m.x4l);
    }
}

void SettingsPage::Draw(const ImRect& content, PageContext& context) {
    app::SettingsState& s = context.state->settings;
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();

    ImRect area = PageContentRect(content);
    const float width = area.GetWidth();

    {
        const ImRect header =
            TakeTop(area, PageHeaderHeight(app::PageDescription(app::PageId::Settings), width));
        PageHeader(header, app::Tr("Settings"), app::PageDescription(app::PageId::Settings));
    }

    area.Max.y = content.Max.y - m.pagePadY;

    if(s.sectionIndex<0 || s.sectionIndex>=static_cast<int>(kSections.size()))s.sectionIndex=0;
    const bool wide = width > std::round(760.0f * scale);
    if (wide) {
        const ImRect nav = TakeLeft(area, std::round(200.0f * scale));
        area.Min.x += m.x4l;
        DrawSectionNav(nav, context);
    } else {
        std::vector<std::string> labels;
        for (const Section& section : kSections) {
            labels.push_back(app::Tr(section.label));
        }
        SegmentedOptions options;
        options.compact = true;
        SegmentedControl("##settingsTabs", TakeTop(area, SegmentedHeight(options)), labels,
                         s.sectionIndex, options);
        SkipTop(area, m.xl);
    }

    ImGui::SetCursorScreenPos(area.Min);
    if (BeginScrollArea("##settingsScroll", area.GetSize())) {
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ImRect body(origin.x, origin.y, origin.x + area.GetWidth() - m.xl, origin.y + 1.0e5f);

        switch (s.sectionIndex) {
            case 3: DrawBackgrounds(body, context); break;
            case 2: DrawHealth(body, context); break;
            case 1: DrawLanguageSettings(body, context); break;
            case 0:
            default: DrawSettings(body, context); break;
        }
        ReserveTo(body.Min.y);
    }
    EndScrollArea();
    DrawFolderSetup(context);
}

void SettingsPage::DrawLanguageSettings(ImRect& area, PageContext& context) {
    auto& preferences = context.state->preferences;
    const auto& m = theme::M(); const float scale = theme::Active().scale();
    SectionHeading(TakeTop(area, SectionHeadingHeight(app::Tr("Language"),
        "Choose the language used by RocketSwap navigation and core actions.", area.GetWidth()) + m.lg),
        app::Tr("Language"), "Choose the language used by RocketSwap navigation and core actions.");
    ImRect panel = TakeTop(area, m.rowHeight + m.md * 2.0f); Surface(panel);
    ImRect row = Inset(panel, 0.0f, m.md);
    static const std::vector<DropdownFlag> languageFlags = {
        DropdownFlag::England, DropdownFlag::Spain, DropdownFlag::France, DropdownFlag::Germany};
    DropdownOptions options;
    options.flags = &languageFlags;
    options.maxMenuHeight = std::round(240.0f * scale);
    if (Dropdown("##activeLanguage",
                 ListRow(row, app::Tr("Display language"), nullptr, std::round(250.0f * scale)),
                 app::LanguageNames(), preferences.languageIndex, options)) {
        app::SetLanguage(preferences.languageIndex);
        PushToast(ToastTone::Success, "Language updated",
                  "Navigation and core application actions were translated immediately.");
    }
    SkipTop(area, m.x4l);
}

void SettingsPage::DrawBackgrounds(ImRect& area, PageContext& context) {
    const auto& m = theme::M();
    SectionHeading(TakeTop(area, SectionHeadingHeight("Backgrounds", nullptr, area.GetWidth()) + m.lg),
                   "Backgrounds", nullptr);
    ImRect panel = TakeTop(area, m.rowHeight + m.md * 2.0f);
    Surface(panel);
    ImRect row = Inset(panel, 0.0f, m.md);
    const auto& choices = AnimatedBackgroundNames();
    DropdownOptions options;
    options.maxMenuHeight = std::round(300.0f * theme::Active().scale());
    Dropdown("##animatedBackground",
             ListRow(row, "Page background", nullptr, std::round(250.0f * theme::Active().scale())),
             choices, context.state->preferences.animatedBackground, options);
    SkipTop(area, m.xl);
    SkipTop(area, m.x4l);
}

}  // namespace rs::ui
