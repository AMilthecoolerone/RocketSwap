#include "ui/pages/SettingsPage.h"
#include "backend/GraphicsSettings.h"
#include "app/GameFpsOverlay.h"

#include <algorithm>
#include "backend/LaunchSupport.h"
#include "backend/LaunchPreparation.h"
#include "backend/GameInstallPath.h"
#include "backend/EpicGameInstall.h"
#include "backend/SaveHelperVersion.h"
#include "app/HolidayEvent.h"
#include "app/NewYear.h"
#include "ui/ConsoleLog.h"
#include <array>
#include <cmath>
#include <cstdio>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <windows.h>
#include <shellapi.h>
#include <commdlg.h>
#include <shlobj.h>
#include <miniz.h>
#include <nlohmann/json.hpp>

#include "ui/components/Button.h"
#include "ui/components/Dropdown.h"
#include "ui/components/PageHeader.h"
#include "ui/components/Modal.h"
#include "ui/components/Panel.h"
#include "ui/components/Tabs.h"
#include "ui/components/StatusBadge.h"
#include "ui/components/HolidayEventModal.h"
#include "ui/components/Toast.h"
#include "ui/components/Toggle.h"
#include "ui/components/Tooltip.h"
#include "ui/core/AnimatedBackground.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"
#include "app/Localization.h"
#include "app/DiagnosticReporting.h"
#include "update/GameKeys.h"

namespace rs::ui {
namespace {

constexpr std::array kSections{"General", "Language", "Feature checks", "Appearance", "Performance"};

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
std::wstring OpenFontDialog() { wchar_t file[32768]{}; OPENFILENAMEW o{sizeof(o)};o.hwndOwner=GetActiveWindow();o.lpstrFile=file;o.nMaxFile=32768;o.lpstrFilter=L"Font files (*.ttf;*.otf)\0*.ttf;*.otf\0\0";o.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;return GetOpenFileNameW(&o)?file:L""; }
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
std::filesystem::path EnvironmentFolder(const wchar_t* name){wchar_t value[32768]{};const DWORD length=GetEnvironmentVariableW(name,value,32768);return length&&length<32768?std::filesystem::path(value):std::filesystem::path{};}
// Epic's install records, then Program Files\Epic Games (older launchers) and %USERPROFILE%\Epic Games (newer launchers).
std::filesystem::path DetectEpicGameFolder(){return backend::FindEpicGameFolder(EnvironmentFolder(L"PROGRAMDATA"),EnvironmentFolder(L"ProgramFiles"),EnvironmentFolder(L"USERPROFILE"));}
bool ValidGameFolder(const std::filesystem::path& folder){return !backend::NormalizeGameInstallRoot(folder).empty();}
bool SaveGameFolder(const std::filesystem::path& folder){const auto game=backend::NormalizeGameInstallRoot(folder);if(game.empty())return false;std::error_code ec;std::filesystem::create_directories(DataRoot(),ec);std::ofstream out(DataRoot()/L"game-path.txt",std::ios::binary|std::ios::trunc);const auto path=game.u8string();out.write(reinterpret_cast<const char*>(path.data()),static_cast<std::streamsize>(path.size()));return static_cast<bool>(out);}

// Reserves a settings panel of the given row heights and paints the surface.
ImRect BeginSettingsPanel(ImRect& area, float contentHeight) {
    const theme::Metrics& m = theme::M();
    const ImRect panel = TakeTop(area, contentHeight + m.md * 2.0f);
    Surface(panel);
    return Inset(panel, 0.0f, m.md);
}

void DrawPerformance(ImRect& area, PageContext& context) {
    static graphics::Config config;
    static int preset = 0;
    static bool attempted = false;
    static bool hasBackup = false;
    static std::string error;
    const auto& m = theme::M();
    const auto width = area.GetWidth();
    const float control = (std::min)(210.f * theme::Active().scale(), width * .42f);
    auto heading = [&](const char* title, const char* text) {
        SectionHeading(TakeTop(area, SectionHeadingHeight(title, text, width) + m.md), title, text);
    };
    auto row = [&](ImRect& group, const char* label, float size, float h) {
        auto bounds = TakeTop(group, m.rowHeight);
        if (group.GetHeight() > m.rowHeight * .5f) RowDivider(ImRect(bounds.Min.x, bounds.Max.y, bounds.Max.x, bounds.Max.y + 1), m.xl);
        return ListRow(bounds, label, nullptr, size, false, h);
    };
    auto button = [&](ImRect& group, const char* title, const char* label, bool disabled, bool primary = false) {
        ButtonOptions options;
        options.size = ButtonSize::Small;
        options.disabled = disabled;
        options.variant = primary ? ButtonVariant::Primary : ButtonVariant::Secondary;
        return Button(title, row(group, title, ButtonWidth(label, options), ButtonHeight(options.size)), label, options);
    };
    auto reload = [&] {
        attempted = true;
        try {
            PWSTR docs = nullptr;
            if (FAILED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &docs)))
                throw std::runtime_error("Windows could not locate Documents.");
            std::filesystem::path path(docs);
            CoTaskMemFree(docs);
            config.Load(path / L"My Games/Rocket League/TAGame/Config/TASystemSettings.ini");
            hasBackup = std::filesystem::is_regular_file(config.Backup());
            preset = 0;
            error.clear();
        } catch (const std::exception& e) { error = e.what(); }
    };
    if (!attempted) reload();
    auto& fps = app::GameFpsOverlay::Instance();
    const auto sample = fps.Comparison();
    char summary[256]{};
    if (sample.slot)
        std::snprintf(summary, sizeof(summary), "Return to Rocket League. %d seconds of gameplay remaining, including warm-up. If stuck, check the FPS overlay.", int(std::ceil((30000.0 - sample.elapsed) / 1000.0)));
    else if (sample.after)
        std::snprintf(summary, sizeof(summary), "Before %.1f FPS    /    After %.1f FPS    /    Change %+.1f%%", sample.before, sample.after, (sample.after / sample.before - 1) * 100);
    else if (sample.before)
        std::snprintf(summary, sizeof(summary), "Baseline %.1f FPS. Apply your changes with the game closed, then repeat the same scene.", sample.before);
    else
        std::snprintf(summary, sizeof(summary), "In Free Play, start a test and return to the game. Compare the same 30 seconds after a 5-second warm-up. Keep RocketSwap open.");
    heading("Compare FPS", summary);
    auto tests = BeginSettingsPanel(area, m.rowHeight * (sample.slot ? 2 : 3));
    bool enabled = fps.enabled() || sample.slot != 0;
    ToggleOptions toggle;
    toggle.disabled = sample.slot != 0;
    if (Toggle("##perfOverlay", row(tests, "FPS overlay", ToggleSize().x, ToggleSize().y), enabled, toggle))
        fps.SetEnabled(enabled);
    if (sample.slot) {
        if (button(tests, "Recording with FPS overlay", "Cancel", false)) fps.Measure(0);
    } else {
        if (button(tests, "Before changes", sample.before ? "Retake baseline" : "Start baseline", false)) fps.Measure(1);
        if (button(tests, "After changes", "Compare", !sample.before)) fps.Measure(2);
    }
    SkipTop(area, m.x3l);
    if (!error.empty()) {
        heading("Graphics unavailable", error.c_str());
        auto retry = BeginSettingsPanel(area, m.rowHeight);
        if (button(retry, "Read settings again", "Reload", false)) reload();
        return;
    }
    context.services.game->Refresh();
    const bool running = context.services.game->Status().running;
    const bool blocked = running || sample.slot != 0;
    heading("Rocket League graphics", running ? "Close Rocket League to apply or restore settings." :
        "Try Competitive at 85% render scale. Lower scales soften the image. Dynamic lighting stays unchanged for underglow.");
    static const std::vector<std::string> names{"Custom", "Potato", "Competitive", "Balanced", "Ultra"};
    auto actions = BeginSettingsPanel(area, m.rowHeight * 4);
    if (Dropdown("##graphicsPreset", row(actions, "Preset", control, DropdownHeight()), names, preset) && preset)
        config.Select(graphics::Preset(preset));
    auto save = [&](bool restore) {
        try {
            config.Save(restore, running);
            hasBackup = true;
            if (restore) preset = 0;
            PushToast(ToastTone::Success, restore ? "Original graphics restored" : "Graphics applied", "Launch Rocket League to check the result.");
        } catch (const std::exception& e) { PushToast(ToastTone::Error, "Could not apply graphics", e.what()); }
    };
    if (button(actions, "Back up and apply changes", "Apply", blocked || config.current == config.pending, true)) save(false);
    if (button(actions, "Original graphics settings", "Restore", blocked || !hasBackup)) save(true);
    if (button(actions, "Discard edits and read game settings", "Reload", false)) reload();
    SkipTop(area, m.x3l);
    heading("Fine tuning", "Adjust individual settings before applying. Reload if you changed options in the game.");
    static constexpr std::array labels{"Dynamic shadows", "Motion blur", "Depth of field", "Ambient occlusion", "Bloom", "Light shafts", "Lens flares", "Distortion", "VSync"};
    static const std::array<std::vector<std::string>, 4> choices{{
        {"50%", "60%", "70%", "75%", "80%", "85%", "90%", "95%", "100%"},
        {"Low", "Medium", "High"}, {"High", "Low"}, {"1x", "2x", "4x", "8x", "16x"}
    }};
    static const std::array<std::vector<int>, 4> numbers{{
        {50,60,70,75,80,85,90,95,100}, {0,1,2}, {0,1}, {1,2,4,8,16}
    }};
    static constexpr std::array titles{"Render scale", "Detail mode", "Particle detail", "Anisotropic filtering"};
    const auto count = std::count_if(config.pending.begin(), config.pending.end(), [](const auto& v){ return !v.empty(); });
    auto options = BeginSettingsPanel(area, m.rowHeight * static_cast<float>(count));
    for (size_t i = 0; i < choices.size(); ++i) {
        auto& value = config.pending[labels.size() + i];
        if (value.empty()) continue;
        const auto& list = numbers[i];
        const auto it = std::find(list.begin(), list.end(), std::atoi(value.c_str()));
        int selected = it == list.end() ? -1 : static_cast<int>(it - list.begin());
        DropdownOptions opt;
        opt.placeholder = value.c_str();
        if (Dropdown(titles[i], row(options, titles[i], control, DropdownHeight()), choices[i], selected, opt)) {
            value = std::to_string(list[selected]) + (i ? "" : ".000000");
            preset = 0;
        }
    }
    for (size_t i = 0; i < labels.size(); ++i) {
        auto& value = config.pending[i];
        if (value.empty()) continue;
        bool on = _stricmp(value.c_str(), "True") == 0 || value == "1";
        if (Toggle(graphics::keys[i], row(options, labels[i], ToggleSize().x, ToggleSize().y), on)) {
            value = on ? "True" : "False";
            preset = 0;
        }
    }
    SkipTop(area, m.xl);
}

}  // namespace

