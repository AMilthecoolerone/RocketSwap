#include <imgui.h>
#include <imgui_internal.h>
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"
#include "ui/core/Anim.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/components/Panel.h"
#include "ui/components/PageHeader.h"
#include "ui/components/Button.h"
#include "ui/components/ItemCard.h"
#include "ui/components/Dropdown.h"
#include "ui/components/SearchField.h"
#include "ui/components/Tabs.h"
#include "ui/components/Modal.h"
#include "app/Localization.h"
#include "ui/pages/DashboardPage.h"
#include "ui/pages/TitlesPage.h"
#include "ui/pages/LaunchPage.h"
#include "ui/pages/CarColorsPage.h"
#include "ui/ConsoleLog.h"
#include <atomic>
#include "ui/components/SegmentedControl.h"
#include "ui/components/Toggle.h"
#include "ui/components/Toast.h"
#include "ui/navigation/Sidebar.h"
#include "app/Authentication.h"
#include <filesystem>
#include <fstream>
#include <map>
#include <cmath>
#include <iostream>
#include <nlohmann/json.hpp>
using namespace rs;
bool dashboardPreview=false;
bool customPreview=false;
std::string carColorsPreview;
std::string launchPreview; bool sawCloseRequest=false;
std::string popupPreview;
std::map<ImTextureID,std::string> assets;
platform::Texture Asset(const std::string& path) {
 if (!std::filesystem::is_regular_file(path)) return {};
 for(auto& [id,file]:assets) if(file==path) return {id,ImVec2(512,512)};
 ImTextureID id=1000+assets.size();assets[id]=path;return {id,ImVec2(512,512)};
}
namespace rs::ui {
platform::Texture PageContext::Image(const std::string& path) const {return Asset("assets/"+path);}
void PushToast(ToastTone,std::string,std::string) {}
unsigned int PushProgressToast(std::string,std::string) {return 1;}
void FinishProgressToast(unsigned int) {}
void ClearConsole() {}
void Log(LogLevel,const std::string&,const std::string&) {}
void PublishedUpdates::DrawCards(ImRect&,std::size_t,bool) {}
void PublishedUpdates::DrawReader() {}
ImRect PageContentRect(const ImRect& content,float maxWidth) {
 auto& m=theme::M();if(maxWidth<=0)maxWidth=m.pageMaxWidth;
 auto inner=Inset(content,m.pagePadX,m.pagePadY,m.pagePadX,0);
 if(inner.GetWidth()>maxWidth){float excess=std::round((inner.GetWidth()-maxWidth)*.5f);inner.Min.x+=excess;inner.Max.x-=excess;}
 return inner;
}
ImRect PageColumn(float width,float maximum) {
 auto origin=ImGui::GetCursorScreenPos();auto& m=theme::M();
 ImRect area(origin.x+m.pagePadX,origin.y+m.pagePadY,origin.x+width-m.pagePadX,origin.y+1e5f);
 if(maximum<=0)maximum=m.pageMaxWidth;
 if(area.GetWidth()>maximum){float excess=(area.GetWidth()-maximum)*.5f;area.Min.x+=excess;area.Max.x-=excess;}
 return area;
}
float PageBottomPadding(){return theme::M().x5l;}
}
namespace rs::platform { Texture TextureStore::Get(const std::string&) {return {};} }
namespace rs::app {
const std::string& ConnectedDiscordUserId(){static std::string id="123456789012345678";return id;}
const std::string& ConnectedDiscordUsername() {static std::string name="Preview user";return name;}
LogoutResult LogoutDiscordAuthorization() {return {};}
void ClearDiscordAuthorization() {}

}
class Game : public backend::IGameStatusService {
 backend::GameStatus value;
 public: Game(){value.installed=true;value.installPath="C:/Preview/RocketLeague";value.running=launchPreview=="launch-running" || launchPreview=="launch-close-click";} backend::GameStatus Status() const override {return value;} void Refresh() override {}
};
namespace rs::backend {
std::atomic_bool carColorsBusy{false};
std::pair<bool,std::string> RestoreRuntimeSession(){return {true,{}};}
std::pair<bool,std::string> PrepareRuntimeSession(){return {true,{}};}
std::pair<bool,std::string> RestoreCarColors(const std::string&,const std::filesystem::path&){return {true,{}};}
std::pair<bool,std::string> PrepareCarColors(const std::string&,const std::filesystem::path&){return {true,{}};}
CarPaletteSnapshot ReadCarColors(const std::string&,const std::filesystem::path&){CarPaletteSnapshot result;std::ifstream input("tools/ui-polish-preview/fixtures/car-palettes.json");nlohmann::json data;input>>data;for(int i=0;i<3;++i)result.palettes[i]=data.at("palettes")[i].get<std::vector<std::vector<std::string>>>();result.success=true;return result;}
}
class WorkshopFixture : public backend::IWorkshopCatalog {
 std::vector<backend::WorkshopMap> maps;std::string empty;
 public: WorkshopFixture(){backend::WorkshopMap map;map.id="50";map.name="Neon Heights Rings";maps.push_back(map);map.id="51";map.name="Air Dribble Challenge";maps.push_back(map);}
 const std::vector<backend::WorkshopMap>& All()const override{return maps;}
 void SetInstalled(const std::string&,bool)override{}
 std::vector<std::string> Arenas(const std::string&)override{return {"Labs_Underpass_P.upk","Labs_CirclePillars_P.upk"};}
 bool Install(const std::string&,const std::string&,const std::string&)override{return true;}
 bool Restore(const std::string&,const std::string&)override{return true;}
 bool RestoreArenaVisuals(const std::string&)override{return true;}
 bool ArenaVisualActive(const std::string&)const override{return false;}
 std::vector<backend::ArenaVisualOption> MenuBackgrounds(const std::string&)override{return {};}
 bool ApplyMenuBackground(const std::string&,const std::string&)override{return true;}
 bool RestoreMenuBackground(const std::string&)override{return true;}
 bool MenuBackgroundActive(const std::string&)const override{return false;}
 bool OpenFolder(const std::string&)override{return true;}
 const std::string& LastError()const override{return empty;}
 std::string OperationStatus()const override{return {};}
};
class LauncherFixture : public backend::ILaunchService {
 std::vector<backend::PlatformStatus> platforms{{backend::LaunchPlatform::Epic,true},{backend::LaunchPlatform::Steam,false},{backend::LaunchPlatform::Heroic,false}};
 std::string empty;
 public:
 const std::vector<backend::PlatformStatus>& Platforms()const override{return platforms;}
 backend::LaunchPlatform Preferred()const override{return backend::LaunchPlatform::Epic;}
 void SetPreferred(backend::LaunchPlatform)override{} void Refresh()override{}
 bool JoyToKeyInstalled()const override{return false;} bool JoyToKeyEnabled()const override{return false;}
 void SetJoyToKeyEnabled(bool)override{} bool RestartJoyToKey()override{return true;}
 bool Launch(backend::LaunchPlatform,const std::string&)override{return true;}
 bool RestoreIntroBranding()override{return true;} bool RestoreMenuAdvertisement()override{return true;}
 const std::string& LastError()const override{return empty;}
};
class TitleFixture : public backend::ITitleCatalog {
 std::vector<backend::Title> values;
 std::vector<backend::TitleColor> colors{{"default","White",0xffffff}};
 std::vector<backend::PreparedTitleSwap> prepared;
 backend::ArenaThemeConfig arena; backend::PlaylistReskinConfig playlist;
 backend::ExtendedCameraConfig camera; backend::MainMenuBackgroundConfig menu;
 std::string empty;
 public:
 TitleFixture(){ for(auto name:{"CRL Season 1 Champion","Supersonic Legend","Grand Champion","RocketSwap Veteran","Tournament Winner","Developer","Rocketeer"}) values.push_back({name,name,"Season","default","default",false});values.push_back({"custom-1","RocketSwap","Custom","default","default",true}); }
 const std::vector<backend::Title>& All()const override{return values;}
 const std::vector<backend::TitleColor>& Colors()const override{return colors;}
 const backend::TitleColor* FindColor(const std::string&)const override{return &colors.front();}
 std::string EquippedTitleId()const override{return {};}
 std::string SpawnTitle(const std::string&)override{return {};}
 std::string SpawnCustomTitle(const std::string&,const std::string&,const std::string&)override{return {};}
 void RefreshCustomTitles()override{}
 std::string SpawnAllTitles(std::size_t&,std::size_t&)override{return {};}
 std::vector<std::string> DetectOwnedTitleIds(std::string&)const override{return {};}
 void SetEquippedTitle(const std::string&)override{}
 const std::vector<backend::PreparedTitleSwap>& PreparedSwaps()const override{return prepared;}
 bool RevertPreparedSwap(const std::string&)override{return true;}
 bool RevertAllPreparedSwaps()override{return true;}
 bool PrepareSwap(const backend::Title&,const backend::Title&,const std::string&,const std::string&,const std::string&)override{return true;}
 const backend::ArenaThemeConfig& ArenaTheme()const override{return arena;}
 const backend::PlaylistReskinConfig& PlaylistReskin()const override{return playlist;}
 const backend::ExtendedCameraConfig& ExtendedCamera()const override{return camera;}
 const backend::MainMenuBackgroundConfig& MainMenuBackground()const override{return menu;}
 bool SetArenaTheme(const backend::ArenaThemeConfig&)override{return true;}
 void MarkArenaThemeReverted()override{}
 bool SetPlaylistReskin(const backend::PlaylistReskinConfig&)override{return true;}
 bool SetExtendedCamera(const backend::ExtendedCameraConfig&)override{return true;}
 bool SetMainMenuBackground(const backend::MainMenuBackgroundConfig&)override{return true;}
 bool StartPreparedProxy()override{return true;}
 std::pair<bool,std::string> FixItemsAndTitles()override{return {true,{}};}
 bool StopPreparedProxy()override{return true;}
 const std::string& LastError()const override{return empty;}
};
void Export(const std::string& name) {
 auto* data=ImGui::GetDrawData(); nlohmann::json metadata;
 for(auto* tex:*data->Textures) {
  if(tex->Status==ImTextureStatus_WantDestroy) {tex->SetStatus(ImTextureStatus_Destroyed);continue;}
  if(tex->Status==ImTextureStatus_WantCreate || tex->Status==ImTextureStatus_WantUpdates) {
   tex->SetTexID(10+tex->UniqueID);tex->SetStatus(ImTextureStatus_OK);
  }
  auto filename="build/ui-polish-preview/"+name+"-atlas-"+std::to_string(tex->TexID)+".raw";
  std::ofstream f(filename,std::ios::binary); f.write((char*)tex->GetPixels(),tex->Width*tex->Height*tex->BytesPerPixel);
  metadata[std::to_string(tex->TexID)]={{"file",filename},{"w",tex->Width},{"h",tex->Height},{"channels",tex->BytesPerPixel}};
 }
 for(auto&[id,path]:assets) metadata[std::to_string(id)]={{"file",path}};
 std::ofstream meta("build/ui-polish-preview/"+name+"-textures.json");meta<<metadata;
 std::ofstream out("build/ui-polish-preview/"+name+".mesh",std::ios::binary);
 auto write=[&](const auto& v){out.write((const char*)&v,sizeof(v));};
 for(auto* dl:data->CmdLists) {
  for(const auto& cmd:dl->CmdBuffer) {
   if(cmd.UserCallback || !cmd.ElemCount) continue;
   auto id=(std::uint64_t)cmd.GetTexID();write(id);write(cmd.ClipRect);
   std::uint32_t count=cmd.ElemCount;write(count);
   for(unsigned int k=0;k<count;++k) {
    auto v=dl->VtxBuffer[dl->IdxBuffer[cmd.IdxOffset+k]+cmd.VtxOffset];
    if(!std::isfinite(v.pos.x)||!std::isfinite(v.pos.y)) throw std::runtime_error("Invalid drawing geometry");
    write(v);
   }
  }
 }
}
app::PageId Draw(int width,int height,float scale,bool settings) {
 const auto& m=theme::M();const auto& c=theme::C();
 ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({(float)width,(float)height});
 ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{0,0});ImGui::PushStyleColor(ImGuiCol_WindowBg,c.canvas);
 ImGui::Begin("##preview",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoSavedSettings);
 auto* dl=ImGui::GetWindowDrawList();ui::draw::Rect(dl,ImRect(0,0,width,m.topBarHeight),c.canvasDeep);
 ui::draw::TextIn(dl,type::Role::Caption,ImRect(12*scale,0,width,m.topBarHeight),c.textSecondary,"RocketSwap",ui::draw::Align::Left);
 ui::draw::HDivider(dl,0,width,m.topBarHeight-1,c.borderSubtle);
 app::AppState state;state.page=dashboardPreview?app::PageId::Dashboard:settings?app::PageId::Settings:app::PageId::ItemSwapping;Game game;ui::PageContext ctx;
 ctx.state=&state;ctx.services.game=&game;
 TitleFixture titles; ctx.services.titles=&titles;WorkshopFixture workshop;ctx.services.workshop=&workshop; LauncherFixture launcher;ctx.services.launch=&launcher;
 ui::Sidebar(ImRect(0,m.topBarHeight,m.sidebarWidth,height),ctx);
 if(!carColorsPreview.empty()){static ui::CarColorsPage page;state.page=app::PageId::CarColors;page.Draw(ImRect(m.sidebarWidth,m.topBarHeight,width,height),ctx);ImGui::End();ImGui::PopStyleColor();ImGui::PopStyleVar();return state.page;}
 if(!launchPreview.empty()){state.page=app::PageId::Launch;state.launch.closing=launchPreview=="launch-closing";ui::LaunchPage page;page.Draw(ImRect(m.sidebarWidth,m.topBarHeight,width,height),ctx);if(state.launch.closeRequested)sawCloseRequest=true;ImGui::End();ImGui::PopStyleColor();ImGui::PopStyleVar();return state.page;}
 if(customPreview) { state.page=app::PageId::Titles;state.titles.activeTab=1;state.titles.customText="RocketSwap";state.titles.customColorHex="#AEF7FF";state.titles.customGlowHex="#43AFFF";ui::TitlesPage page;page.Draw(ImRect(m.sidebarWidth,m.topBarHeight,width,height),ctx);ImGui::End();ImGui::PopStyleColor();ImGui::PopStyleVar();return state.page; }
 if(dashboardPreview){ui::DashboardPage page;page.Draw(ImRect(m.sidebarWidth,m.topBarHeight,width,height),ctx);ImGui::End();ImGui::PopStyleColor();ImGui::PopStyleVar();return state.page;}
 ImRect area(m.sidebarWidth+m.pagePadX,m.topBarHeight+m.pagePadY,width-m.pagePadX,height-m.pagePadY);
 const char* desc=settings?"Rocket League location and application preferences.":"Spawn this item or use it as the original item in a visual swap.";
 auto header=ui::TakeTop(area,ui::PageHeaderHeight(desc,area.GetWidth()));
 ui::PageHeader(header,settings?"Settings":"Choose an action",desc);
 if(settings) {
  ui::SectionHeading(ui::TakeTop(area,36*scale),"Appearance","",nullptr);
  auto panel=ui::TakeTop(area,300*scale);ui::Surface(panel);auto rows=ui::Inset(panel,m.xl,m.md);
  auto line=ui::TakeTop(rows,74*scale);auto control=ui::ListRow(line,"Theme","Choose the application's surface palette.",180*scale);
  int themeIndex=0;ui::Dropdown("##theme",control,{"Charcoal","Midnight","Graphite"},themeIndex);
  line=ui::TakeTop(rows,74*scale);control=ui::ListRow(line,"Interface scale","Keep text and controls comfortable on your display.",180*scale);
  int size=1;ui::Dropdown("##scale",control,{"90%","100%","110%","125%"},size);
  line=ui::TakeTop(rows,74*scale);control=ui::ListRow(line,"Animated background","Motion behind the application workspace.",52*scale);
  bool animated=true;ui::Toggle("##animated",control,animated);
  line=ui::TakeTop(rows,74*scale);control=ui::ListRow(line,"Reduce motion","Use quieter transitions throughout the interface.",52*scale);
  bool reduce=false;ui::Toggle("##reduce",control,reduce);
 } else {
  auto choice=ui::TakeTop(area,56*scale);ui::Surface(choice,ui::SurfaceLevel::Raised,m.radiusMd);
  auto inner=ui::Inset(choice,m.xl,m.md);ui::draw::TextIn(dl,type::Role::BodyStrong,inner,c.textPrimary,"Fennec",ui::draw::Align::Left);
  ui::ButtonOptions actionOptions;actionOptions.size=ui::ButtonSize::Small;actionOptions.variant=ui::ButtonVariant::Secondary;
  auto back=ui::RightCenter(inner,{72*scale,m.controlSm});ui::Button("##back",back,"Back",actionOptions);inner.Max.x=back.Min.x-m.md;
  actionOptions.variant=ui::ButtonVariant::Primary;auto spawn=ui::RightCenter(inner,{110*scale,m.controlSm});ui::Button("##spawn",spawn,"Spawn item",actionOptions);inner.Max.x=spawn.Min.x-m.md;
  actionOptions.primaryColor=theme::Hex(0x247A68);auto swap=ui::RightCenter(inner,{110*scale,m.controlSm});ui::Button("##swap",swap,"Swap item",actionOptions);
  ui::SkipTop(area,m.xl);
  bool compact=area.GetWidth()<840*scale;
  auto filters=ui::TakeTop(area,compact?m.controlMd*2+m.md:m.controlMd);
  ImRect row(filters.Min.x,filters.Min.y,filters.Max.x,filters.Min.y+m.controlMd);
  int category=0,rarity=0,view=0;
  auto cat=ui::TakeLeft(row,200*scale);ui::Dropdown("##category",cat,{"All items","Bodies"},category);row.Min.x+=m.md;
  auto searchRow=row;
  if(compact)row=ImRect(filters.Min.x,filters.Min.y+m.controlMd+m.md,filters.Max.x,filters.Max.y);
  auto views=ui::TakeRight(row,72*scale);ui::SegmentedOptions viewOptions;viewOptions.icons={icons::Icon::Grid,icons::Icon::List};viewOptions.iconOnly=true;viewOptions.compact=true;
  ui::SegmentedControl("##view",views,{"Grid","List"},view,viewOptions);row.Max.x-=m.md;
  auto rare=ui::TakeRight(row,150*scale);ui::Dropdown("##rarity",rare,{"Any rarity","Common","Import"},rarity);row.Max.x-=m.md;
  ui::ButtonOptions owned;auto ownedBox=ui::TakeRight(row,158*scale);ui::Button("##owned",ownedBox,"Show owned only",owned);row.Max.x-=m.md;
  std::string search;ui::SearchFieldOptions searchOptions;searchOptions.placeholder="Search items and series";
  ui::SearchField("##search",compact?searchRow:row,search,searchOptions);
  ui::SkipTop(area,m.lg);ui::draw::TextIn(dl,type::Role::Caption,ui::TakeTop(area,28*scale),c.textTertiary,"Ctrl + click to select multiple items.",ui::draw::Align::Left);
  auto footer=ui::TakeBottom(area,32*scale);ui::draw::HDivider(dl,footer.Min.x,footer.Max.x,footer.Min.y,c.borderSubtle);
  ui::draw::TextIn(dl,type::Role::Caption,footer,c.textTertiary,"12 items shown",ui::draw::Align::Left);
  auto grid=ui::ComputeGrid(area.GetWidth(),155*scale,m.lg);const char* names[]={"Octane","Fennec","Dominus","Breakout","Merc","Takumi"};
  ImGui::PushClipRect(area.Min,area.Max,true);
  for(int i=0;i<12;++i) {
   int col=i%grid.columns,row=i/grid.columns;float h=ui::ItemCardHeight(grid.cellWidth);float x=area.Min.x+col*(grid.cellWidth+grid.gap), y=area.Min.y+row*(h+grid.gap);
   if(y>=area.Max.y)break;
   ui::ItemCardData card;card.name=names[i%6];card.subtitle=i%6==1?"Import":i%6==5?"Very Rare":"Common";card.accentRgb=i%6==1?0xD95C72:i%6==5?0x9D77DA:0x8994A1;card.selected=i==1;
   auto image=Asset("assets/catalog-icons/bodies/"+std::string(card.name)+".png");card.icon=image.id;card.iconSize=image.size;
   ui::ItemCard(("##item"+std::to_string(i)).c_str(),ImRect(x,y,x+grid.cellWidth,y+h),card);
  }
  ImGui::PopClipRect();
 }
 if(!popupPreview.empty()) {
  ui::ModalOptions opts;opts.width=500*scale;
  bool owned=popupPreview.find("owned")!=std::string::npos;
  opts.title=owned?"Show your owned items":"Revert all spawned items?";
  opts.description=owned?"RocketSwap reads the inventory saved on this PC.":"RocketSwap will remove every local item it spawned and create one recovery backup first.";
  opts.icon=owned?icons::Icon::Package:icons::Icon::Refresh;
  const std::string message=owned?app::Tr("Launch Rocket League once, wait until the main menu appears, then close the game. Return here and scan your items."):
   std::string("11")+app::Tr(" spawned items will be removed in one operation. Keep Rocket League closed until it finishes.");
  if(!ImGui::IsPopupOpen("##popupPreview"))ui::OpenModal("##popupPreview");
  auto frame=ui::BeginModal("##popupPreview",opts,ui::draw::TextWrappedHeight(type::Role::Body,opts.width-m.xxl*2,message.c_str()),m.controlMd);
  if(frame.open) {
   ui::draw::TextWrapped(ImGui::GetWindowDrawList(),type::Role::Body,frame.body.Min,frame.body.GetWidth(),c.textSecondary,message.c_str());
   auto actions=frame.footer;ui::ButtonOptions action;action.variant=owned?ui::ButtonVariant::Primary:ui::ButtonVariant::Danger;
   const char* main=owned?"Go to Launch":"Revert all";auto mainBox=ui::TakeRight(actions,ui::ButtonWidth(main,action));actions.Max.x-=m.md;
   ui::Button("##confirm",mainBox,main,action);action.variant=ui::ButtonVariant::Secondary;const char* other=owned?"Scan now":"Cancel";
   ui::Button("##cancel",ui::TakeRight(actions,ui::ButtonWidth(other,action)),other,action);
   if(frame.body.Max.y>frame.footer.Min.y)throw std::runtime_error("Dialog body overlaps its actions");
  }
  ui::EndModal(frame);
 }
 ImGui::End();ImGui::PopStyleColor();ImGui::PopStyleVar();return state.page;
}
int main() { try {
 const char* testState=std::getenv("RS_UI_TEST_STATE_DIR");const char* localState=std::getenv("LOCALAPPDATA");
 if(!testState||!localState)throw std::runtime_error("Set RS_UI_TEST_STATE_DIR and LOCALAPPDATA to an isolated build subfolder before running UI save tests.");
 const auto testPath=std::filesystem::weakly_canonical(testState);const auto buildRoot=std::filesystem::weakly_canonical("build");const auto relative=testPath.lexically_relative(buildRoot);
 if(testPath!=std::filesystem::weakly_canonical(localState)||relative.empty()||relative.is_absolute()||*relative.begin()==".."||testPath==buildRoot)throw std::runtime_error("UI save tests must use an isolated subfolder of this workspace's build directory.");
 if(app::LanguageNames().size()!=4 || app::LanguageNames()[3]!="Deutsch")throw std::runtime_error("Missing German language");
 app::SetLanguage(3);if(std::string(app::Tr("Settings"))!="Einstellungen" || std::string(app::Tr("Cancel"))!="Abbrechen")throw std::runtime_error("German translation mismatch");
 app::SetLanguage(1);if(std::string(app::Tr("Dashboard"))!="Inicio")throw std::runtime_error("Spanish index changed");
 app::SetLanguage(2);if(std::string(app::Tr("Dashboard"))!="Accueil")throw std::runtime_error("French index changed");
 app::SetLanguage(0);
 ImGui::CreateContext();auto& io=ImGui::GetIO();io.IniFilename=nullptr;
 io.BackendFlags|=ImGuiBackendFlags_RendererHasTextures|ImGuiBackendFlags_RendererHasVtxOffset;
 std::string error;if(!type::LoadFonts("assets",&error))throw std::runtime_error(error);
 struct Case {const char* name;int w,h;float s;bool settings;};
 for(auto c:{Case{"car-colors",1366,1000,1,false},Case{"car-colors-small",940,620,1,false},Case{"car-colors-editor",1366,1000,1,false},Case{"car-colors-save-primary",1366,1000,1,false},Case{"car-colors-save-secondary",1366,1000,1,false},Case{"launch",1366,900,1,false},Case{"launch-running",1366,900,1,false},Case{"launch-closing",1366,900,1,false},Case{"launch-close-click",1366,900,1,false},Case{"custom-text-wheel",1366,900,1,false},Case{"custom-glow-wheel",1366,900,1,false},Case{"custom-dropdown",1366,900,1,false},Case{"custom-titles",1366,900,1,false},Case{"custom-compact",940,620,1,false},Case{"custom-scaled",1600,1100,1.25f,false},Case{"owned-en",1366,900,1,false},Case{"revert-en",1366,900,1,false},Case{"owned-de",1366,900,1,false},Case{"revert-de",1366,900,1,false},Case{"dashboard",1366,900,1,false},Case{"items",1366,900,1,false},Case{"compact",1024,720,1,false},Case{"minimum",940,620,1,false},Case{"scaled",1600,1100,1.25f,false},Case{"settings",1366,900,1,true}}) {
  popupPreview=(std::string(c.name).find("owned")!=std::string::npos || std::string(c.name).find("revert")!=std::string::npos)?c.name:"";
  app::SetLanguage(std::string(c.name).find("-de")!=std::string::npos?3:0);
  carColorsPreview=std::string(c.name).starts_with("car-colors")?c.name:"";launchPreview=std::string(c.name).find("launch")==0?c.name:"";dashboardPreview=std::string(c.name)=="dashboard";customPreview=std::string(c.name).find("custom-")==0;
  theme::Active().Rebuild(theme::Surface::Charcoal,0x5E6AD2,c.s);io.DisplaySize={(float)c.w,(float)c.h};ImGui::GetStyle().FontScaleDpi=c.s;
  bool reachedSettings=false;
  for(int frame=0;frame<48;++frame) {
   io.DeltaTime=1.f/60;
   if(std::string(c.name)=="car-colors-save-primary"||std::string(c.name)=="car-colors-save-secondary") {
    const bool second=std::string(c.name)=="car-colors-save-secondary";float x=second?824.f:280.f;
    if(frame==18)io.AddMousePosEvent(x,336);
    if(frame==20)io.AddMouseButtonEvent(0,true);if(frame==21)io.AddMouseButtonEvent(0,false);
    if(frame==24)io.AddMousePosEvent(x+150,622);
    if(frame==25)io.AddMouseButtonEvent(0,true);if(frame==26)io.AddMouseButtonEvent(0,false);
    if(frame==28){io.AddKeyEvent(ImGuiMod_Ctrl,true);io.AddKeyEvent(ImGuiKey_A,true);}
    if(frame==29){io.AddKeyEvent(ImGuiKey_A,false);io.AddKeyEvent(ImGuiMod_Ctrl,false);io.AddInputCharactersUTF8(second?"445566":"112233");}
    if(frame==34)io.AddMousePosEvent(x+150,662);
    if(frame==35)io.AddMouseButtonEvent(0,true);if(frame==36)io.AddMouseButtonEvent(0,false);
    if(frame==39)io.AddMousePosEvent(1260,174);
    if(frame==40)io.AddMouseButtonEvent(0,true);if(frame==41)io.AddMouseButtonEvent(0,false);
   } else if(std::string(c.name)=="car-colors-editor") {
    if(frame==18)io.AddMousePosEvent(280,336);
    if(frame==20)io.AddMouseButtonEvent(0,true);
    if(frame==21)io.AddMouseButtonEvent(0,false);
   } else if(std::string(c.name)=="minimum") {
    if(frame==18)io.AddMousePosEvent(76,240);
    if(frame==20)io.AddMouseWheelEvent(0,-6);
    if(frame==21)io.AddMousePosEvent(76,471);
    if(frame==22)io.AddMouseButtonEvent(0,true);
    if(frame==23)io.AddMouseButtonEvent(0,false);
    if(frame==30)io.AddMouseWheelEvent(0,6);
    if(frame==32)io.AddMousePosEvent(-1000,-1000);
   } else if(std::string(c.name)=="launch-close-click"){if(frame==18)io.AddMousePosEvent(1262,209);if(frame==20)io.AddMouseButtonEvent(0,true);if(frame==21)io.AddMouseButtonEvent(0,false);} else if(std::string(c.name)=="custom-text-wheel" || std::string(c.name)=="custom-glow-wheel") { if(frame==18)io.AddMousePosEvent(std::string(c.name)=="custom-text-wheel"?420:700,538); if(frame==20)io.AddMouseButtonEvent(0,true); if(frame==21)io.AddMouseButtonEvent(0,false); } else if(std::string(c.name)=="custom-dropdown") {
    if(frame==18)io.AddMousePosEvent(1100,613);
    if(frame==20)io.AddMouseButtonEvent(0,true);
    if(frame==21)io.AddMouseButtonEvent(0,false);
   } else io.AddMousePosEvent(-1000,-1000);
   ui::anim::NewFrame(io.DeltaTime);ImGui::NewFrame();if(frame==0 && ImGui::GetCurrentContext()->OpenPopupStack.Size>0)ImGui::ClosePopupToLevel(0,false);
   auto page=Draw(c.w,c.h,c.s,c.settings);
   if(std::string(c.name)=="minimum" && page==app::PageId::Settings)reachedSettings=true;
   if(std::string(c.name)=="car-colors-editor"&&frame==47&&!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId|ImGuiPopupFlags_AnyPopupLevel))throw std::runtime_error("Car color box did not open its editor");
   ImGui::Render();if(frame==47)Export(c.name);
   if(std::string(c.name)=="minimum" && frame==21)Export("minimum-scrolled");
   if(std::string(c.name)=="minimum" && frame>=20 && frame<=24)std::cout<<"Frame "<<frame<<" page "<<(int)page<<std::endl;
  }
  if(std::string(c.name)=="car-colors-save-primary"||std::string(c.name)=="car-colors-save-secondary"){
    const auto path=std::filesystem::path(std::getenv("LOCALAPPDATA"))/"RocketSwapRS"/"car-colors.txt";
    std::ifstream input(path);nlohmann::json saved;input>>saved;
    if(!saved.at("primaryRows").empty()||!saved.at("secondaryRows").empty())throw std::runtime_error("Editing a box added a row");
    if(saved.at("primaryOverrides").value("0","")!="112233"||saved.at("primaryOverrides").size()!=1)throw std::runtime_error("Primary box edit not saved exactly");
    if(std::string(c.name)=="car-colors-save-secondary"&&(saved.at("secondaryOverrides").value("0","")!="445566"||saved.at("secondaryOverrides").size()!=1))throw std::runtime_error("Secondary box edit not independent");
    if(std::string(c.name)=="car-colors-save-primary"&&!saved.at("secondaryOverrides").empty())throw std::runtime_error("Primary edit changed secondary");
  }
  if(std::string(c.name)=="minimum" && !reachedSettings)throw std::runtime_error("Minimum-window sidebar scroll/click did not reach Settings");
  std::cout<<c.name<<" rendered "<<c.w<<"x"<<c.h<<"\n";
 }
 if(!sawCloseRequest)throw std::runtime_error("Close button did not request session closure");
 ImGui::DestroyContext();
 } catch(const std::exception& error) {std::cerr<<error.what()<<std::endl;return 1;}
}