std::wstring ShowSavePresetDialog() { return SaveZipDialog(); }
std::wstring ShowOpenPresetDialog() { return OpenZipDialog(); }
bool ExportPresetArchive(const std::filesystem::path& path, PageContext& context,
                         std::string& error) { return ExportPreset(path, context, error); }
bool ImportPresetArchive(const std::filesystem::path& path, PageContext& context,
                         std::string& error) { return ImportPreset(path, context, error); }

SettingsPage::~SettingsPage() {
    if (guidedRepairTask_.valid()) guidedRepairTask_.wait();
    if (repairTask_.valid()) repairTask_.wait();
}

void SettingsPage::StartGuidedRepair(PageContext& context) {
    if (guidedRepairTask_.valid()) guidedRepairTask_.wait();
    auto shared = std::make_shared<GuidedRepairShared>();
    shared->steps = {
        {"Install location", "Checking RocketSwap folder...", RepairStepStatus::Pending, false, 0.0f},
        {"Helper files", "Verifying bundled helpers...", RepairStepStatus::Pending, false, 0.0f},
        {"Game keys", "Checking encryption keys...", RepairStepStatus::Pending, false, 0.0f},
        {"Rocket League folder", "Checking launcher install path...", RepairStepStatus::Pending, false, 0.0f},
        {"Saved state files", "Checking local JSON and cache files...", RepairStepStatus::Pending, false, 0.0f},
        {"Local ports", "Checking ports 443 and 8025...", RepairStepStatus::Pending, false, 0.0f},
        {"Item & title connection", "Verifying local connection...", RepairStepStatus::Pending, false, 0.0f},
    };
    guidedRepair_ = shared;
    repairAnims_.assign(shared->steps.size(), RepairStepAnim{});
    repairDropdownOpen_ = true;
    guidedRepairToastSent_ = false;
    repairVisibleSteps_ = 1;
    repairing_ = true;
    fixingItems_ = false;

    const std::filesystem::path assetsDir = std::filesystem::u8path(context.assetsDir);
    auto* titles = context.services.titles;

    guidedRepairTask_ = std::async(std::launch::async, [shared, assetsDir, titles]() {
        auto runStep = [&](size_t idx, auto&& fn) {
            {
                std::scoped_lock lk(shared->mutex);
                shared->steps[idx].status = RepairStepStatus::Running;
                shared->steps[idx].progress = 0.05f;
            }
            backend::RepairCheckOutcome outcome;
            try {
                outcome = fn();
            } catch (const std::exception& e) {
                outcome = {false, false, std::string("Check failed: ") + e.what()};
            } catch (...) {
                outcome = {false, false, "Check failed unexpectedly."};
            }
            {
                std::scoped_lock lk(shared->mutex);
                auto& s = shared->steps[idx];
                s.status = outcome.ok ? RepairStepStatus::Passed : RepairStepStatus::Failed;
                s.fixed = outcome.fixed;
                s.detail = outcome.detail;
                s.progress = 1.0f;
                if (!outcome.ok) shared->allOk = false;
                if (outcome.fixed) shared->fixedCount++;
            }
        };

        runStep(0, []() { return backend::RepairCheckInstallLocation(); });
        runStep(1, [&]() {
            return backend::RepairCheckHelperFiles([&](float p) {
                std::scoped_lock lk(shared->mutex);
                shared->steps[1].progress = std::clamp(p, 0.05f, 0.99f);
            });
        });
        runStep(2, [&]() { return backend::RepairCheckGameKeys(assetsDir); });
        runStep(3, []() { return backend::RepairCheckGameFolder(); });
        runStep(4, []() { return backend::RepairCheckSavedState(); });
        runStep(5, []() { return backend::RepairCheckLocalPorts(); });
        runStep(6, [&]() -> backend::RepairCheckOutcome {
            if (!titles) return {true, false, "Connection service idle."};
            const auto res = titles->FixItemsAndTitles();
            return {res.first, false, res.second};
        });

        std::scoped_lock lk(shared->mutex);
        int failedCount = 0;
        for (const auto& s : shared->steps) {
            if (s.status == RepairStepStatus::Failed) ++failedCount;
        }
        if (failedCount > 0) {
            shared->summary = std::to_string(failedCount) +
                (failedCount == 1 ? " check needs attention. See details below." : " checks need attention. See details below.");
        } else if (shared->fixedCount > 0) {
            shared->summary = "Repair complete. Fixed " + std::to_string(shared->fixedCount) +
                (shared->fixedCount == 1 ? " issue." : " issues.");
        } else {
            shared->summary = "All " + std::to_string(shared->steps.size()) + " checks passed. No issues found.";
        }
        shared->finished = true;
    });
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
    auto& preferences = context.state->preferences;
    const auto& m = theme::M();
    const auto& c = theme::C();
    auto* dl = ImGui::GetWindowDrawList();
    context.services.game->Refresh();
    const auto game = context.services.game->Status();
    if (GetTickCount64() >= joyToKeyCheckAt_) {
        context.services.launch->Refresh();
        joyToKeyCheckAt_ = GetTickCount64() + 5000;
    }
    const float width = area.GetWidth();
    const auto heading = [&](const char* label) {
        SectionHeading(TakeTop(area, SectionHeadingHeight(label, nullptr, width) + m.md), label, nullptr);
    };
    const auto height = [&](const char* description, float controlWidth) {
        return ListRowHeight(description, width - m.xl * 2.0f - m.x3l - controlWidth);
    };
    const auto row = [&](ImRect& group, float rowHeight, const char* label, const char* description,
                         float controlWidth, float controlHeight, bool divider) {
        const ImRect bounds = TakeTop(group, rowHeight);
        if (divider) RowDivider(bounds, m.xl);
        return ListRow(bounds, label, description, controlWidth, false, controlHeight);
    };
    const auto note = [&](const std::string& message) {
        if (message.empty()) return;
        SkipTop(area, m.md);
        const ImRect text = Inset(area, m.xl, 0.0f);
        SkipTop(area, draw::TextWrapped(dl, type::Role::Caption, text.Min, text.GetWidth(),
                                        c.textSecondary, message.c_str()));
    };

    ButtonOptions action;
    action.size = ButtonSize::Small;
    action.variant = ButtonVariant::Secondary;
    heading("Game setup");
    const char* folder = game.installPath.empty() ? "Not selected" : game.installPath.c_str();
    const float folderWidth = ButtonWidth("Change folder", action);
    const float folderHeight = height(folder, folderWidth);
    const bool joyDetected = context.services.launch->JoyToKeyInstalled();
    const bool joyEnabled = context.services.launch->JoyToKeyEnabled();
    const char* joyHelp = joyDetected ? "Restart JoyToKey automatically when launching Rocket League."
                                     : "JoyToKey was not detected.";
    const char* joyLabel = joyEnabled ? "Turn off" : "Turn on";
    const float joyWidth = ButtonWidth(joyLabel, action);
    const float joyHeight = height(joyHelp, joyWidth);
    auto gameRows = BeginSettingsPanel(area, folderHeight + joyHeight);
    if (Button("##selectRlFolder", row(gameRows, folderHeight, "Rocket League folder", folder,
                                      folderWidth, ButtonHeight(action.size), false), "Change folder", action))
        context.state->settings.folderSetupOpen = true;
    auto companion = action;
    companion.disabled = !joyDetected || game.running || repairing_;
    if (Button("##joyToKeySetting", row(gameRows, joyHeight, "Launch with JoyToKey", joyHelp,
                                       joyWidth, ButtonHeight(action.size), true), joyLabel, companion))
        context.services.launch->SetJoyToKeyEnabled(!joyEnabled);
    SkipTop(area, m.x3l);

    heading("Maintenance");
    const char* repairLabel = repairing_ && !fixingItems_ ? "Repairing..." : "Repair";
    const char* fixLabel = fixingItems_ ? "Fixing..." : "Fix connection";
    const char* fixHelp = "Repair the item and title connection. Close Rocket League first.";
    const float repairWidth = ButtonWidth(repairLabel, action);
    const float fixWidth = ButtonWidth(fixLabel, action);
    const float fixHeight = height(fixHelp, fixWidth);
    const char* uninstallHelp = game.running ? "Close Rocket League first." :
        "Close RocketSwap and open Uninstall.exe.";
    const float uninstallWidth = ButtonWidth("Uninstall", action);
    const float uninstallHeight = height(uninstallHelp, uninstallWidth);

    // Snapshot & animate guided repair dropdown before laying out Maintenance panel
    std::vector<RepairStepData> repairStepsSnapshot;
    bool repairBackendFinished = false;
    bool repairAllOk = true;
    std::string repairSummary;
    if (guidedRepair_) {
        std::scoped_lock lk(guidedRepair_->mutex);
        repairStepsSnapshot = guidedRepair_->steps;
        repairBackendFinished = guidedRepair_->finished;
        repairAllOk = guidedRepair_->allOk;
        repairSummary = guidedRepair_->summary;
    }

    const float scale = theme::Active().scale();
    auto withAlpha = [](ImU32 col, float a) -> ImU32 {
        const unsigned int baseA = (col >> IM_COL32_A_SHIFT) & 0xFFu;
        const unsigned int nextA = static_cast<unsigned int>(std::clamp(a, 0.0f, 1.0f) * static_cast<float>(baseA));
        return (col & ~(0xFFu << IM_COL32_A_SHIFT)) | (nextA << IM_COL32_A_SHIFT);
    };
    const float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.001f, 0.05f);
    const float stepRowH = std::round(44.0f * scale);
    const float dropPadTop = std::round(8.0f * scale);
    const float dropPadBottom = std::round(10.0f * scale);
    float targetDropH = 0.0f;

    if (repairDropdownOpen_ && !repairStepsSnapshot.empty()) {
        if (repairAnims_.size() != repairStepsSnapshot.size()) {
            repairAnims_.assign(repairStepsSnapshot.size(), RepairStepAnim{});
        }
        const int totalSteps = static_cast<int>(repairStepsSnapshot.size());
        repairVisibleSteps_ = std::clamp(repairVisibleSteps_, 1, totalSteps);

        // Animate each revealed check row sequentially so every step shows:
        // empty circle -> filling progress ring -> green checkmark -> next row drops down.
        for (int i = 0; i < repairVisibleSteps_; ++i) {
            const auto& step = repairStepsSnapshot[static_cast<size_t>(i)];
            auto& anim = repairAnims_[static_cast<size_t>(i)];
            anim.reveal += (1.0f - anim.reveal) * (1.0f - std::exp(-14.0f * dt));
            if (anim.reveal > 0.995f) anim.reveal = 1.0f;

            const bool done = (step.status == RepairStepStatus::Passed || step.status == RepairStepStatus::Failed);
            if (anim.reveal >= 0.40f) {
                if (done) {
                    anim.progress = std::min(1.0f, anim.progress + dt * 3.4f);
                } else if (step.status == RepairStepStatus::Running) {
                    const float targetP = std::max(step.progress, std::min(0.86f, anim.progress + dt * 1.15f));
                    anim.progress += (targetP - anim.progress) * (1.0f - std::exp(-9.0f * dt));
                } else {
                    const float targetP = std::min(0.25f, anim.progress + dt * 0.7f);
                    anim.progress = targetP;
                }
            }
            if (done && anim.progress >= 0.985f) {
                anim.progress = 1.0f;
                anim.check = std::min(1.0f, anim.check + dt * 6.5f);
            }
        }

        // Advance to reveal the next check row only once the current row's checkmark finishes
        if (repairVisibleSteps_ < totalSteps) {
            const auto& curAnim = repairAnims_[static_cast<size_t>(repairVisibleSteps_ - 1)];
            if (curAnim.check >= 0.85f) {
                ++repairVisibleSteps_;
            }
        } else if (repairBackendFinished && !guidedRepairToastSent_) {
            const auto& lastAnim = repairAnims_.back();
            if (lastAnim.check >= 0.95f) {
                guidedRepairToastSent_ = true;
                repairing_ = false;
                repairStatus_ = repairSummary;
                context.services.game->Refresh();
                context.services.launch->Refresh();
                PushToast(repairAllOk ? ToastTone::Success : ToastTone::Warning,
                          repairAllOk ? "Repair complete" : "Repair needs attention",
                          repairSummary.c_str());
                if (repairAllOk) LogInfo("Repair", repairSummary);
                else LogError("Repair", repairSummary);
            }
        }

        float rowsHeight = 0.0f;
        for (int i = 0; i < repairVisibleSteps_; ++i) {
            rowsHeight += stepRowH * repairAnims_[static_cast<size_t>(i)].reveal;
        }
        targetDropH = dropPadTop + rowsHeight + dropPadBottom;
    }

    repairDropdownHeight_ += (targetDropH - repairDropdownHeight_) * (1.0f - std::exp(-12.0f * dt));
    if (std::fabs(targetDropH - repairDropdownHeight_) < 0.5f) repairDropdownHeight_ = targetDropH;

    auto repairRows = BeginSettingsPanel(area, m.rowHeight * 2.0f + fixHeight + repairDropdownHeight_ + uninstallHeight);
    action.disabled = game.running || repairing_;
    if (Button("##repairLaunch", row(repairRows, m.rowHeight, "Repair RocketSwap", nullptr,
                                    repairWidth, ButtonHeight(action.size), false), repairLabel, action)) {
        StartGuidedRepair(context);
    }

    if (repairDropdownHeight_ > 1.0f && !repairStepsSnapshot.empty()) {
        const ImRect dropArea = TakeTop(repairRows, repairDropdownHeight_);
        dl->PushClipRect(dropArea.Min, dropArea.Max, true);
        dl->AddRectFilled(
            ImVec2(dropArea.Min.x + m.xl, dropArea.Min.y),
            ImVec2(dropArea.Max.x - m.xl, dropArea.Max.y - std::round(4.0f * scale)),
            withAlpha(c.surfaceRaised, 0.55f),
            m.radiusMd);
        dl->AddRect(
            ImVec2(dropArea.Min.x + m.xl, dropArea.Min.y),
            ImVec2(dropArea.Max.x - m.xl, dropArea.Max.y - std::round(4.0f * scale)),
            withAlpha(c.borderSubtle, 0.7f),
            m.radiusMd);

        float cursorY = dropArea.Min.y + dropPadTop;
        const float innerLeft = dropArea.Min.x + m.xl + m.lg;
        const float innerRight = dropArea.Max.x - m.xl - m.lg;
        const float radius = std::round(8.5f * scale);
        const float strokeW = std::max(1.8f, 2.0f * scale);
        constexpr float kPi = 3.14159265f;

        for (int i = 0; i < repairVisibleSteps_ && i < static_cast<int>(repairStepsSnapshot.size()); ++i) {
            const auto& step = repairStepsSnapshot[static_cast<size_t>(i)];
            const auto& anim = repairAnims_[static_cast<size_t>(i)];
            const float h = stepRowH * anim.reveal;
            const float alpha = std::clamp(anim.reveal, 0.0f, 1.0f);
            const ImVec2 center(innerLeft + radius + std::round(2.0f * scale), cursorY + h * 0.5f);

            // Base empty circle outline
            dl->AddCircle(center, radius, withAlpha(c.border, 0.85f * alpha), 28, strokeW);

            const bool passed = step.status == RepairStepStatus::Passed;
            const bool failed = step.status == RepairStepStatus::Failed;

            // Progress arc filling around the circle
            if (anim.progress > 0.005f && anim.check < 0.99f) {
                const ImU32 arcCol = failed
                    ? withAlpha(c.error, alpha)
                    : (passed ? withAlpha(c.success, alpha) : withAlpha(c.accent, alpha));
                const float startAng = -kPi * 0.5f;
                const float sweep = 2.0f * kPi * std::clamp(anim.progress, 0.0f, 1.0f);
                const int segs = std::max(4, static_cast<int>(std::ceil(32.0f * anim.progress)));
                ImVec2 prev(center.x + std::cos(startAng) * radius, center.y + std::sin(startAng) * radius);
                for (int s = 1; s <= segs; ++s) {
                    const float a = startAng + sweep * (static_cast<float>(s) / static_cast<float>(segs));
                    const ImVec2 next(center.x + std::cos(a) * radius, center.y + std::sin(a) * radius);
                    dl->AddLine(prev, next, arcCol, strokeW);
                    prev = next;
                }
            }

            // Transition to filled green checkmark (or red X on failure)
            if (anim.check > 0.01f) {
                const float chk = std::clamp(anim.check, 0.0f, 1.0f);
                const ImU32 fillCol = failed
                    ? withAlpha(c.error, chk * alpha)
                    : withAlpha(c.success, chk * alpha);
                dl->AddCircleFilled(center, radius, fillCol, 28);

                const ImU32 glyphCol = withAlpha(IM_COL32(255, 255, 255, 255), chk * alpha);
                const float glyphW = std::max(1.8f, 2.0f * scale);
                if (passed) {
                    const ImVec2 p0(center.x - radius * 0.44f, center.y + radius * 0.02f);
                    const ImVec2 p1(center.x - radius * 0.10f, center.y + radius * 0.36f);
                    const ImVec2 p2(center.x + radius * 0.46f, center.y - radius * 0.32f);
                    const float seg1 = std::clamp(chk * 2.0f, 0.0f, 1.0f);
                    const float seg2 = std::clamp((chk - 0.45f) * 1.85f, 0.0f, 1.0f);
                    if (seg1 > 0.0f) {
                        dl->AddLine(p0, ImVec2(p0.x + (p1.x - p0.x) * seg1, p0.y + (p1.y - p0.y) * seg1), glyphCol, glyphW);
                    }
                    if (seg2 > 0.0f) {
                        dl->AddLine(p1, ImVec2(p1.x + (p2.x - p1.x) * seg2, p1.y + (p2.y - p1.y) * seg2), glyphCol, glyphW);
                    }
                } else if (failed) {
                    const float d = radius * 0.36f * chk;
                    dl->AddLine(ImVec2(center.x - d, center.y - d), ImVec2(center.x + d, center.y + d), glyphCol, glyphW);
                    dl->AddLine(ImVec2(center.x + d, center.y - d), ImVec2(center.x - d, center.y + d), glyphCol, glyphW);
                }
            }

            // Check name + live status detail next to the circle
            const float textLeft = center.x + radius + m.md;
            const ImRect titleBox(textLeft, cursorY + std::round(4.0f * scale), innerRight, cursorY + h * 0.52f);
            const ImRect detailBox(textLeft, cursorY + h * 0.48f, innerRight, cursorY + h - std::round(3.0f * scale));
            draw::TextIn(dl, type::Role::BodyStrong, titleBox, withAlpha(c.textPrimary, alpha), step.name.c_str());
            const ImU32 detailCol = failed
                ? withAlpha(c.error, 0.95f * alpha)
                : (step.fixed && anim.check > 0.5f ? withAlpha(c.success, 0.95f * alpha) : withAlpha(c.textSecondary, alpha));
            draw::TextIn(dl, type::Role::Caption, detailBox, detailCol, step.detail.c_str());

            cursorY += h;
        }
        dl->PopClipRect();
    }
    if (context.state->settings.autoStartRepair) {
        context.state->settings.autoStartRepair = false;
        if (game.running) {
            PushToast(ToastTone::Warning, "Repair", "Close Rocket League first, then click Repair.");
        } else if (!repairing_) {
            repairing_ = true;
            repairTask_ = std::async(std::launch::async, backend::RepairLaunchFiles);
        }
    }
    if (Button("##fixItemsAndTitles", row(repairRows, fixHeight, "Fix items and titles", fixHelp,
                                         fixWidth, ButtonHeight(action.size), true), fixLabel, action)) {
        repairing_ = true;
        fixingItems_ = true;
        itemsFixStatus_.clear();
        auto* titles = context.services.titles;
        repairTask_ = std::async(std::launch::async, [titles]{ return titles->FixItemsAndTitles(); });
    }
    const std::string playtime = backend::PlaytimeLabel();
    const float playtimeWidth = draw::TextSize(type::Role::BodyStrong, playtime.c_str()).x + m.sm;
    draw::TextIn(dl, type::Role::BodyStrong,
                 row(repairRows, m.rowHeight, "RocketSwap playtime", nullptr, playtimeWidth, m.controlSm, true),
                 c.textSecondary, playtime.c_str(), draw::Align::Right);
    auto remove = action;
    remove.variant = ButtonVariant::Danger;
    remove.disabled = game.running || repairing_ || backend::launchPreparing.load();
    if (Button("##uninstallRocketSwap", row(repairRows, uninstallHeight, "Uninstall RocketSwap",
               uninstallHelp, uninstallWidth, ButtonHeight(remove.size), true), "Uninstall", remove)) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(ExeRoot() / L"Uninstall.exe", ec))
            context.state->settings.uninstallRequested = true;
        else
            PushToast(ToastTone::Error, "Uninstaller unavailable",
                      "Check that Uninstall.exe is next to RocketSwap.exe.");
    }
    note(itemsFixStatus_);
    SkipTop(area, m.x3l);

    heading("Privacy");
    const float toggleWidth = ToggleSize().x;
    const char* certificateHelp = "Off (default): approve once every 90 days; the local root certificate is restricted to epicgames.com and epicgames.dev. On: remove it whenever the game closes; Windows asks again next launch.";
    const float certificateHeight = height(certificateHelp, toggleWidth);
    const char* presenceHelp = "Show RocketSwap and live match activity on Discord Desktop while Rocket League is running.";
    const float presenceHeight = height(presenceHelp, toggleWidth);
    auto privacyRows = BeginSettingsPanel(area, certificateHeight + presenceHeight);
    Toggle("##automaticCertificateRemoval",
           row(privacyRows, certificateHeight, "Automatic certificate removal", certificateHelp,
               toggleWidth, ToggleSize().y, false), preferences.automaticCertificateRemoval);
    Toggle("##discordPresence", row(privacyRows, presenceHeight, "Discord Rich Presence", presenceHelp,
                                    toggleWidth, ToggleSize().y, true), preferences.discordRichPresence);
    SkipTop(area, m.x3l);
    DrawErrorReports(area);
    SkipTop(area, PageBottomPadding());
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
             L"rank/backend/rank_spoof.exe", L"rank/backend/items.json", L"rank/backend/texconv.exe",
             L"rocketswap-textures/RocketSwap.Textures.exe", L"custom-textures/runtime/rocketswap_custom_texture_injector.exe"})
            helpers &= std::filesystem::is_regular_file(tools / file, ec);
        const bool saveHelperCurrent = !helpers ||
            !backend::SaveHelperVersionBlock(tools / L"save-data" / L"RocketSwap.SaveDataBridge.exe");
        add("Feature helpers", helpers && saveHelperCurrent, "Required helper files found. [RS-D06]",
            helpers ? "Save helper is from a different version; use Repair. [RS-D06]"
                    : "Reinstall the complete RocketSwap update. [RS-D06]");
        add("Game keys", update::HaveGameKeys(tools.parent_path()), "Game keys downloaded and verified. [RS-D06]",
            "Game keys are not downloaded yet; check your internet connection and restart RocketSwap. [RS-D06]");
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
    ModalOptions options;options.title="Select the rocketleague folder";options.description="Choose the folder named rocketleague that contains TAGame and Binaries.";options.icon=icons::Icon::Folder;options.width=620.0f*theme::Active().scale();options.showCloseButton=!required;options.closeOnEscape=!required;
    // The footer only holds Cancel, so it is left out when a folder is required.
    const auto&m=theme::M();const float bodyHeight=m.rowHeight*3+m.md*2;const ModalFrame frame=BeginModal("Rocket League folder",options,bodyHeight,required?0.0f:ButtonHeight(ButtonSize::Medium));if(!frame.open){EndModal(frame);return;}
    auto save=[&](const std::filesystem::path& folder,const char* source){
        // A launch in progress keeps the folder it started with.
        if(backend::LaunchSelectionLocked()){PushToast(ToastTone::Error,"Launch in progress","Wait for RocketSwap to finish preparing the game, then change the Rocket League folder.");return;}
        if(!SaveGameFolder(folder)){PushToast(ToastTone::Error,"Rocket League folder not found",(std::string(source)+" was checked, but TAGame and Binaries were not found there.").c_str());return;}context.services.game->Refresh();PushToast(ToastTone::Success,"Rocket League folder saved","Rocket League's game folder is ready.");CloseModal();};
    // One card of three single-line rows, like Feature checks: dividers and text share the card's inset, and every button has the same width.
    const ImRect card=frame.body;Surface(card);ImRect rows=Inset(card,0,m.md);
    ButtonOptions detect;detect.variant=ButtonVariant::Secondary;ButtonOptions browse=detect;browse.leadingIcon=icons::Icon::Folder;
    const float buttonW=std::max(ButtonWidth("Auto-detect",detect),ButtonWidth("Browse...",browse));
    const ImRect epicRow=TakeTop(rows,m.rowHeight);if(Button("##autoFolderEpic",ListRow(epicRow,"Epic Games",nullptr,buttonW),"Auto-detect",detect))save(DetectEpicGameFolder(),"Epic Games");
    const ImRect steamRow=TakeTop(rows,m.rowHeight);RowDivider(steamRow,m.xl);if(Button("##autoFolderSteam",ListRow(steamRow,"Steam",nullptr,buttonW),"Auto-detect",detect))save(L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\rocketleague","Steam");
    const ImRect otherRow=TakeTop(rows,m.rowHeight);RowDivider(otherRow,m.xl);if(Button("##browseRlFolder",ListRow(otherRow,"Another location",nullptr,buttonW),"Browse...",browse)){auto folder=PickFolder();if(!folder.empty())save(folder,"The selected folder");}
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
        const auto seasonalLogo = app::HolidayEvent::AppBranding().logo;
        platform::Texture logo = seasonalLogo
            ? context.Image(seasonalLogo)
            : platform::Texture{};
        if (!logo.valid()) logo = context.Image("images/logo.png");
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
    auto& s = context.state->settings;
    const auto& m = theme::M();
    ImRect area = PageContentRect(content);
    area.Max.y = content.Max.y - m.pagePadY;
    PageHeader(TakeTop(area, PageHeaderHeight(nullptr, area.GetWidth())), "Settings", nullptr);

    if (context.requestedSection >= 0) s.sectionIndex = context.requestedSection;
    const int sectionCount = static_cast<int>(kSections.size());
    if (s.sectionIndex < 0 || s.sectionIndex >= sectionCount) s.sectionIndex = 0;
    std::vector<TabItem> sections;
    for (int index = 0; index < sectionCount; ++index)
        sections.push_back({kSections[index], -1});
    Tabs("##settingsTabs", TakeTop(area, TabsHeight()), sections, s.sectionIndex);
    SkipTop(area, m.xl);

    ImGui::PushID(s.sectionIndex);
    ImGui::SetCursorScreenPos(area.Min);
    if (BeginScrollArea("##settingsScroll", area.GetSize())) {
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ImRect body(origin.x, origin.y, origin.x + area.GetWidth() - m.xl, origin.y + 1.0e5f);

        switch (s.sectionIndex) {
            case 4: DrawPerformance(body, context); break;
            case 3: DrawBackgrounds(body, context); break;
            case 2: DrawHealth(body, context); break;
            case 1: DrawLanguageSettings(body, context); break;
            case 0:
            default: DrawSettings(body, context); break;
        }
        ReserveTo(body.Min.y);
    }
    EndScrollArea();
    ImGui::PopID();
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

namespace {

// Off / Intro only / Intro + lobby tiles for one branding season.
void DrawBrandingTiles(ImRect& area, float width, float innerW, app::BrandingSeason season, PageContext& context) {
    const auto& c = theme::C();
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const BrandingText& text = TextFor(season);
    ImGui::PushID(text.name);
    SectionHeading(TakeTop(area, SectionHeadingHeight(text.name, text.settings, width) + m.md),
                   text.name, text.settings);

    struct Option {
        app::BrandingMode mode;
        const char* id;
        const char* title;
        const char* subtitle;
        uint32_t rgb;
    };
    const std::string lobbySubtitle = std::string("Intro branding + ") + text.arena;
    const Option options[] = {
        {app::BrandingMode::Off, "##brandingOff", "Off",
         "Standard logos, start screen & lobby", 0x94A3B8u},
        {app::BrandingMode::IntroOnly, "##brandingIntro", "Intro branding only",
         text.introTile, 0x38BDF8u},
        {app::BrandingMode::IntroAndLobby, "##brandingBoth", text.lobbyTile,
         lobbySubtitle.c_str(), 0x22C55Eu},
    };
    const auto active = app::HolidayEvent::ActiveBranding(season);
    const auto grid = ComputeGrid(innerW, 210.0f * scale, m.md, 1, 3);
    const float tileH = std::round(64.0f * scale);
    const int rows = (3 + grid.columns - 1) / grid.columns;
    const float gridH = rows * tileH + std::max(0, rows - 1) * grid.gap;
    const bool pickTemple = season == app::BrandingSeason::NewYear && active == app::BrandingMode::IntroAndLobby;
    const float pickerH = pickTemple ? m.md + TempleLobbyPickerHeight() : 0.0f;
    const ImRect panel = TakeTop(area, gridH + pickerH + m.xl * 2.0f);
    Surface(panel);
    const ImRect tiles = Inset(panel, m.xl, m.xl);
    if (pickTemple && DrawTempleLobbyPicker(ImRect(tiles.Min.x, tiles.Min.y + gridH + m.md, tiles.Max.x, tiles.Max.y), context)) {
        PushToast(ToastTone::Success, BrandingArena(season), "Your main menu changes in a few seconds, or the next time you start Rocket League.");
    }

    for (int i = 0; i < 3; ++i) {
        const auto& opt = options[i];
        const float x = tiles.Min.x + (i % grid.columns) * (grid.cellWidth + grid.gap);
        const float y = tiles.Min.y + (i / grid.columns) * (tileH + grid.gap);
        const ImRect tile = Snap(ImRect(x, y, x + grid.cellWidth, y + tileH));
        const auto hit = Interactive(opt.id, tile);
        if (!hit.visible) continue;
        const bool selected = active == opt.mode;
        if (hit.pressed && !selected) {
            ApplyBrandingChoice(season, opt.mode, context, true);
            PushToast(ToastTone::Success, std::string(text.name) + " updated",
                      opt.mode == app::BrandingMode::Off ? std::string("Standard RocketSwap branding restored.")
                      : opt.mode == app::BrandingMode::IntroOnly
                          ? std::string(text.introTile) + " enabled."
                          : "Festive logos, start screen & " + BrandingArena(season) + " lobby enabled.");
        }
        const ImU32 swatch = theme::Hex(opt.rgb);
        const ImU32 fill = selected
            ? theme::Flatten(c.surface, theme::WithAlpha(swatch, 0.14f))
            : theme::Mix(c.surfaceInset, c.surfaceHover, hit.hover);
        const ImU32 border = selected ? swatch : theme::Mix(c.border, c.borderStrong, hit.hover);
        draw::Panel(dl, tile, fill, border, m.radiusMd);
        draw::FocusRing(dl, tile, m.radiusMd, hit.focus);

        ImRect inner = Inset(tile, m.lg, m.sm);
        if (selected) {
            const ImRect check = TakeRight(inner, m.iconMd);
            icons::DrawCentered(dl, icons::Icon::Check, check.GetCenter(), m.iconSm, swatch);
            inner.Max.x -= m.xs;
        }
        const float titleH = type::LineHeight(type::Role::BodyStrong);
        const float subH = type::LineHeight(type::Role::Caption);
        const float textY = std::round(inner.GetCenter().y - (titleH + subH + m.xxs) * 0.5f);
        draw::TextIn(dl, selected ? type::Role::BodyStrong : type::Role::Body,
                     ImRect(inner.Min.x, textY, inner.Max.x, textY + titleH),
                     selected ? c.textPrimary : c.textSecondary, opt.title, draw::Align::Left);
        draw::TextIn(dl, type::Role::Caption,
                     ImRect(inner.Min.x, textY + titleH + m.xxs, inner.Max.x, textY + titleH + m.xxs + subH),
                     c.textTertiary, opt.subtitle, draw::Align::Left);
    }
    ImGui::PopID();
}

}  // namespace

void SettingsPage::DrawBackgrounds(ImRect& area, PageContext& context) {
    const auto& m = theme::M();
    const auto& c = theme::C();
    const float scale = theme::Active().scale();
    const float width = area.GetWidth();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    auto& accent = context.state->preferences.accentId;
    const auto& accents = theme::AccentOptions();

    const char* themeDesc = "Choose the accent color used across navigation, highlights, and controls.";
    SectionHeading(TakeTop(area, SectionHeadingHeight("Theme", themeDesc, width) + m.md),
                   "Theme", themeDesc);

    const float innerW = width - m.xl * 2.0f;
    const auto grid = ComputeGrid(innerW, 180.0f * scale, m.md, 2, 4);
    const float tileH = std::round(48.0f * scale);
    const int count = static_cast<int>(accents.size());
    const int rows = (count + grid.columns - 1) / grid.columns;
    const float gridH = rows * tileH + std::max(0, rows - 1) * grid.gap;

    const ImRect themePanel = TakeTop(area, gridH + m.xl * 2.0f);
    Surface(themePanel);
    const ImRect tiles = Inset(themePanel, m.xl, m.xl);

    for (int i = 0; i < count; ++i) {
        const auto& option = accents[i];
        const float x = tiles.Min.x + (i % grid.columns) * (grid.cellWidth + grid.gap);
        const float y = tiles.Min.y + (i / grid.columns) * (tileH + grid.gap);
        const ImRect tile = Snap(ImRect(x, y, x + grid.cellWidth, y + tileH));
        const auto hit = Interactive(option.id, tile);
        if (!hit.visible) continue;
        if (hit.pressed) accent = option.id;
        const bool selected = accent == option.id;

        const ImU32 swatchColor = theme::Hex(option.rgb);
        const ImU32 baseFill = selected
            ? theme::Flatten(c.surface, theme::WithAlpha(swatchColor, 0.14f))
            : theme::Mix(c.surfaceInset, c.surfaceHover, hit.hover);
        const ImU32 borderColor = selected
            ? swatchColor
            : theme::Mix(c.border, c.borderStrong, hit.hover);
        draw::Panel(dl, tile, baseFill, borderColor, m.radiusMd);
        draw::FocusRing(dl, tile, m.radiusMd, hit.focus);

        ImRect inner = Inset(tile, m.lg, m.sm);
        const float dotR = std::round(8.0f * scale);
        const ImVec2 dotCenter(std::round(inner.Min.x + dotR + m.xxs), std::round(inner.GetCenter().y));
        if (selected) {
            dl->AddCircleFilled(dotCenter, dotR + std::round(3.0f * scale),
                                theme::WithAlpha(swatchColor, 0.25f), 24);
        }
        dl->AddCircleFilled(dotCenter, dotR, swatchColor, 24);
        dl->AddCircle(dotCenter, dotR, theme::WithAlpha(IM_COL32(255, 255, 255, 255), selected ? 0.35f : 0.16f), 24, 1.0f);

        inner.Min.x = dotCenter.x + dotR + m.md;
        if (selected) {
            const ImRect check = TakeRight(inner, m.iconMd);
            icons::DrawCentered(dl, icons::Icon::Check, check.GetCenter(), m.iconSm, swatchColor);
            inner.Max.x -= m.xs;
        }
        draw::TextIn(dl, selected ? type::Role::BodyStrong : type::Role::Body,
                     inner, selected ? c.textPrimary : c.textSecondary, option.label);
    }

    SkipTop(area, m.x3l);
    const char* bgDesc = "Choose the animated background shown behind RocketSwap pages.";
    SectionHeading(TakeTop(area, SectionHeadingHeight("Background", bgDesc, width) + m.md),
                   "Background", bgDesc);
    ImRect panel = BeginSettingsPanel(area, m.rowHeight);
    const auto& choices = AnimatedBackgroundNames();
    DropdownOptions options;
    options.maxMenuHeight = std::round(300.0f * scale);
    Dropdown("##animatedBackground",
             ListRow(TakeTop(panel, m.rowHeight), "Page background", nullptr, std::round(250.0f * scale)),
             choices, context.state->preferences.animatedBackground, options);

    SkipTop(area, m.x3l);
    const char* fontDesc = "Use a custom .ttf or .otf font across the RocketSwap interface.";
    SectionHeading(TakeTop(area, SectionHeadingHeight("Font", fontDesc, width) + m.md),
                   "Font", fontDesc);
    auto& customFont = context.state->preferences.customFontPath;
    std::string fontLabel = "Default (Inter)";
    if (!customFont.empty()) {
        const auto name = std::filesystem::u8path(customFont).filename().u8string();
        if (!name.empty()) fontLabel.assign(reinterpret_cast<const char*>(name.c_str()));
    }
    ButtonOptions fontBtn;
    fontBtn.size = ButtonSize::Small;
    fontBtn.variant = ButtonVariant::Secondary;
    const float chooseW = ButtonWidth("Choose font", fontBtn);
    const float resetW = ButtonWidth("Reset", fontBtn);
    const float controlsW = chooseW + (customFont.empty() ? 0.0f : (m.sm + resetW));
    const float fontRowH = ListRowHeight(fontLabel.c_str(), width - m.xl * 2.0f - m.x3l - controlsW);
    ImRect fontPanel = BeginSettingsPanel(area, fontRowH);
    ImRect fontCtrl = ListRow(TakeTop(fontPanel, fontRowH), "Interface font", fontLabel.c_str(),
                              controlsW, false, ButtonHeight(fontBtn.size));
    if (Button("##chooseCustomFont", TakeLeft(fontCtrl, chooseW), "Choose font", fontBtn)) {
        const std::wstring picked = OpenFontDialog();
        if (!picked.empty()) {
            const auto u8 = std::filesystem::path(picked).u8string();
            customFont.assign(reinterpret_cast<const char*>(u8.c_str()));
        }
    }
    if (!customFont.empty()) {
        fontCtrl.Min.x += m.sm;
        if (Button("##resetCustomFont", TakeLeft(fontCtrl, resetW), "Reset", fontBtn)) {
            customFont.clear();
        }
    }

    SkipTop(area, m.x3l);
    if (app::NewYear::Now().year) {
        DrawBrandingTiles(area, width, innerW, app::BrandingSeason::NewYear, context);
        SkipTop(area, m.x3l);
    }
    DrawBrandingTiles(area, width, innerW, app::BrandingSeason::Christmas, context);

    SkipTop(area, PageBottomPadding());
}

}  // namespace rs::ui
