#include "ui/pages/MiscellaneousPage.h"
#include "backend/ArenaColors.h"
#include "backend/Appearance.h"
#include "backend/AerialTrainer.h"
#include "backend/LobbyBackgrounds.h"
#include "backend/MatchMap.h"
#include "backend/NativeUnderglow.h"
#include "backend/InstantSuite.h"
#include "ui/pages/ProfilePicturePanel.h"
#include "app/HolidayEvent.h"
#include "ui/components/HolidayEventModal.h"
#include "ui/components/Modal.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <future>
#include <filesystem>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>
#include <windows.h>

#include "app/GameFpsOverlay.h"
#include "ui/components/Dropdown.h"
#include "ui/components/Button.h"
#include "ui/components/ColorWheel.h"
#include "ui/components/SearchField.h"
#include "ui/components/PageHeader.h"
#include "ui/components/Panel.h"
#include "ui/components/Slider.h"
#include "ui/components/Toggle.h"
#include "ui/components/Toast.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Icons.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui { namespace {

bool ParseArenaHex(std::string value, float color[3]) {
    if (!value.empty() && value.front() == '#') value.erase(0, 1);
    if (value.size() != 6 || !std::all_of(value.begin(), value.end(), [](unsigned char ch) { return std::isxdigit(ch) != 0; })) return false;
    for (int i = 0; i < 3; ++i) color[i] = std::stoi(value.substr(i * 2, 2), nullptr, 16) / 255.0f;
    return true;
}

std::string ArenaHexFromColor(const float color[3]) {
    char value[8];
    std::snprintf(value, sizeof(value), "#%02X%02X%02X",
        std::clamp(static_cast<int>(color[0] * 255.0f + 0.5f), 0, 255),
        std::clamp(static_cast<int>(color[1] * 255.0f + 0.5f), 0, 255),
        std::clamp(static_cast<int>(color[2] * 255.0f + 0.5f), 0, 255));
    return value;
}


// Lobby background ids -> the arena whose menu preview art they show.
const char* LobbyPreviewMap(const std::string& id) {
    static const std::pair<const char*, const char*> kMap[] = {
        {"MMBG_EuroDusk", "eurostadium_dusk_p"},     {"MMBG_ParisSnowy", "eurostadium_snownight_p"},
        {"MMBG_AquaGrass", "underwater_grs_p"},      {"MMBG_Beach", "beach_p"},
        {"MMBG_Beach_Night", "beach_night_p"},       {"MMBG_BeachNightGrass", "beach_night_grs_p"},
        {"MMBG_Woods", "woods_p"},                   {"MMBG_WoodsNight", "woods_night_p"},
        {"MMBG_China", "chn_stadium_p"},             {"MMBG_FireAndIce", "fni_stadium_p"},
        {"MMBG_TokyoArcade", "neotokyo_arcade_p"},   {"MMBG_TokyoHax", "neotokyo_hax_p"},
        {"MMBG_TokyoToon", "neotokyo_toon_p"},       {"MMBG_FutureUtopia", "uf_day_p"},
        {"MMBG_FuturaNight", "uf_night_p"},          {"MMBG_Anniversary", "stadium_10a_p"},
        {"MMBG_Circuit", "stadium_race_day_p"},      {"MMBG_Mall", "mall_day_p"},
        {"MMBG_Paris", "paname_dusk_p"},             {"MMBG_Vida", "ff_dusk_p"},
        {"MMBG_Outlaw", "outlaw_p"},                 {"MMBG_Oasis", "outlaw_oasis_p"},
        {"MMBG_UtopiaLux", "utopiastadium_lux_p"},   {"MMBG_UtopiaSnow", "utopiastadium_snow_p"},
        {"MMBG_ParkDay", "park_p"},                  {"MMBG_ParkSnowy", "park_snowy_p"},
        {"MMBG_Halloween", "farm_hw_p"},             {"MMBG_HauntedStation", "haunted_trainstation_p"},
        {"MMBG_Music", "music_p"},                   {"MMBG_Arc", "arc_standard_p"},
        {"MMBG_Street", "street_p"},                 {"MMBG_ThrowbackHockey", "throwbackhockey_p"},
    };
    for (const auto& [key, map] : kMap)
        if (id == key) return map;
    return nullptr;
}

// "Park_Bman_P.upk" -> "map-previews/park_bman_p.jpg"
std::string MapPreviewPath(std::string map) {
    if (map.size() > 4 && map.compare(map.size() - 4, 4, ".upk") == 0) map.resize(map.size() - 4);
    for (auto& ch : map) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return "map-previews/" + map + ".jpg";
}

int MapGridColumns(float width, float scale) {
    return width >= 700.f * scale ? 3 : (width >= 420.f * scale ? 2 : 1);
}

// Arena card: the game's menu preview art with the name on a dark band.
// Clickable by default; with clickable=false it is a picture only (no hover, never pressed).
bool MapPreviewCard(const char* id, const ImRect& box, const platform::Texture& tex, const char* label, bool selected,
                    bool clickable = true) {
    const auto& m = theme::M();
    const auto& c = theme::C();
    const float scale = theme::Active().scale();
    auto* dl = ImGui::GetWindowDrawList();
    const Interaction it = Interactive(id, box);
    const float hover = clickable ? it.hover : 0.f;
    if (clickable && it.hovered) SetCursor(Cursor::Hand);
    if (!it.visible) return clickable && it.pressed;

    const float r = m.radiusMd;
    if (tex.valid()) {
        // Slightly dimmed at rest so hover and selection read clearly.
        const int lum = static_cast<int>(205.f + 50.f * std::max(hover, selected ? 1.f : 0.f));
        draw::ImageCover(dl, tex.id, tex.size, box, r, IM_COL32(lum, lum, lum, 255));
    } else {
        dl->AddRectFilled(box.Min, box.Max, c.surfaceRaised, r);
    }

    const float bandH = type::LineHeight(type::Role::BodyStrong) + m.md * 2.f;
    const float fadeH = bandH * 0.8f;
    const ImRect band(box.Min.x, box.Max.y - bandH, box.Max.x, box.Max.y);
    dl->AddRectFilledMultiColor(ImVec2(box.Min.x, band.Min.y - fadeH), ImVec2(box.Max.x, band.Min.y),
                                IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0),
                                IM_COL32(0, 0, 0, 175), IM_COL32(0, 0, 0, 175));
    dl->AddRectFilled(band.Min, band.Max, IM_COL32(0, 0, 0, 175), r, ImDrawFlags_RoundCornersBottom);

    const float checkS = 20.f * scale;
    const float textPad = m.md + 2.f * scale;
    const float textW = std::max(0.f, band.GetWidth() - textPad * 2.f - (selected ? checkS + m.sm : 0.f));
    const std::string name = draw::Truncate(type::Role::BodyStrong, label, textW);
    draw::TextIn(dl, type::Role::BodyStrong, ImRect(band.Min.x + textPad, band.Min.y, band.Min.x + textPad + textW, band.Max.y),
                 IM_COL32(255, 255, 255, 240), name.c_str(), draw::Align::Left);

    if (selected) {
        const ImVec2 cc(band.Max.x - textPad - checkS * 0.5f, band.GetCenter().y);
        dl->AddCircleFilled(cc, checkS * 0.5f, c.accent, 24);
        icons::DrawCentered(dl, icons::Icon::Check, cc, checkS * 0.62f, c.onAccent);
        draw::RectOutline(dl, box, c.accent, r, 2.f * scale);
    } else {
        draw::RectOutline(dl, box, hover > 0.01f ? IM_COL32(255, 255, 255, static_cast<int>(30 + 50 * hover)) : c.borderSubtle,
                          r, 1.f);
    }
    return clickable && it.pressed;
}

} // namespace

void MiscellaneousPage::StartArenaColors(PageContext& context, bool restore) {
    if (backend::arenaColorsBusy.load()) return;
    auto* titles = context.services.titles;
    if (!titles) return;
    auto config = titles->ArenaTheme();
    float parsed[3]{};
    if (!restore && (!ParseArenaHex(arenaBlueHex_, parsed) || !ParseArenaHex(arenaOrangeHex_, parsed))) {
        PushToast(ToastTone::Error, "Arena team colors", "Enter a complete six-digit color for each team.");
        return;
    }
    config.enabled = !restore;
    config.name = "Custom";
    config.blueColor = arenaBlueHex_;
    config.orangeColor = arenaOrangeHex_;
    backend::arenaColorsBusy.store(true);
    try {
        arenaColorTask_ = std::async(std::launch::async, [hub = context.services,
            assets = std::filesystem::u8path(context.assetsDir), config, restore] {
            return backend::ApplyArenaColors(hub, assets, config, restore);
        });
    } catch (...) { backend::arenaColorsBusy.store(false); }
}

void MiscellaneousPage::Draw(const ImRect& content, PageContext& context) {
    if (context.requestedSection >= 0) {
        selectedTab_ = context.requestedSection;
        // A global jump must also reveal the tool on builds with local plugin filters.
        [](auto& page) {
            if constexpr (requires { page.pluginSearch_; page.pluginCategory_; }) {
                page.pluginSearch_.clear();
                page.pluginCategory_ = 0;
            }
        }(*this);
    }

    const theme::Metrics& m = theme::M();
    ImRect area = PageContentRect(content, m.pageWideMaxWidth);
    const float width = area.GetWidth();
    PageHeader(TakeTop(area, PageHeaderHeight(app::PageDescription(app::PageId::Miscellaneous), width)),
               "Miscellaneous", app::PageDescription(app::PageId::Miscellaneous));

    enum class ToolCategory { Visuals = 1, Gameplay = 2, Utility = 3 };
    struct Tool {
        const char* label;
        const char* description;
        ToolCategory category;
    };
    // Keep these indices paired with the feature handlers below.
    static constexpr std::array tools{
        Tool{"Arena Colors", "Set the colors for the blue and orange teams.", ToolCategory::Visuals},
        Tool{"Car Colors", "Customize your garage color palette.", ToolCategory::Visuals},
        Tool{"Ping Spoof", "Configure ping display and view diagnostics.", ToolCategory::Utility},
        Tool{"Profile Pictures", "Set your local profile picture.", ToolCategory::Visuals},
        Tool{"Performance", "Configure the FPS and frame-time display.", ToolCategory::Utility},
        Tool{"Underglow", "Configure underglow and brightness.", ToolCategory::Visuals},
        Tool{"Lobby", "Choose an arena for the main menu.", ToolCategory::Visuals},
        Tool{"Camera", "Adjust extended camera ranges.", ToolCategory::Gameplay},
        Tool{"Custom Sounds", "Manage replacement sound effects.", ToolCategory::Utility},
        Tool{"Quick Chat", "Set up custom quick chat messages.", ToolCategory::Utility},
        Tool{"Wheel Camber", "Adjust how your wheels are angled.", ToolCategory::Visuals},
        Tool{"Instant Suite", "Choose what happens after a match.", ToolCategory::Gameplay},
        Tool{"Custom Cars", "Manage custom car models.", ToolCategory::Visuals},
        Tool{"Wheel Trim", "Customize wheel trim colors.", ToolCategory::Visuals},
        Tool{"Headlights", "Customize your local headlight color.", ToolCategory::Visuals},
        Tool{"Match Map", "Always play matches on your chosen arena.", ToolCategory::Gameplay},
        Tool{"Reset Indicator", "Customize the color of your flip reset indicator.", ToolCategory::Gameplay},
        Tool{"Demo Smoke", "Hide demolition smoke clouds for clearer visibility.", ToolCategory::Gameplay},
        Tool{"Invite by ID", "Send a live in-game party invite to anyone by their Epic ID.", ToolCategory::Utility},
        Tool{"Auto GG", "Automatically send 'gg' in chat when a match ends.", ToolCategory::Gameplay},
        Tool{"Car Trim", "Customize your car trim/outline color or enable rainbow mode.", ToolCategory::Visuals},
        Tool{"Boost Colors", "Customize your boost color or enable rainbow mode.", ToolCategory::Visuals},
        Tool{"Map Merge", "Play one arena's field inside another arena's surroundings.", ToolCategory::Gameplay},
        Tool{"Aerial Trainer", "Match approaching ghost cars mid-air in Freeplay.", ToolCategory::Gameplay},
        Tool{"Fake Credits", "Experimental: toggle client-side Credits and Tournament Credits for Item Shop and Tournament Cups.", ToolCategory::Utility},
        Tool{"Fake Drops", "Spawn and remove client-side Drops that can be opened in-game.", ToolCategory::Utility},
    };
    // Flat display order without section headers (index 5 / Underglow removed).
    static constexpr std::array order{
        0, 1, 20, 21, 3, 10, 12, 13, 14, 16,
        2, 4, 6, 15, 22, 23, 17, 18, 19, 7, 8, 9, 11, 24, 25
    };
    if (selectedTab_ == 5) selectedTab_ = 0;

    auto containsIgnoreCase = [](const char* haystack, const std::string& needle) {
        if (needle.empty()) return true;
        if (!haystack) return false;
        std::string h(haystack);
        std::string n = needle;
        for (char& ch : h) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        for (char& ch : n) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return h.find(n) != std::string::npos;
    };

    std::vector<int> filteredOrder;
    filteredOrder.reserve(order.size());
    for (const int index : order) {
        if (pluginCategory_ != 0 && static_cast<int>(tools[index].category) != pluginCategory_) continue;
        if (!containsIgnoreCase(tools[index].label, pluginSearch_) &&
            !containsIgnoreCase(tools[index].description, pluginSearch_)) {
            continue;
        }
        filteredOrder.push_back(index);
    }

    static const std::vector<std::string> kPluginCategories{
        "All plugins", "Visuals", "Gameplay", "Utility"
    };

    area.Max.y = content.Max.y - m.pagePadY;
    if (area.GetWidth() >= 880.0f * theme::Active().scale()) {
        ImRect navigation = TakeLeft(area, 196.0f * theme::Active().scale());
        area.Min.x += m.xl;
        SearchFieldOptions searchOpts;
        searchOpts.placeholder = "Search plugins";
        SearchField("##miscPluginSearch", TakeTop(navigation, SearchFieldHeight()), pluginSearch_, searchOpts);
        SkipTop(navigation, m.xs);
        Dropdown("##miscPluginCategory", TakeTop(navigation, DropdownHeight()), kPluginCategories, pluginCategory_);
        SkipTop(navigation, m.sm);
        ImGui::SetCursorScreenPos(navigation.Min);
        if (BeginScrollArea("##miscNavigation", navigation.GetSize())) {
            auto* dl = ImGui::GetWindowDrawList();
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            ImRect list(origin.x, origin.y, origin.x + navigation.GetWidth() - m.sm, origin.y + 1.e5f);
            if (filteredOrder.empty()) {
                const ImRect emptyRow = TakeTop(list, m.navItemHeight);
                draw::TextIn(dl, type::Role::Caption, Inset(emptyRow, m.md, 0.0f),
                             theme::C().textTertiary, "No matching plugins");
            }
            for (const int index : filteredOrder) {
                ImGui::PushID(index);
                const ImRect row = TakeTop(list, m.navItemHeight);
                const auto hit = Interactive("##miscTool", row);
                ImGui::PopID();
                if (context.requestedSection == index)
                    ImGui::SetScrollFromPosY(row.GetCenter().y - ImGui::GetWindowPos().y);
                if (hit.pressed) selectedTab_ = index;
                if (!hit.visible) continue;
                const auto& c = theme::C();
                const bool active = selectedTab_ == index;
                draw::Rect(dl, row, active ? c.navSelected : theme::WithAlpha(c.navHover, hit.hover), m.radiusSm);
                draw::FocusRing(dl, row, m.radiusSm, hit.focus);
                draw::TextIn(dl, type::Role::Label, Inset(row, m.md, 0.0f),
                             active ? c.accent : c.textSecondary, tools[index].label);
            }
            ReserveTo(list.Min.y);
        }
        EndScrollArea();
    } else {
        SearchFieldOptions searchOpts;
        searchOpts.placeholder = "Search plugins";
        SearchField("##miscPluginSearchNarrow", TakeTop(area, SearchFieldHeight()), pluginSearch_, searchOpts);
        SkipTop(area, m.xs);
        Dropdown("##miscPluginCategoryNarrow", TakeTop(area, DropdownHeight()), kPluginCategories, pluginCategory_);
        SkipTop(area, m.xs);
        std::vector<std::string> labels;
        labels.reserve(filteredOrder.size());
        int pickIdx = 0;
        for (int i = 0; i < static_cast<int>(filteredOrder.size()); ++i) {
            labels.emplace_back(tools[filteredOrder[i]].label);
            if (filteredOrder[i] == selectedTab_) pickIdx = i;
        }
        if (labels.empty()) labels.emplace_back("No matching plugins");
        if (Dropdown("##miscToolPicker", TakeTop(area, DropdownHeight()), labels, pickIdx) &&
            pickIdx >= 0 && pickIdx < static_cast<int>(filteredOrder.size())) {
            selectedTab_ = filteredOrder[pickIdx];
        }
        SkipTop(area, m.lg);
    }

    const auto& active = tools[selectedTab_];
    ImRect heading = PageContentRect(area);
    heading.Min.y = area.Min.y;
    const float headerHeight = SectionHeadingHeight(active.label, active.description, heading.GetWidth());
    heading.Max.y = heading.Min.y + headerHeight;
    SectionHeading(heading, active.label, active.description);
    SkipTop(area, headerHeight);
    if (selectedTab_ == 0) DrawArenaThemes(area, context);
    else if (selectedTab_ == 1) carColors_.DrawEmbedded(area, context);
    else if (selectedTab_ == 2) pingDiagnostics_.Draw(area, context);
    else if (selectedTab_ == 3) DrawProfilePictures(area, context);
    else if (selectedTab_ == 4) DrawPerformance(area, context);
    else if (selectedTab_ == 6) DrawLobby(area, context);
    else if (selectedTab_ == 7) DrawExtendedCamera(area, context);
    else if (selectedTab_ == 8) customSounds_.Draw(area, context);
    else if (selectedTab_ == 9) quickChats_.Draw(area, context);
    else if (selectedTab_ == 10) DrawWheelCamber(area, context);
    else if (selectedTab_ == 11) DrawInstantSuite(area, context);
    else if (selectedTab_ == 12) customCars_.Draw(area, context);
    else if (selectedTab_ == 13) wheelTrim_.Draw(area, context);
    else if (selectedTab_ == 14) DrawAppearance(area,context);
    else if (selectedTab_ == 15) DrawMatchMap(area, context);
    else if (selectedTab_ == 16) DrawResetIndicator(area, context);
    else if (selectedTab_ == 17) DrawDemoSmoke(area, context);
    else if (selectedTab_ == 18) DrawInviteById(area, context);
    else if (selectedTab_ == 19) DrawAutoGG(area, context);
    else if (selectedTab_ == 20) DrawCarTrim(area, context);
    else if (selectedTab_ == 21) DrawBoostColors(area, context);
    else if (selectedTab_ == 22) DrawMapMerge(area, context);
    else if (selectedTab_ == 23) DrawAerialTrainer(area, context);
    else if (selectedTab_ == 24) DrawFakeCredits(area, context);
    else if (selectedTab_ == 25) DrawFakeDrops(area, context);

}

void MiscellaneousPage::DrawAppearance(const ImRect& content, PageContext&) {
    const auto& m = theme::M();
    const auto& c = theme::C();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##appearance", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = MiscToolColumn(content.GetWidth());
    auto* dl = ImGui::GetWindowDrawList();
    auto settings = backend::LoadAppearance();
    bool& enabled = settings.headlightsEnabled;
    std::string& hex = settings.headlightsColor;
    auto save = [&] {
        std::string error;
        if (!backend::SaveAppearance(settings, error))
            PushToast(ToastTone::Error, "Headlights", error.c_str());
    };

    float color[3]{1.0f, 1.0f, 1.0f};
    ParseArenaHex(hex, color);
    if (headlightHex_.empty()) {
        headlightHex_ = ArenaHexFromColor(color);
        if (!headlightHex_.empty() && headlightHex_.front() == '#') headlightHex_.erase(0, 1);
    }

    const float headerH = std::round(44.f * scale);
    const float pickerH = std::round(138.f * scale);
    const float swatchH = std::round(24.f * scale);
    const float hexRowH = SearchFieldHeight();
    const float panelH = m.lg * 2.f + headerH + m.md + pickerH + m.md + swatchH + m.md + hexRowH;

    const ImRect panel = TakeTop(area, panelH);
    Surface(panel);
    ImRect body = Inset(panel, m.xl, m.lg);

    ImRect header = TakeTop(body, headerH);
    ButtonOptions resetBtn;
    resetBtn.size = ButtonSize::Small;
    resetBtn.variant = ButtonVariant::Secondary;
    resetBtn.disabled = (hex == "FFFFFF" || hex == "#FFFFFF");
    const ImRect resetBox = RightCenter(header, ImVec2(ButtonWidth("Restore white", resetBtn), ButtonHeight(ButtonSize::Small)));
    if (Button("##resetHeadlights", resetBox, "Restore white", resetBtn)) {
        hex = "FFFFFF";
        headlightHex_ = "FFFFFF";
        save();
    }
    header.Max.x = resetBox.Min.x - m.lg;

    const ImRect toggleBox = LeftCenter(header, ToggleSize());
    if (Toggle("##appearanceEnabled", toggleBox, enabled)) save();
    draw::TextIn(dl, type::Role::BodyStrong,
                 ImRect(toggleBox.Max.x + m.sm, header.Min.y, header.Max.x, header.Max.y),
                 c.textPrimary, "Enable");

    SkipTop(body, m.sm);
    RowDivider(body, 0.f);
    SkipTop(body, m.sm);

    if (ColorWheel("##appearanceColor", TakeTop(body, pickerH), color)) {
        std::string next = ArenaHexFromColor(color);
        if (!next.empty() && next.front() == '#') next.erase(0, 1);
        hex = next;
        headlightHex_ = next;
        save();
    }
    SkipTop(body, m.md);
    static constexpr unsigned int kHeadlightSwatches[] = {
        0xFFFFFF, 0xFFF4D6, 0x7DD3FC, 0x00E5FF, 0x3B82F6,
        0x8B5CF6, 0xEC4899, 0xEF4444, 0xF59E0B, 0x22C55E,
    };
    if (ColorSwatches("##headlightSwatches", TakeTop(body, swatchH), color, kHeadlightSwatches, 10)) {
        std::string next = ArenaHexFromColor(color);
        if (!next.empty() && next.front() == '#') next.erase(0, 1);
        hex = next;
        headlightHex_ = next;
        save();
    }
    SkipTop(body, m.md);
    ImRect hexRow = TakeTop(body, hexRowH);
    const float chipSz = std::round(24.f * scale);
    const ImRect chipBox = LeftCenter(hexRow, ImVec2(chipSz, chipSz));
    draw::Rect(dl, chipBox,
               ImGui::ColorConvertFloat4ToU32(ImVec4(color[0], color[1], color[2], 1.f)),
               std::round(5.f * scale));
    draw::RectOutline(dl, chipBox, c.borderStrong, std::round(5.f * scale));
    const float hexLabelW = std::round(38.f * scale);
    draw::TextIn(dl, type::Role::Caption,
                 ImRect(chipBox.Max.x + m.md, hexRow.Min.y, chipBox.Max.x + m.md + hexLabelW, hexRow.Max.y),
                 c.textSecondary, "HEX");
    TextFieldOptions hexOpt;
    hexOpt.placeholder = "RRGGBB";
    hexOpt.maxLength = 6;
    const float fieldX = chipBox.Max.x + m.md + hexLabelW;
    const ImRect fieldBox(fieldX, hexRow.Min.y, std::min(fieldX + 148.f * scale, hexRow.Max.x), hexRow.Max.y);
    if (TextField("##headlightHex", fieldBox, headlightHex_, hexOpt)) {
        float parsed[3]{};
        if (ParseArenaHex(headlightHex_, parsed)) {
            std::string next = ArenaHexFromColor(parsed);
            if (!next.empty() && next.front() == '#') next.erase(0, 1);
            hex = next;
            save();
        }
    }

    ReserveTo(area.Min.y + PageBottomPadding());
    EndScrollArea();
}

void MiscellaneousPage::DrawResetIndicator(const ImRect& content, PageContext&) {
    const auto& m = theme::M();
    const auto& c = theme::C();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##resetIndicator", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = MiscToolColumn(content.GetWidth());
    auto* dl = ImGui::GetWindowDrawList();
    auto settings = backend::LoadAppearance();
    bool& enabled = settings.flipResetEnabled;
    std::string& hex = settings.flipResetColor;
    auto save = [&] {
        std::string error;
        if (!backend::SaveAppearance(settings, error))
            PushToast(ToastTone::Error, "Reset Indicator", error.c_str());
    };

    float color[3]{0.78f, 0.79f, 1.0f};
    ParseArenaHex(hex, color);
    if (flipResetHex_.empty()) {
        flipResetHex_ = ArenaHexFromColor(color);
        if (!flipResetHex_.empty() && flipResetHex_.front() == '#') flipResetHex_.erase(0, 1);
    }

    const float headerH = std::round(44.f * scale);
    const float pickerH = std::round(138.f * scale);
    const float swatchH = std::round(24.f * scale);
    const float hexRowH = SearchFieldHeight();
    const float panelH = m.lg * 2.f + headerH + m.md + pickerH + m.md + swatchH + m.md + hexRowH;

    const ImRect panel = TakeTop(area, panelH);
    Surface(panel);
    ImRect body = Inset(panel, m.xl, m.lg);

    ImRect header = TakeTop(body, headerH);
    ButtonOptions resetBtn;
    resetBtn.size = ButtonSize::Small;
    resetBtn.variant = ButtonVariant::Secondary;
    resetBtn.disabled = (hex == "C7CAFF" || hex == "#C7CAFF");
    const ImRect resetBox = RightCenter(header, ImVec2(ButtonWidth("Restore stock", resetBtn), ButtonHeight(ButtonSize::Small)));
    if (Button("##resetFlipResetColor", resetBox, "Restore stock", resetBtn)) {
        hex = "C7CAFF";
        flipResetHex_ = "C7CAFF";
        save();
    }
    header.Max.x = resetBox.Min.x - m.lg;

    const ImRect toggleBox = LeftCenter(header, ToggleSize());
    if (Toggle("##flipResetEnabled", toggleBox, enabled)) save();
    draw::TextIn(dl, type::Role::BodyStrong,
                 ImRect(toggleBox.Max.x + m.sm, header.Min.y, header.Max.x, header.Max.y),
                 c.textPrimary, "Enable");

    SkipTop(body, m.sm);
    RowDivider(body, 0.f);
    SkipTop(body, m.sm);

    if (ColorWheel("##flipResetColor", TakeTop(body, pickerH), color)) {
        std::string next = ArenaHexFromColor(color);
        if (!next.empty() && next.front() == '#') next.erase(0, 1);
        hex = next;
        flipResetHex_ = next;
        save();
    }
    SkipTop(body, m.md);
    static constexpr unsigned int kResetSwatches[] = {
        0xC7CAFF, 0x00E5FF, 0x3B82F6, 0xA855F7, 0xEC4899,
        0xEF4444, 0xF97316, 0xFACC15, 0x22C55E, 0xFFFFFF,
    };
    if (ColorSwatches("##flipResetSwatches", TakeTop(body, swatchH), color, kResetSwatches, 10)) {
        std::string next = ArenaHexFromColor(color);
        if (!next.empty() && next.front() == '#') next.erase(0, 1);
        hex = next;
        flipResetHex_ = next;
        save();
    }
    SkipTop(body, m.md);
    ImRect hexRow = TakeTop(body, hexRowH);
    const float chipSz = std::round(24.f * scale);
    const ImRect chipBox = LeftCenter(hexRow, ImVec2(chipSz, chipSz));
    draw::Rect(dl, chipBox,
               ImGui::ColorConvertFloat4ToU32(ImVec4(color[0], color[1], color[2], 1.f)),
               std::round(5.f * scale));
    draw::RectOutline(dl, chipBox, c.borderStrong, std::round(5.f * scale));
    const float hexLabelW = std::round(38.f * scale);
    draw::TextIn(dl, type::Role::Caption,
                 ImRect(chipBox.Max.x + m.md, hexRow.Min.y, chipBox.Max.x + m.md + hexLabelW, hexRow.Max.y),
                 c.textSecondary, "HEX");
    TextFieldOptions hexOpt;
    hexOpt.placeholder = "RRGGBB";
    hexOpt.maxLength = 6;
    const float fieldX = chipBox.Max.x + m.md + hexLabelW;
    const ImRect fieldBox(fieldX, hexRow.Min.y, std::min(fieldX + 148.f * scale, hexRow.Max.x), hexRow.Max.y);
    if (TextField("##flipResetHex", fieldBox, flipResetHex_, hexOpt)) {
        float parsed[3]{};
        if (ParseArenaHex(flipResetHex_, parsed)) {
            std::string next = ArenaHexFromColor(parsed);
            if (!next.empty() && next.front() == '#') next.erase(0, 1);
            hex = next;
            save();
        }
    }

    ReserveTo(area.Min.y + PageBottomPadding());
    EndScrollArea();
}

void MiscellaneousPage::DrawDemoSmoke(const ImRect& content, PageContext&) {
    const auto& m = theme::M();
    const auto& c = theme::C();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##demoSmoke", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = MiscToolColumn(content.GetWidth());
    auto* dl = ImGui::GetWindowDrawList();
    auto settings = backend::LoadAppearance();
    auto save = [&] {
        std::string error;
        if (!backend::SaveAppearance(settings, error))
            PushToast(ToastTone::Error, "Demo Smoke", error.c_str());
    };

    const char* smokeHelp = "Removes the opaque smoke clouds from car demolitions while keeping sparks and debris.";
    const char* boomHelp = "Also removes the floating \"BOOM!\" sprite so demolitions never block your view of the ball.";
    const float toggleW = ToggleSize().x;
    const auto rowH = [&](const char* help) {
        return ListRowHeight(help, area.GetWidth() - m.xl * 2.0f - toggleW - m.x3l);
    };
    const float panelH = rowH(smokeHelp) + rowH(boomHelp) + m.md * 2.f;
    const ImRect panel = TakeTop(area, panelH);
    Surface(panel);
    ImRect body = Inset(panel, 0.0f, m.md);

    const ImRect r1 = TakeTop(body, rowH(smokeHelp));
    if (Toggle("##hideDemoSmoke", ListRow(r1, "Hide demolition smoke", smokeHelp, toggleW, false, ToggleSize().y),
               settings.hideDemoSmoke)) {
        save();
    }
    const ImRect r2 = TakeTop(body, rowH(boomHelp));
    RowDivider(r2, m.xl);
    if (Toggle("##hideDemoBoom", ListRow(r2, "Hide \"BOOM!\" text", boomHelp, toggleW, false, ToggleSize().y),
               settings.hideDemoBoomText)) {
        save();
    }

    ReserveTo(area.Min.y + PageBottomPadding());
    EndScrollArea();
}

void MiscellaneousPage::DrawAerialTrainer(const ImRect& content, PageContext&) {
    const auto& m = theme::M();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##aerialTrainer", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = MiscToolColumn(content.GetWidth());
    auto config = backend::LoadAerialTrainer();
    auto save = [&] {
        std::string error;
        if (!backend::SaveAerialTrainer(config, error)) PushToast(ToastTone::Error, "Aerial Trainer", error.c_str());
        else PushToast(ToastTone::Success, "Aerial Trainer", "Saved. Applies the next time you launch through RocketSwap.");
    };
    const char* enabledHelp = "In Freeplay your car is held mid-air at the centre. Turn it to match each ghost car before it reaches you.";
    const char* difficultyHelp = "Easy 3.0 s and 70% to hit, Medium 2.2 s and 78%, Hard 1.6 s and 85%.";
    const char* bodyHelp = "The car model used for the ghost.";
    const char* hitboxHelp = "Draw hitbox outlines around the ghost and your car.";
    const float controlWidth = std::min(m.x6l * 4.0f, area.GetWidth() * 0.45f);
    const auto rowHeight = [&](const char* help, float control) {
        return ListRowHeight(help, area.GetWidth() - m.xl * 2.0f - control - m.x3l);
    };
    const float toggleWidth = ToggleSize().x;
    const ImRect panel = TakeTop(area, rowHeight(enabledHelp, toggleWidth) + rowHeight(difficultyHelp, controlWidth) +
                                           rowHeight(bodyHelp, controlWidth) + rowHeight(hitboxHelp, toggleWidth) + m.md * 2.0f);
    Surface(panel);
    ImRect body = Inset(panel, 0.0f, m.md);
    const auto rowControl = [&](const char* label, const char* help, float width, float height) {
        const ImRect row = TakeTop(body, rowHeight(help, width));
        if (row.Min.y > panel.Min.y + m.md) RowDivider(row, m.xl);
        return ListRow(row, label, help, width, false, height);
    };
    if (Toggle("##aerialEnabled", rowControl("Enable Aerial Trainer", enabledHelp, toggleWidth, ToggleSize().y), config.enabled))
        save();
    int difficulty = config.difficulty == "easy" ? 0 : config.difficulty == "medium" ? 1 : 2;
    if (Dropdown("##aerialDifficulty", rowControl("Difficulty", difficultyHelp, controlWidth, DropdownHeight()),
                 {"Easy", "Medium", "Hard"}, difficulty)) {
        config.difficulty = difficulty == 0 ? "easy" : difficulty == 1 ? "medium" : "hard";
        save();
    }
    int ghostBody = config.ghostBody == "fennec" ? 1 : config.ghostBody == "dominus" ? 2 : 0;
    if (Dropdown("##aerialBody", rowControl("Ghost Car", bodyHelp, controlWidth, DropdownHeight()),
                 {"Octane", "Fennec", "Dominus"}, ghostBody)) {
        config.ghostBody = ghostBody == 1 ? "fennec" : ghostBody == 2 ? "dominus" : "octane";
        save();
    }
    if (Toggle("##aerialHitboxes", rowControl("Show Hitboxes", hitboxHelp, toggleWidth, ToggleSize().y), config.hitboxes))
        save();
    SkipTop(area, m.md);
    const ImRect credit = TakeTop(area, std::round(20.f * theme::Active().scale()));
    draw::TextIn(ImGui::GetWindowDrawList(), type::Role::Caption, Inset(credit, m.xl, 0.0f), theme::C().textSecondary,
                 "Concept by TKO.");
    ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea();
}

void MiscellaneousPage::DrawInstantSuite(const ImRect& content, PageContext&) {
    const auto& m = theme::M();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##instantSuite", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = MiscToolColumn(content.GetWidth());
    auto config = backend::LoadInstantSuite();
    auto save = [&] {
        std::string error;
        if (!backend::SaveInstantSuite(config, error)) PushToast(ToastTone::Error, "Instant Suite", error.c_str());
    };
    const char* enabledHelp = "Turn off to stop automatic actions while the game is running.";
    const char* queueHelp = "Find another game in your previous mode.";
    const char* actionHelp = "Freeplay always uses your last arena.";
    const char* delayHelp = "Seconds to wait after the match.";
    const char* casualHelp = "Also run after casual games.";
    const char* privateHelp = "Freeplay or main menu only; no auto-queue.";
    const float controlWidth = std::min(m.x6l * 4.0f, area.GetWidth() * 0.45f);
    const auto rowHeight = [&](const char* help, float control) {
        return ListRowHeight(help, area.GetWidth() - m.xl * 2.0f - control - m.x3l);
    };
    const float toggleWidth = ToggleSize().x;
    const float panelHeight = rowHeight(enabledHelp, toggleWidth) + rowHeight(queueHelp, toggleWidth) +
        rowHeight(actionHelp, controlWidth) + rowHeight(delayHelp, controlWidth) +
        rowHeight(casualHelp, toggleWidth) + rowHeight(privateHelp, toggleWidth) + m.md * 2.0f;
    const ImRect panel = TakeTop(area, panelHeight);
    Surface(panel);
    ImRect body = Inset(panel, 0.0f, m.md);
    const auto rowControl = [&](const char* label, const char* help, float width, float height) {
        const ImRect row = TakeTop(body, rowHeight(help, width));
        if (row.Min.y > panel.Min.y + m.md)
            RowDivider(row, m.xl);
        return ListRow(row, label, help, width, false, height);
    };
    const auto toggleRow = [&](const char* id, const char* label, const char* help, bool& value) {
        if (Toggle(id, rowControl(label, help, toggleWidth, ToggleSize().y), value)) save();
    };
    toggleRow("##instantEnabled", "Enable Instant Suite", enabledHelp, config.enabled);
    toggleRow("##instantQueue", "Automatically queue again", queueHelp, config.queue);

    int action = config.action == "freeplay" ? 1 : config.action == "menu" ? 2 : 0;
    if (Dropdown("##instantAction", rowControl("After the match", actionHelp, controlWidth, DropdownHeight()),
                 {"Stay on results", "Enter Freeplay", "Return to main menu"}, action)) {
        config.action = action == 1 ? "freeplay" : action == 2 ? "menu" : "stay";
        save();
    }
    SliderOptions delay;
    delay.min = 0.f;
    delay.max = 30.f;
    delay.step = 1.f;
    delay.displayScale = 1.f;
    delay.format = "%.0f sec";
    if (Slider("##instantDelay", rowControl("Delay", delayHelp, controlWidth, SliderHeight()), config.delay, delay))
        save();
    toggleRow("##instantCasual", "Include casual matches", casualHelp, config.casual);
    toggleRow("##instantPrivate", "Include private matches", privateHelp, config.privateMatches);
    ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea();
}

void MiscellaneousPage::DrawWheelCamber(const ImRect& content, PageContext& context) {
    const auto& m = theme::M();
    const auto& c = theme::C();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##wheelCamber", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = MiscToolColumn(content.GetWidth());
    auto config = backend::LoadNativeUnderglow();
    if (camberBodies_.empty()) camberBodies_ = backend::WheelCamberBodies(std::filesystem::u8path(context.assetsDir));
    auto save = [&](const char* okToast = nullptr) {
        std::string error;
        const bool saved = backend::SaveNativeUnderglow(config, error);
        if (!saved) PushToast(ToastTone::Error, "Wheel camber", error.c_str());
        else if (okToast) PushToast(ToastTone::Success, "Wheel camber", okToast);
    };

    const bool isStock = config.camberDegrees == 0.f && config.camberRearDegrees == 0.f &&
        config.wheelSize == 100.f && config.wheelWidth == 100.f &&
        config.wheelOffset == 0.f && config.wheelToe == 0.f;
    const int sliderRows = config.camberLinkAxles ? 5 : 6;
    const float headerH = std::round(44.f * scale);
    const float rowH = std::round(42.f * scale);
    const float panelH = m.lg * 2.f + headerH + m.sm + rowH * sliderRows;
    const ImRect panel = TakeTop(area, panelH);
    Surface(panel);
    ImRect body = Inset(panel, m.xl, m.lg);
    auto* dl = ImGui::GetWindowDrawList();

    // Compact header bar: Enable toggle, Link axles toggle, and Restore original button
    ImRect header = TakeTop(body, headerH);
    ButtonOptions resetAll;
    resetAll.size = ButtonSize::Small;
    resetAll.variant = ButtonVariant::Secondary;
    resetAll.disabled = isStock;
    const float resetAllW = ButtonWidth("Restore original", resetAll);
    const ImRect resetAllBox = RightCenter(header, ImVec2(resetAllW, ButtonHeight(ButtonSize::Small)));
    if (Button("##resetWheelCamber", resetAllBox, "Restore original", resetAll)) {
        config.camberDegrees = 0.f;
        config.camberRearDegrees = 0.f;
        config.wheelSize = 100.f;
        config.wheelWidth = 100.f;
        config.wheelOffset = 0.f;
        config.wheelToe = 0.f;
        save("Original wheels restored.");
    }
    header.Max.x = resetAllBox.Min.x - m.lg;

    const ImVec2 toggleSz = ToggleSize();
    const ImRect enableToggle = LeftCenter(header, toggleSz);
    if (Toggle("##camberEnabled", enableToggle, config.camberEnabled)) save();
    const float enableLabelW = type::Measure(type::Role::BodyStrong, "Enable").x;
    draw::TextIn(dl, type::Role::BodyStrong,
                 ImRect(enableToggle.Max.x + m.sm, header.Min.y, enableToggle.Max.x + m.sm + enableLabelW + m.xs, header.Max.y),
                 c.textPrimary, "Enable");

    const float linkStart = enableToggle.Max.x + m.sm + enableLabelW + m.xl;
    if (linkStart + toggleSz.x + 80.f * scale < header.Max.x) {
        const ImRect linkToggle(linkStart, header.GetCenter().y - toggleSz.y * 0.5f,
                                linkStart + toggleSz.x, header.GetCenter().y + toggleSz.y * 0.5f);
        if (Toggle("##camberLinkAxles", linkToggle, config.camberLinkAxles)) {
            if (config.camberLinkAxles) config.camberRearDegrees = config.camberDegrees;
            save();
        }
        draw::TextIn(dl, type::Role::Secondary,
                     ImRect(linkToggle.Max.x + m.sm, header.Min.y, header.Max.x, header.Max.y),
                     c.textSecondary, "Link axles");
    }

    SkipTop(body, m.sm);

    const float labelColW = std::round(124.f * scale);
    ButtonOptions rowResetOpt;
    rowResetOpt.size = ButtonSize::Small;
    rowResetOpt.variant = ButtonVariant::Ghost;
    const float rowResetW = std::max(std::round(66.f * scale), ButtonWidth("Restore", rowResetOpt));

    auto sliderRow = [&](const char* id, const char* resetId, const char* label,
                         float& value, float stockValue, float minV, float maxV,
                         float step, const char* fmt) {
        ImRect row = TakeTop(body, rowH);
        RowDivider(row, 0.f);
        draw::TextIn(dl, type::Role::BodyStrong,
                     ImRect(row.Min.x, row.Min.y, row.Min.x + labelColW, row.Max.y),
                     config.camberEnabled ? c.textPrimary : c.textDisabled, label);
        ButtonOptions rOpt = rowResetOpt;
        rOpt.disabled = !config.camberEnabled || std::abs(value - stockValue) < 0.001f;
        const ImRect resetBox = RightCenter(row, ImVec2(rowResetW, ButtonHeight(ButtonSize::Small)));
        if (Button(resetId, resetBox, "Restore", rOpt)) {
            value = stockValue;
            if (config.camberLinkAxles && &value == &config.camberDegrees)
                config.camberRearDegrees = stockValue;
            save();
        }
        ImRect sliderBox(row.Min.x + labelColW + m.md,
                         row.GetCenter().y - SliderHeight() * 0.5f,
                         resetBox.Min.x - m.md,
                         row.GetCenter().y + SliderHeight() * 0.5f);
        SliderOptions opts;
        opts.min = minV; opts.max = maxV; opts.step = step;
        opts.displayScale = 1.f; opts.format = fmt;
        opts.disabled = !config.camberEnabled;
        if (Slider(id, sliderBox, value, opts)) {
            if (config.camberLinkAxles && &value == &config.camberDegrees)
                config.camberRearDegrees = config.camberDegrees;
            save();
        }
    };

    sliderRow("##wheelCamberDegrees", "##resetFrontCamber",
              config.camberLinkAxles ? "Wheel camber" : "Front camber",
              config.camberDegrees, 0.f, -60.f, 60.f, 1.f, "%.0f deg");
    if (!config.camberLinkAxles) {
        sliderRow("##wheelRearCamberDegrees", "##resetRearCamber", "Rear camber",
                  config.camberRearDegrees, 0.f, -60.f, 60.f, 1.f, "%.0f deg");
    }
    sliderRow("##wheelSize", "##resetWheelSize", "Wheel size",
              config.wheelSize, 100.f, 20.f, 200.f, 1.f, "%.0f%%");
    sliderRow("##wheelWidth", "##resetWheelWidth", "Wheel width",
              config.wheelWidth, 100.f, 20.f, 250.f, 1.f, "%.0f%%");
    sliderRow("##wheelOffset", "##resetWheelOffset", "Wheel offset",
              config.wheelOffset, 0.f, -50.f, 50.f, 1.f, "%.0f");
    sliderRow("##wheelToe", "##resetWheelToe", "Front toe",
              config.wheelToe, 0.f, -45.f, 45.f, 1.f, "%.0f deg");

    SkipTop(area, m.sm);
    const char* camberLaunchNote =
        "Enable Wheel Camber before launching Rocket League to allow live adjustments across all cars.";
    const float camberNoteH = draw::TextWrappedHeight(type::Role::Caption, area.GetWidth() - m.xl * 2.f, camberLaunchNote);
    draw::TextWrapped(dl, type::Role::Caption, ImVec2(area.Min.x + m.xl, area.Min.y),
                      area.GetWidth() - m.xl * 2.f, c.textTertiary, camberLaunchNote);
    SkipTop(area, camberNoteH);

    ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea();
}

void MiscellaneousPage::DrawMatchMap(const ImRect& content, PageContext& context) {
    const auto& m = theme::M();
    const auto& c = theme::C();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##matchMapOverride", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = MiscToolColumn(content.GetWidth());
    auto* dl = ImGui::GetWindowDrawList();

    const std::string gameRoot = context.services.game ? context.services.game->Status().installPath : std::string{};
    if (matchMaps_.empty() || matchMapScannedRoot_ != gameRoot) {
        matchMapScannedRoot_ = gameRoot;
        matchMaps_ = backend::DiscoverMatchMaps(std::filesystem::u8path(gameRoot));
    }

    auto config = backend::LoadMatchMap();
    auto save = [&](const char* okToast = nullptr) {
        std::string error;
        if (!backend::SaveMatchMap(config, error))
            PushToast(ToastTone::Error, "Match Map", error.c_str());
        else if (okToast)
            PushToast(ToastTone::Success, "Match Map", okToast);
    };

    // Status & controls card (matches Lobby card geometry)
    const float headerH = m.lg * 2.f + std::round(34.f * scale);
    const ImRect statusCard = TakeTop(area, headerH);
    Surface(statusCard);
    ImRect sBody = Inset(statusCard, m.xl, m.lg);

    ImRect topRow = TakeTop(sBody, std::round(34.f * scale));
    ButtonOptions restoreOpt;
    restoreOpt.size = ButtonSize::Small;
    restoreOpt.variant = ButtonVariant::Secondary;
    restoreOpt.disabled = !config.enabled && !backend::MatchMapSessionActive();
    const float restoreW = ButtonWidth("Restore original", restoreOpt);
    const ImRect restoreBox = RightCenter(topRow, ImVec2(restoreW, ButtonHeight(ButtonSize::Small)));
    if (Button("##restoreMatchMap", restoreBox, "Restore original", restoreOpt)) {
        config.enabled = false;
        save();
        const bool running = context.services.game && context.services.game->Status().running;
        if (!running && backend::MatchMapSessionActive()) {
            const auto res = backend::RestoreMatchMap(std::filesystem::u8path(context.assetsDir),
                                                      std::filesystem::u8path(gameRoot));
            PushToast(res.first ? ToastTone::Success : ToastTone::Error, "Match Map",
                      res.first ? "Original match maps restored." : res.second.c_str());
        } else {
            PushToast(ToastTone::Success, "Match Map",
                      running ? "Match map override disabled. Original maps restore when Rocket League closes."
                              : "Match map override disabled.");
        }
    }
    topRow.Max.x = restoreBox.Min.x - m.lg;

    const ImRect toggleBox = LeftCenter(topRow, ToggleSize());
    if (Toggle("##matchMapEnabled", toggleBox, config.enabled)) {
        save(config.enabled ? "Match map override enabled for your next RocketSwap launch."
                            : "Match map override disabled.");
    }
    const std::string statusText = config.enabled
        ? ("Active map: " + backend::MatchMapLabel(config.donor))
        : "Game default (rotation)";
    draw::TextIn(dl, type::Role::BodyStrong,
                 ImRect(toggleBox.Max.x + m.md, topRow.Min.y, topRow.Max.x, topRow.Max.y),
                 config.enabled ? c.textPrimary : c.textSecondary, statusText.c_str());

    SkipTop(area, m.md);
    SearchFieldOptions searchOpt;
    searchOpt.placeholder = "Search arenas...";
    SearchField("##matchMapSearch", TakeTop(area, SearchFieldHeight()), matchMapSearch_, searchOpt);
    SkipTop(area, m.md);

    auto lowerStr = [](std::string v) {
        for (auto& ch : v) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return v;
    };
    const std::string needle = lowerStr(matchMapSearch_);
    std::vector<const backend::MatchMapOption*> filtered;
    for (const auto& item : matchMaps_) {
        if (!needle.empty() && lowerStr(item.label).find(needle) == std::string::npos &&
            lowerStr(item.file).find(needle) == std::string::npos)
            continue;
        filtered.push_back(&item);
    }

    const int columns = MapGridColumns(area.GetWidth(), scale);
    const float cellW = (area.GetWidth() - m.sm * (columns - 1)) / columns;
    const float cellH = std::round(cellW * 0.5f);
    for (int i = 0; i < static_cast<int>(filtered.size()); ++i) {
        const auto& arena = *filtered[i];
        const int col = i % columns;
        const int row = i / columns;
        const ImRect box(area.Min.x + (cellW + m.sm) * col,
                         area.Min.y + (cellH + m.sm) * row,
                         area.Min.x + (cellW + m.sm) * col + cellW,
                         area.Min.y + (cellH + m.sm) * row + cellH);
        const bool selected = config.enabled && lowerStr(config.donor) == lowerStr(arena.file);
        const std::string btnId = "##matchMap_" + arena.file;
        if (MapPreviewCard(btnId.c_str(), box, context.Image(MapPreviewPath(arena.file)), arena.label.c_str(), selected)) {
            config.enabled = true;
            config.donor = arena.file;
            const std::string msg = "Selected " + arena.label + ". Applies on your next RocketSwap launch.";
            save(msg.c_str());
        }
    }
    const int totalRows = (static_cast<int>(filtered.size()) + columns - 1) / columns;
    SkipTop(area, totalRows * (cellH + m.sm));
    ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea();
}

void MiscellaneousPage::DrawMapMerge(const ImRect& content, PageContext& context) {
    const auto& m = theme::M();
    const auto& c = theme::C();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##mapMerge", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = MiscToolColumn(content.GetWidth());
    auto* dl = ImGui::GetWindowDrawList();

    const std::string gameRoot = context.services.game ? context.services.game->Status().installPath : std::string{};
    if (matchMaps_.empty() || matchMapScannedRoot_ != gameRoot) {
        matchMapScannedRoot_ = gameRoot;
        matchMaps_ = backend::DiscoverMatchMaps(std::filesystem::u8path(gameRoot));
    }

    auto config = backend::LoadMapMerge();
    auto save = [&](const char* okToast = nullptr) {
        std::string error;
        if (!backend::SaveMapMerge(config, error))
            PushToast(ToastTone::Error, "Map Merge", error.c_str());
        else if (okToast)
            PushToast(ToastTone::Success, "Map Merge", okToast);
    };

    // Status & controls card (same geometry as Match Map).
    const float headerH = m.lg * 2.f + std::round(34.f * scale);
    const ImRect statusCard = TakeTop(area, headerH);
    Surface(statusCard);
    ImRect sBody = Inset(statusCard, m.xl, m.lg);
    ImRect topRow = TakeTop(sBody, std::round(34.f * scale));
    ButtonOptions restoreOpt;
    restoreOpt.size = ButtonSize::Small;
    restoreOpt.variant = ButtonVariant::Secondary;
    restoreOpt.disabled = !config.enabled && !backend::MatchMapSessionActive();
    const float restoreW = ButtonWidth("Restore original", restoreOpt);
    const ImRect restoreBox = RightCenter(topRow, ImVec2(restoreW, ButtonHeight(ButtonSize::Small)));
    if (Button("##restoreMapMerge", restoreBox, "Restore original", restoreOpt)) {
        config.enabled = false;
        save();
        const bool running = context.services.game && context.services.game->Status().running;
        if (!running && backend::MatchMapSessionActive()) {
            const auto res = backend::RestoreMatchMap(std::filesystem::u8path(context.assetsDir),
                                                      std::filesystem::u8path(gameRoot));
            PushToast(res.first ? ToastTone::Success : ToastTone::Error, "Map Merge",
                      res.first ? "Original arenas restored." : res.second.c_str());
        } else {
            PushToast(ToastTone::Success, "Map Merge",
                      running ? "Map Merge disabled. Original arenas restore when Rocket League closes."
                              : "Map Merge disabled.");
        }
    }
    topRow.Max.x = restoreBox.Min.x - m.lg;

    const ImRect toggleBox = LeftCenter(topRow, ToggleSize());
    if (Toggle("##mapMergeEnabled", toggleBox, config.enabled)) {
        save(config.enabled ? "Map Merge enabled for your next RocketSwap launch. Match Map was turned off."
                            : "Map Merge disabled.");
    }
    const std::string statusText = config.enabled
        ? (backend::MatchMapLabel(config.field) + " field in " + backend::MatchMapLabel(config.background))
        : "Off";
    draw::TextIn(dl, type::Role::BodyStrong,
                 ImRect(toggleBox.Max.x + m.md, topRow.Min.y, topRow.Max.x, topRow.Max.y),
                 config.enabled ? c.textPrimary : c.textSecondary, statusText.c_str());

    // Field and surroundings pickers.
    SkipTop(area, m.md);
    std::vector<std::string> labels;
    labels.reserve(matchMaps_.size());
    for (const auto& arena : matchMaps_) labels.push_back(arena.label);
    auto lowerStr = [](std::string v) {
        for (auto& ch : v) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return v;
    };
    auto indexOf = [&](const std::string& file) {
        const std::string want = lowerStr(file);
        for (int i = 0; i < static_cast<int>(matchMaps_.size()); ++i) {
            if (lowerStr(matchMaps_[i].file) == want) return i;
        }
        return 0;
    };

    const float labelH = type::LineHeight(type::Role::Label);
    const char* note =
        "The field, goals, boost pads and walls come from the field arena. The stands, sky, "
        "lighting and everything outside come from the surroundings arena. Every standard Soccar "
        "arena, online matches included, loads the merged map. Changes apply on your next RocketSwap launch.";
    const float pickerW = area.GetWidth() - m.xl * 2.f;
    const float noteH = draw::TextWrappedHeight(type::Role::Caption, pickerW, note);
    // A picture of each chosen arena under its picker, same 2:1 shape as the Match Map cards.
    const float previewH = matchMaps_.empty() ? 0.f : std::round((pickerW - m.md) * 0.5f * 0.5f);
    const float panelH = m.lg * 2.f + labelH + m.xs + DropdownHeight() + (previewH > 0.f ? m.sm + previewH : 0.f) +
                         m.lg + noteH;
    ImRect panel = TakeTop(area, panelH);
    Surface(panel);
    ImRect body = Inset(panel, m.xl, m.lg);

    ImRect labelRow = TakeTop(body, labelH);
    const float columnW = std::round((labelRow.GetWidth() - m.md) * 0.5f);
    ImRect fieldLabel = TakeLeft(labelRow, columnW);
    labelRow.Min.x += m.md;
    draw::TextIn(dl, type::Role::Label, fieldLabel, c.textSecondary, "Field from", draw::Align::Left);
    draw::TextIn(dl, type::Role::Label, labelRow, c.textSecondary, "Surroundings from", draw::Align::Left);
    SkipTop(body, m.xs);
    ImRect pickRow = TakeTop(body, DropdownHeight());
    ImRect fieldPick = TakeLeft(pickRow, columnW);
    pickRow.Min.x += m.md;
    if (!matchMaps_.empty()) {
        int fieldIndex = indexOf(config.field);
        if (Dropdown("##mapMergeField", fieldPick, labels, fieldIndex)) {
            config.field = matchMaps_[fieldIndex].file;
            const std::string msg = "Field: " + matchMaps_[fieldIndex].label + ".";
            save(msg.c_str());
        }
        int backgroundIndex = indexOf(config.background);
        if (Dropdown("##mapMergeBackground", pickRow, labels, backgroundIndex)) {
            config.background = matchMaps_[backgroundIndex].file;
            const std::string msg = "Surroundings: " + matchMaps_[backgroundIndex].label + ".";
            save(msg.c_str());
        }
        SkipTop(body, m.sm);
        ImRect previewRow = TakeTop(body, previewH);
        const ImRect fieldPreview = TakeLeft(previewRow, columnW);
        previewRow.Min.x += m.md;
        const auto& field = matchMaps_[fieldIndex];
        const auto& background = matchMaps_[backgroundIndex];
        MapPreviewCard("##mapMergeFieldPreview", fieldPreview, context.Image(MapPreviewPath(field.file)),
                       field.label.c_str(), false, false);
        MapPreviewCard("##mapMergeBackgroundPreview", previewRow, context.Image(MapPreviewPath(background.file)),
                       background.label.c_str(), false, false);
    }
    SkipTop(body, m.lg);
    draw::TextWrapped(dl, type::Role::Caption, body.Min, pickerW, c.textTertiary, note);

    ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea();
}

void MiscellaneousPage::DrawLobby(const ImRect& content, PageContext& context) {
    const float scale = theme::Active().scale();
    auto* svc = context.services.titles;
    if (!svc) return;
    const auto& m = theme::M(); const auto& c = theme::C();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##lobbyArena", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = MiscToolColumn(content.GetWidth());
    auto* dl = ImGui::GetWindowDrawList();
    auto config = svc->MainMenuBackground();
    const auto lobbySeason = app::HolidayEvent::LobbySeason();
    const BrandingText* branding = lobbySeason ? &TextFor(*lobbySeason) : nullptr;

    // Compact status card matching Match Map pixel-for-pixel
    const std::string lockNote = branding
        ? std::string("Lobby selection is locked while ") + branding->name + " (Intro + Lobby) is active. "
          "Switch to Intro only or Off to choose another arena."
        : std::string();
    const float lockNoteH = branding
        ? (m.sm + draw::TextWrappedHeight(type::Role::Caption, area.GetWidth() - m.xl * 2.f, lockNote.c_str()))
        : 0.f;
    const float statusH = m.lg * 2.f + std::round(34.f * scale) + lockNoteH;
    const ImRect current = TakeTop(area, statusH);
    Surface(current);
    ImRect sBody = Inset(current, m.xl, m.lg);
    ImRect topRow = TakeTop(sBody, std::round(34.f * scale));
    if (branding) {
        ButtonOptions unlock;
        unlock.size = ButtonSize::Small;
        unlock.variant = ButtonVariant::Secondary;
        const ImRect action = RightCenter(topRow, ImVec2(ButtonWidth("Switch to Intro only", unlock), ButtonHeight(ButtonSize::Small)));
        if (Button("##unlockSeasonalLobby", action, "Switch to Intro only", unlock)) {
            ApplyBrandingChoice(*lobbySeason, app::BrandingMode::IntroOnly, context);
            PushToast(ToastTone::Success, "Lobby unlocked",
                      std::string(branding->name) + " stays on; you can now choose any lobby arena below.");
        }
        topRow.Max.x = action.Min.x - m.lg;
        const std::string selected = std::string("Selected arena: ") + BrandingArena(*lobbySeason) + " (" + branding->name + ")";
        draw::TextIn(dl, type::Role::BodyStrong, topRow, c.textPrimary, selected.c_str());
        SkipTop(sBody, m.sm);
        draw::TextWrapped(dl, type::Role::Caption, sBody.Min, sBody.GetWidth(),
                          c.textSecondary, lockNote.c_str());
    } else {
        ButtonOptions reset;
        reset.size = ButtonSize::Small;
        reset.variant = ButtonVariant::Secondary;
        reset.disabled = !config.enabled;
        const ImRect action = RightCenter(topRow, ImVec2(ButtonWidth("Use game default", reset), ButtonHeight(ButtonSize::Small)));
        if (Button("##restoreLobby", action, "Use game default", reset)) {
            config.enabled = false; config.extra = false;
            const bool saved = svc->SetMainMenuBackground(config);
            PushToast(saved ? ToastTone::Success : ToastTone::Error, "Lobby",
                      saved ? "Game default saved. Connected lobbies update within a few seconds." : svc->LastError().c_str());
        }
        topRow.Max.x = action.Min.x - m.lg;

        const char* label = "Game default";
        for (const auto& arena : backend::LobbyBackgrounds)
            if (config.enabled && config.id == arena.id) label = arena.label;
        const std::string statusLine = std::string("Selected arena: ") + label;
        draw::TextIn(dl, type::Role::BodyStrong, topRow, config.enabled ? c.textPrimary : c.textSecondary, statusLine.c_str());
    }

    SkipTop(area, m.md);
    SearchFieldOptions searchOpt;
    searchOpt.placeholder = "Search lobby arenas...";
    SearchField("##lobbySearch", TakeTop(area, SearchFieldHeight()), lobbySearch_, searchOpt);
    SkipTop(area, m.md);

    auto lowerStr = [](std::string v) {
        for (auto& ch : v) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return v;
    };
    const std::string needle = lowerStr(lobbySearch_);
    std::vector<const backend::LobbyBackground*> filtered;
    for (const auto& arena : backend::LobbyBackgrounds) {
        if (!needle.empty() && lowerStr(arena.label).find(needle) == std::string::npos &&
            lowerStr(arena.id).find(needle) == std::string::npos)
            continue;
        filtered.push_back(&arena);
    }

    const int columns = MapGridColumns(area.GetWidth(), scale);
    const float cellW = (area.GetWidth() - m.sm * (columns - 1)) / columns;
    const float cellH = std::round(cellW * 0.5f);
    for (int i = 0; i < static_cast<int>(filtered.size()); ++i) {
        const auto& arena = *filtered[i];
        const int col = i % columns;
        const int row = i / columns;
        const ImRect box(area.Min.x + (cellW + m.sm) * col,
                         area.Min.y + (cellH + m.sm) * row,
                         area.Min.x + (cellW + m.sm) * col + cellW,
                         area.Min.y + (cellH + m.sm) * row + cellH);
        const char* preview = LobbyPreviewMap(arena.id);
        const platform::Texture tex = preview ? context.Image(MapPreviewPath(preview)) : platform::Texture{};
        const std::string cardId = std::string("##lobby_") + arena.id;
        const bool isSelected = branding
            ? (std::string_view(arena.id) == branding->arenaId)
            : (config.enabled && config.id == arena.id);
        if (MapPreviewCard(cardId.c_str(), box, tex, arena.label, isSelected, !branding) && !branding) {
            config.enabled = true; config.extra = false; config.id = arena.id;
            const bool saved = svc->SetMainMenuBackground(config);
            PushToast(saved ? ToastTone::Success : ToastTone::Error, "Lobby",
                      saved ? "Arena saved. Connected lobbies update within a few seconds." : svc->LastError().c_str());
        }
        if (branding && !isSelected) {
            dl->AddRectFilled(box.Min, box.Max, IM_COL32(8, 11, 18, 130), m.radiusMd);
        }
    }
    const int totalRows = (static_cast<int>(filtered.size()) + columns - 1) / columns;
    SkipTop(area, totalRows * (cellH + m.sm));
    ReserveTo(area.Min.y + PageBottomPadding());
    EndScrollArea();
}



void InputOverlayPage::Draw(const ImRect& content, PageContext& context) {
    const theme::Metrics& m = theme::M();
    ImRect area = PageContentRect(content, m.pageWideMaxWidth);
    const float width = area.GetWidth();
    PageHeader(TakeTop(area, PageHeaderHeight(app::PageDescription(app::PageId::InputOverlay), width)),
               "Input Overlay", app::PageDescription(app::PageId::InputOverlay));
    SkipTop(area, m.xl);
    area.Max.y = content.Max.y - m.pagePadY;
    DrawInputOverlay(area, context);
}

void InputOverlayPage::DrawEmbedded(const ImRect& content, PageContext& context) {
    DrawInputOverlay(content, context);
}

void MiscellaneousPage::DrawExtendedCamera(const ImRect& content, PageContext& context) {
    auto* svc = context.services.titles; if (!svc) return;
    auto config = svc->ExtendedCamera();
    const auto& m = theme::M(); const auto& c = theme::C();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##extendedCamera", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = MiscToolColumn(content.GetWidth());
    auto* dl = ImGui::GetWindowDrawList();

    const float headerH = std::round(44.f * scale);
    const float rowH = std::round(36.f * scale);
    const float panelH = m.lg * 2.f + headerH + m.md + rowH * 7.f;
    const ImRect panel = TakeTop(area, panelH);
    Surface(panel);
    ImRect body = Inset(panel, m.xl, m.lg);

    ImRect header = TakeTop(body, headerH);
    bool enabled = config.enabled;
    const ImRect toggleBox = LeftCenter(header, ToggleSize());
    if (Toggle("##extendedCameraEnabled", toggleBox, enabled)) {
        config.enabled = enabled;
        svc->SetExtendedCamera(config);
    }
    draw::TextIn(dl, type::Role::BodyStrong,
                 ImRect(toggleBox.Max.x + m.sm, header.Min.y, header.Max.x, header.Max.y),
                 c.textPrimary, "Enable extended camera ranges");

    SkipTop(body, m.sm);
    const std::array<std::pair<const char*, const char*>, 7> ranges{{
        {"Field of view", "60 - 624"}, {"Distance", "100 - 1000"},
        {"Height", "40 - 1000"}, {"Angle", "-180 to 360"},
        {"Stiffness", "0 - 500"}, {"Swivel speed", "0.1 - 100"},
        {"Transition speed", "0.1 - 100"}
    }};
    for (const auto& range : ranges) {
        const auto row = TakeTop(body, rowH);
        RowDivider(row, 0.f);
        KeyValue(row, range.first, range.second, std::min(220.f * scale, body.GetWidth() * 0.55f));
    }
    ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea();
}

void MiscellaneousPage::DrawArenaThemes(const ImRect& content, PageContext& context) {
    if (arenaColorTask_.valid() && arenaColorTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const auto result = arenaColorTask_.get();
        if (result.first) arenaColorsLoaded_ = false;
        PushToast(result.first ? ToastTone::Success : ToastTone::Error, "Arena colors", result.second.c_str());
    }
    auto* svc = context.services.titles; if (!svc) return;
    if (!backend::arenaColorsBusy.load()) arenaDisplayConfig_ = svc->ArenaTheme();
    auto config = arenaDisplayConfig_; const auto& m = theme::M(); const auto& c = theme::C();
    if (!arenaColorsLoaded_) { arenaBlueHex_ = config.blueColor; arenaOrangeHex_ = config.orangeColor; arenaColorsLoaded_ = true; }
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##arenaThemes", content.GetSize())) { EndScrollArea(); return; }
    const float scale = theme::Active().scale();
    ImRect area = MiscToolColumn(content.GetWidth());
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const bool twoColumns = area.GetWidth() >= 540.0f * scale;
    const float headerH = std::round(44.0f * scale);
    const float teamHeaderH = std::round(24.0f * scale);
    const float pickerH = std::round(126.0f * scale);
    const float swatchH = std::round(22.0f * scale);
    const float hexRowH = SearchFieldHeight();
    const float teamBoxH = m.md * 2.0f + teamHeaderH + m.sm + pickerH + m.sm + swatchH + m.sm + hexRowH;
    const float colorsHeight = twoColumns ? teamBoxH : teamBoxH * 2.0f + m.md;
    const float panelHeight = m.lg * 2.0f + headerH + m.md + colorsHeight;

    ImRect panel = TakeTop(area, panelHeight);
    Surface(panel);
    ImRect body = Inset(panel, m.xl, m.lg);

    // Unified top action bar: title + live team chips on left, Restore stock + Apply colors on right
    ImRect header = TakeTop(body, headerH);
    ButtonOptions applyOpt; applyOpt.size = ButtonSize::Small; applyOpt.variant = ButtonVariant::Primary;
    ButtonOptions restoreOpt; restoreOpt.size = ButtonSize::Small; restoreOpt.variant = ButtonVariant::Secondary;
    const float applyW = ButtonWidth("Apply colors", applyOpt);
    const float restoreW = ButtonWidth("Restore stock", restoreOpt);
    const float btnH = ButtonHeight(ButtonSize::Small);
    const ImRect applyBox = RightCenter(header, ImVec2(applyW, btnH));
    const ImRect restoreBox(applyBox.Min.x - m.xs - restoreW, applyBox.Min.y,
                            applyBox.Min.x - m.xs, applyBox.Max.y);
    if (Button("##applyArenaColors", applyBox, "Apply colors", applyOpt))
        StartArenaColors(context, false);
    if (Button("##restoreArenaColors", restoreBox, "Restore stock", restoreOpt))
        StartArenaColors(context, true);
    header.Max.x = restoreBox.Min.x - m.lg;

    float bPrev[3]{0.2f, 0.5f, 1.0f}, oPrev[3]{1.0f, 0.5f, 0.1f};
    ParseArenaHex(arenaBlueHex_, bPrev);
    ParseArenaHex(arenaOrangeHex_, oPrev);
    const float dotSz = std::round(14.0f * scale);
    const ImRect dotB = LeftCenter(header, ImVec2(dotSz, dotSz));
    const ImRect dotO(dotB.Max.x + m.xs, dotB.Min.y, dotB.Max.x + m.xs + dotSz, dotB.Max.y);
    draw::Rect(dl, dotB, ImGui::ColorConvertFloat4ToU32(ImVec4(bPrev[0], bPrev[1], bPrev[2], 1.f)), dotSz * 0.5f);
    draw::RectOutline(dl, dotB, c.borderStrong, dotSz * 0.5f);
    draw::Rect(dl, dotO, ImGui::ColorConvertFloat4ToU32(ImVec4(oPrev[0], oPrev[1], oPrev[2], 1.f)), dotSz * 0.5f);
    draw::RectOutline(dl, dotO, c.borderStrong, dotSz * 0.5f);
    draw::TextIn(dl, type::Role::BodyStrong,
                 ImRect(dotO.Max.x + m.sm, header.Min.y, header.Max.x, header.Max.y),
                 c.textPrimary, "Team palette");

    SkipTop(body, m.sm);
    RowDivider(body, 0.f);
    SkipTop(body, m.sm);

    static constexpr unsigned int kBlueSwatches[8] = {
        0xFFFFFF, 0x00E5FF, 0x38BDF8, 0x2563EB, 0x6366F1, 0x8B5CF6, 0x22C55E, 0x1E293B
    };
    static constexpr unsigned int kOrangeSwatches[8] = {
        0xFFFFFF, 0xFACC15, 0xF97316, 0xEF4444, 0xEC4899, 0xD946EF, 0xA855F7, 0x1E293B
    };

    auto colorPicker = [&](const ImRect& bounds, const char* id, const char* label,
                           std::string& hex, bool blueTeam) {
        Surface(bounds, SurfaceLevel::Inset, m.radiusMd);
        ImRect picker = Inset(bounds, m.md, m.md);
        float value[3]{1.0f, 1.0f, 1.0f};
        ParseArenaHex(hex, value);

        ImRect tHead = TakeTop(picker, teamHeaderH);
        const float chip = std::round(16.0f * scale);
        const ImRect chipBox = RightCenter(tHead, ImVec2(chip, chip));
        draw::Rect(dl, chipBox,
                   ImGui::ColorConvertFloat4ToU32(ImVec4(value[0], value[1], value[2], 1.0f)),
                   std::round(4.0f * scale));
        draw::RectOutline(dl, chipBox, c.borderStrong, std::round(4.0f * scale));
        draw::TextIn(dl, type::Role::BodyStrong,
                     ImRect(tHead.Min.x, tHead.Min.y, chipBox.Min.x - m.sm, tHead.Max.y),
                     c.textPrimary, label, draw::Align::Left);

        SkipTop(picker, m.sm);
        bool apply = false;
        if (ColorWheel(id, TakeTop(picker, pickerH), value)) {
            hex = ArenaHexFromColor(value);
            apply = true;
        }
        SkipTop(picker, m.sm);
        if (ColorSwatches((std::string(id) + "Sw").c_str(), TakeTop(picker, swatchH), value,
                          blueTeam ? kBlueSwatches : kOrangeSwatches, 8)) {
            hex = ArenaHexFromColor(value);
            apply = true;
        }
        SkipTop(picker, m.sm);

        TextFieldOptions hexOptions; hexOptions.placeholder = "RRGGBB"; hexOptions.maxLength = 6;
        std::string edited = hex; if (!edited.empty() && edited.front() == '#') edited.erase(0, 1);
        ImRect hexRow = TakeTop(picker, hexRowH);
        const float labelWidth = std::round(36.0f * scale);
        draw::TextIn(dl, type::Role::Caption,
                     ImRect(hexRow.Min, ImVec2(hexRow.Min.x + labelWidth, hexRow.Max.y)),
                     c.textSecondary, "HEX", draw::Align::Left);
        if (TextField((std::string(id) + "Hex").c_str(),
                      ImRect(hexRow.Min.x + labelWidth, hexRow.Min.y, hexRow.Max.x, hexRow.Max.y),
                      edited, hexOptions)) {
            float parsed[3]{};
            if (ParseArenaHex("#" + edited, parsed)) { hex = ArenaHexFromColor(parsed); apply = true; }
            else { hex = "#" + edited; }
        }
        if (apply) {
            if (blueTeam) config.blueColor = hex; else config.orangeColor = hex;
        }
    };

    ImRect colors = TakeTop(body, colorsHeight);
    ImRect left, right;
    if (twoColumns) {
        const float half = (colors.GetWidth() - m.md) * 0.5f;
        left = ImRect(colors.Min, ImVec2(colors.Min.x + half, colors.Max.y));
        right = ImRect(ImVec2(left.Max.x + m.md, colors.Min.y), colors.Max);
    } else {
        left = ImRect(colors.Min, ImVec2(colors.Max.x, colors.Min.y + teamBoxH));
        right = ImRect(ImVec2(colors.Min.x, left.Max.y + m.md), colors.Max);
    }
    colorPicker(left, "##arenaBlueWheel", "Blue team", arenaBlueHex_, true);
    colorPicker(right, "##arenaOrangeWheel", "Orange team", arenaOrangeHex_, false);

    ReserveTo(area.Min.y + PageBottomPadding());
    EndScrollArea();
}

void MiscellaneousPage::DrawInputOverlay(const ImRect& content, PageContext& context) {
    auto* svc = context.services.inputOverlay;
    const auto& m = theme::M(); const auto& c = theme::C();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##inputOverlay", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = PageColumn(content.GetWidth(), std::round(900.0f * scale));
    ImRect panel = TakeTop(area, std::round(590.0f * scale)); Surface(panel);
    ImRect body = Inset(panel, m.x3l, m.xxl); ImDrawList* dl = ImGui::GetWindowDrawList();
    draw::TextIn(dl, type::Role::SectionTitle,
                 TakeTop(body, type::LineHeight(type::Role::SectionTitle)), c.textPrimary,
                 "Overlay designer", draw::Align::Left);
    SkipTop(body, m.xs);
    draw::TextIn(dl, type::Role::Secondary,
                 TakeTop(body, type::LineHeight(type::Role::Secondary)), c.textSecondary,
                 "Choose the input style, appearance and position used over Rocket League.",
                 draw::Align::Left);
    SkipTop(body, m.xl);

    backend::InputOverlayConfig config = svc ? svc->Config(overlayMode_) : backend::InputOverlayConfig{};

    ImRect modeRow = TakeTop(body, std::round(56.0f * scale));
    draw::TextIn(dl, type::Role::BodyStrong, modeRow, c.textPrimary, "Input style", draw::Align::Left);
    static const std::vector<std::string> modes = {
        "Xbox controller", "PlayStation 4", "PlayStation 5", "Keyboard + Mouse"};
    const float dropdownWidth = std::round(240.0f * scale);
    ImRect dropdown(modeRow.Max.x - dropdownWidth, modeRow.GetCenter().y - DropdownHeight() * 0.5f,
                    modeRow.Max.x, modeRow.GetCenter().y + DropdownHeight() * 0.5f);
    // Live-switch the running overlay when the type changes.
    if (Dropdown("##overlayMode", dropdown, modes, overlayMode_) && svc && svc->IsRunning()) svc->Start(overlayMode_);
    SkipTop(body, m.md);

    static const std::vector<std::string> xboxColors = {"Black", "White", "White + red"};
    static const std::vector<std::string> ps4Colors = {"Black", "White", "White + red", "Red", "Blue"};
    static const std::vector<std::string> ps5Colors = {"White", "White + red", "Black"};
    static const std::vector<std::string> kbmColors = {"White", "Teal", "Red", "Green", "Purple"};
    const std::vector<std::string>& colors = overlayMode_ == 1 ? ps4Colors : overlayMode_ == 2 ? ps5Colors : overlayMode_ == 3 ? kbmColors : xboxColors;
    auto displayColor = [](const std::string& value) {
        if (value == "whitered") return std::string("White + red");
        std::string label = value; if (!label.empty()) label[0] = static_cast<char>(std::toupper(label[0])); return label;
    };
    int colorIndex = 0; const std::string currentColor = displayColor(config.color);
    for (size_t i = 0; i < colors.size(); ++i) if (colors[i] == currentColor) colorIndex = static_cast<int>(i);
    ImRect row = TakeTop(body, std::round(52.0f * scale));
    ImRect colorDrop(row.Max.x - dropdownWidth, row.GetCenter().y - DropdownHeight() * 0.5f,
                     row.Max.x, row.GetCenter().y + DropdownHeight() * 0.5f);
    draw::TextIn(dl, type::Role::BodyStrong, row, c.textPrimary,
                 overlayMode_ == 3 ? "Pressed-key color" : "Controller color", draw::Align::Left);
    if (Dropdown("##inputColor", colorDrop, colors, colorIndex) && svc) {
        std::string value = colors[static_cast<size_t>(colorIndex)];
        std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        value.erase(std::remove(value.begin(), value.end(), ' '), value.end()); value.erase(std::remove(value.begin(), value.end(), '+'), value.end());
        config.color = value; svc->SetConfig(overlayMode_, config);
    }
    SkipTop(body, m.md);

    SliderOptions opacity; opacity.min = 0.3f; opacity.max = 1.0f; opacity.step = 0.05f;
    opacity.format = "%.0f%%"; opacity.displayScale = 100.0f;
    row = TakeTop(body, std::round(52.0f * scale));
    if (Slider("##inputOpacity", ListRow(row, "Opacity", "Transparency of the complete overlay.",
               std::round(260.0f * scale)), config.opacity, opacity) && svc) svc->SetConfig(overlayMode_, config);
    SkipTop(body, m.md);
    SliderOptions size; size.min = 0.5f; size.max = 2.0f; size.step = 0.05f;
    size.format = "%.0f%%"; size.displayScale = 100.0f;
    row = TakeTop(body, std::round(52.0f * scale));
    if (Slider("##inputSize", ListRow(row, "Overlay size", "Scale the controller or keyboard display.",
               std::round(260.0f * scale)), config.scale, size) && svc) svc->SetConfig(overlayMode_, config);
    SkipTop(body, m.md);

    static const std::vector<std::string> positions = {"Top left", "Top center", "Top right", "Center left", "Center", "Center right", "Bottom left", "Bottom center", "Bottom right"};
    const float xs[] = {0, .5f, 1, 0, .5f, 1, 0, .5f, 1}; const float ys[] = {0, 0, 0, .5f, .5f, .5f, 1, 1, 1};
    int positionIndex = 0; float best = 99.0f;
    for (int i = 0; i < 9; ++i) { const float d = std::abs(config.posX-xs[i])+std::abs(config.posY-ys[i]); if(d<best){best=d;positionIndex=i;} }
    row = TakeTop(body, std::round(52.0f * scale));
    ImRect positionDrop(row.Max.x - dropdownWidth, row.GetCenter().y - DropdownHeight() * .5f,
                        row.Max.x, row.GetCenter().y + DropdownHeight() * .5f);
    draw::TextIn(dl, type::Role::BodyStrong, row, c.textPrimary, "Screen position", draw::Align::Left);
    if (Dropdown("##inputPosition", positionDrop, positions, positionIndex) && svc) {
        config.posX = xs[positionIndex]; config.posY = ys[positionIndex]; svc->SetConfig(overlayMode_, config);
    }
    SkipTop(body, m.md);

    row = TakeTop(body, std::round(52.0f * scale));
    if (Toggle("##inputOnlyOverGame", ListRow(row, "Only over Rocket League",
               "Hide the input display whenever the game is not the active window.",
               ToggleSize().x), config.onlyOverGame) && svc)
        svc->SetConfig(overlayMode_, config);
    SkipTop(body, m.md);

    bool running = svc && svc->IsRunning();
    row = TakeTop(body, std::round(52.0f * scale));
    if (Toggle("##overlayShow", ListRow(row, "Show overlay",
               "Appears only while Rocket League is running. Press Esc on the overlay to close it.",
               ToggleSize().x), running) && svc) {
        if (running) svc->Start(overlayMode_); else svc->Stop();
    }
    ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea();
}

void MiscellaneousPage::DrawPerformance(const ImRect& content, PageContext&) {
    auto& overlay = app::GameFpsOverlay::Instance();
    const auto& m = theme::M(); const auto& c = theme::C();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##performanceCounter", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = MiscToolColumn(content.GetWidth());
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float headerH = std::round(44.0f * scale);
    const float rowH = std::round(44.0f * scale);
    const float panelH = m.lg * 2.0f + headerH + m.sm + rowH * 4.0f;
    ImRect panel = TakeTop(area, panelH);
    Surface(panel);
    ImRect body = Inset(panel, m.xl, m.lg);

    ImRect header = TakeTop(body, headerH);
    bool enabled = overlay.enabled();
    const ImRect toggleBox = LeftCenter(header, ToggleSize());
    if (Toggle("##fpsCounterEnabled", toggleBox, enabled)) overlay.SetEnabled(enabled);
    draw::TextIn(dl, type::Role::BodyStrong,
                 ImRect(toggleBox.Max.x + m.sm, header.Min.y, header.Max.x, header.Max.y),
                 c.textPrimary, "Show in game");
    SkipTop(body, m.sm);

    bool fps = overlay.showFps();
    ImRect row = TakeTop(body, rowH);
    RowDivider(row, 0.f);
    draw::TextIn(dl, type::Role::BodyStrong, row, c.textPrimary, "Frames per second");
    if (Toggle("##showFps", RightCenter(row, ToggleSize()), fps)) overlay.SetShowFps(fps);

    bool frameTime = overlay.showFrameTime();
    row = TakeTop(body, rowH);
    RowDivider(row, 0.f);
    draw::TextIn(dl, type::Role::BodyStrong, row, c.textPrimary, "Frame time (ms)");
    if (Toggle("##showFrameTime", RightCenter(row, ToggleSize()), frameTime)) overlay.SetShowFrameTime(frameTime);

    float counterSize = overlay.size();
    SliderOptions sizeOptions;
    sizeOptions.min = 0.5f; sizeOptions.max = 3.0f; sizeOptions.step = 0.05f;
    sizeOptions.format = "%.0f%%"; sizeOptions.displayScale = 100.0f;
    row = TakeTop(body, rowH);
    RowDivider(row, 0.f);
    const float ctrlW = std::min(240.0f * scale, row.GetWidth() * 0.5f);
    draw::TextIn(dl, type::Role::BodyStrong,
                 ImRect(row.Min.x, row.Min.y, row.Max.x - ctrlW - m.md, row.Max.y),
                 c.textPrimary, "Counter size");
    if (Slider("##fpsCounterSize", RightCenter(row, ImVec2(ctrlW, SliderHeight())), counterSize, sizeOptions))
        overlay.SetSize(counterSize);

    row = TakeTop(body, rowH);
    RowDivider(row, 0.f);
    draw::TextIn(dl, type::Role::BodyStrong,
                 ImRect(row.Min.x, row.Min.y, row.Max.x - ctrlW - m.md, row.Max.y),
                 c.textPrimary, "Screen position");
    static const std::vector<std::string> corners = {"Top left", "Top right", "Bottom left", "Bottom right"};
    int corner = overlay.corner();
    if (Dropdown("##fpsCorner", RightCenter(row, ImVec2(ctrlW, DropdownHeight())), corners, corner))
        overlay.SetCorner(corner);

    ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea();
}

void MiscellaneousPage::DrawInviteById(const ImRect& content, PageContext& context) {
    const auto& m = theme::M();
    const auto& c = theme::C();
    const float scale = theme::Active().scale();

    auto localAppData = []() -> std::filesystem::path {
        wchar_t buf[32768]{};
        const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, static_cast<DWORD>(std::size(buf)));
        return (n > 0 && n < std::size(buf)) ? (std::filesystem::path(buf) / L"RocketSwapRS") : std::filesystem::path{};
    };
    auto trim = [](std::string s) {
        auto notSpace = [](unsigned char ch) { return !std::isspace(ch); };
        s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
        s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
        return s;
    };
    auto normalizePlayerId = [&](std::string raw) -> std::string {
        raw = trim(raw);
        if (raw.empty()) return {};
        auto isHex32 = [](const std::string& v) {
            return v.size() == 32 && std::all_of(v.begin(), v.end(), [](unsigned char ch) { return std::isxdigit(ch) != 0; });
        };
        auto toLower = [](std::string v) {
            std::transform(v.begin(), v.end(), v.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            return v;
        };
        if (isHex32(raw)) return "Epic|" + toLower(raw) + "|0";
        if (raw.size() == 17 && raw.rfind("7656119", 0) == 0 &&
            std::all_of(raw.begin(), raw.end(), [](unsigned char ch) { return std::isdigit(ch) != 0; }))
            return "Steam|" + raw + "|0";
        const size_t firstBar = raw.find('|');
        if (firstBar != std::string::npos) {
            const std::string prefix = toLower(raw.substr(0, firstBar));
            std::string rest = raw.substr(firstBar + 1);
            const size_t secondBar = rest.find('|');
            if (secondBar != std::string::npos) rest = rest.substr(0, secondBar);
            if (prefix == "epic" && isHex32(rest)) return "Epic|" + toLower(rest) + "|0";
            if (prefix == "steam" && rest.size() == 17 && rest.rfind("7656119", 0) == 0 &&
                std::all_of(rest.begin(), rest.end(), [](unsigned char ch) { return std::isdigit(ch) != 0; }))
                return "Steam|" + rest + "|0";
            if ((prefix == "ps4" || prefix == "xbox" || prefix == "switch") &&
                !rest.empty() && rest.size() <= 64 &&
                std::all_of(rest.begin(), rest.end(), [](unsigned char ch) {
                    return std::isalnum(ch) != 0 || ch == '_' || ch == '-';
                })) {
                const char* canonical = prefix == "ps4" ? "PS4" : (prefix == "xbox" ? "Xbox" : "Switch");
                return std::string(canonical) + "|" + rest + "|0";
            }
        }
        return {};
    };
    auto shortId = [](const std::string& id) -> std::string {
        if (id.size() <= 20) return id;
        return id.substr(0, 11) + "..." + id.substr(id.size() - 8);
    };

    const auto root = localAppData();
    const auto savedPath = root / L"Profiles" / L"saved-invites.json";
    if (!savedInvitesLoaded_) {
        savedInvitesLoaded_ = true;
        try {
            if (!savedPath.empty() && std::filesystem::is_regular_file(savedPath)) {
                std::ifstream in(savedPath, std::ios::binary);
                const auto j = nlohmann::json::parse(in, nullptr, false);
                if (j.is_object() && j.contains("entries") && j["entries"].is_array()) {
                    for (const auto& item : j["entries"]) {
                        std::string rawId;
                        std::string rawName;
                        if (item.is_string()) {
                            rawId = item.get<std::string>();
                        } else if (item.is_object()) {
                            rawId = item.value("targetId", std::string{});
                            rawName = item.value("name", std::string{});
                        }
                        std::string tid = normalizePlayerId(rawId);
                        auto exists = std::any_of(savedInvites_.begin(), savedInvites_.end(),
                                                  [&](const auto& p) { return p.first == tid; });
                        if (!tid.empty() && !exists)
                            savedInvites_.emplace_back(std::move(tid), std::move(rawName));
                    }
                }
            }
        } catch (...) {
        }
    }
    auto saveList = [&]() {
        if (savedPath.empty()) return;
        try {
            std::error_code ec;
            std::filesystem::create_directories(savedPath.parent_path(), ec);
            nlohmann::json entries = nlohmann::json::array();
            for (const auto& [tid, label] : savedInvites_) {
                entries.push_back(nlohmann::json{{"targetId", tid}, {"name", label}});
            }
            nlohmann::json j;
            j["entries"] = std::move(entries);
            const auto tmp = std::filesystem::path(savedPath.wstring() + L".tmp");
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            out << j.dump(2) << '\n';
            out.close();
            if (out) MoveFileExW(tmp.c_str(), savedPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        } catch (...) {
        }
    };
    auto dispatchInvite = [&](const std::string& target) {
        if (root.empty()) {
            PushToast(ToastTone::Error, "Party Invite", "RocketSwap data directory is unavailable.");
            return;
        }
        const bool running = context.services.game && context.services.game->Status().running;
        if (!running) {
            PushToast(ToastTone::Error, "Party Invite",
                      "Launch Rocket League through RocketSwap first to send live invites.");
            return;
        }
        try {
            const auto profilesDir = root / L"Profiles";
            std::error_code ec;
            std::filesystem::create_directories(profilesDir, ec);
            const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::system_clock::now().time_since_epoch())
                                   .count();
            nlohmann::json req{
                {"nonce", std::to_string(nowMs)},
                {"action", "party"},
                {"target", target},
                {"requestedAtMs", nowMs},
            };
            const auto reqPath = profilesDir / L"party-invite-request.json";
            const auto tmpPath = profilesDir / L"party-invite-request.json.tmp";
            std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
            out << req.dump();
            out.close();
            if (!out || !MoveFileExW(tmpPath.c_str(), reqPath.c_str(),
                                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                PushToast(ToastTone::Error, "Party Invite", "Could not write invite request.");
                return;
            }
            if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\RocketSwapLobbyAppearanceV4")) {
                SetEvent(ev);
                CloseHandle(ev);
            }
            PushToast(ToastTone::Success, "Party Invite", "Party invite sent to Rocket League.");
        } catch (...) {
            PushToast(ToastTone::Error, "Party Invite", "Failed to dispatch invite.");
        }
    };

    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##inviteById", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = MiscToolColumn(content.GetWidth());
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float labelH = type::LineHeight(type::Role::Label);
    const float fieldH = SearchFieldHeight();
    const float btnH = ButtonHeight(ButtonSize::Medium);
    const float formPanelH = m.lg * 2.0f + labelH + m.xs + fieldH + m.lg + btnH;
    ImRect formPanel = TakeTop(area, formPanelH);
    Surface(formPanel);
    ImRect body = Inset(formPanel, m.xl, m.lg);

    ImRect labelRow = TakeTop(body, labelH);
    const float idColW = std::round((labelRow.GetWidth() - m.md) * 0.62f);
    ImRect idLabelBox = TakeLeft(labelRow, idColW);
    labelRow.Min.x += m.md;
    draw::TextIn(dl, type::Role::Label, idLabelBox, c.textSecondary,
                 "Epic Account ID (32 hex) or Epic|ID / Steam|ID", draw::Align::Left);
    draw::TextIn(dl, type::Role::Label, labelRow, c.textSecondary,
                 "Name (optional)", draw::Align::Left);
    SkipTop(body, m.xs);
    ImRect inputRow = TakeTop(body, fieldH);
    ImRect idInputBox = TakeLeft(inputRow, idColW);
    inputRow.Min.x += m.md;
    TextFieldOptions idOpts;
    idOpts.placeholder = "e.g. 0123456789abcdef0123456789abcdef";
    idOpts.maxLength = 80;
    TextField("##inviteTargetInput", idInputBox, inviteInput_, idOpts);
    TextFieldOptions nameOpts;
    nameOpts.placeholder = "e.g. Friend's name";
    nameOpts.maxLength = 40;
    TextField("##inviteNameInput", inputRow, inviteNameInput_, nameOpts);
    SkipTop(body, m.lg);

    ImRect actions = TakeTop(body, btnH);
    ButtonOptions partyBtn;
    partyBtn.variant = ButtonVariant::Primary;
    const float partyW = ButtonWidth("Send Party Invite", partyBtn);
    if (Button("##sendPartyInvite", TakeLeft(actions, partyW), "Send Party Invite", partyBtn)) {
        const std::string normalized = normalizePlayerId(inviteInput_);
        if (normalized.empty()) {
            PushToast(ToastTone::Error, "Invite by ID",
                      "Enter a valid 32-character Epic Account ID (or Steam/Console ID).");
        } else {
            dispatchInvite(normalized);
        }
    }
    actions.Min.x += m.sm;

    ButtonOptions saveBtn;
    saveBtn.variant = ButtonVariant::Secondary;
    const float saveW = ButtonWidth("Save to list", saveBtn);
    if (Button("##saveInviteEntry", TakeLeft(actions, saveW), "Save to list", saveBtn)) {
        const std::string normalized = normalizePlayerId(inviteInput_);
        if (normalized.empty()) {
            PushToast(ToastTone::Error, "Save ID", "Enter a valid Epic, Steam, or Console ID first.");
        } else {
            std::string trimmedName = inviteNameInput_;
            while (!trimmedName.empty() && std::isspace(static_cast<unsigned char>(trimmedName.front()))) trimmedName.erase(trimmedName.begin());
            while (!trimmedName.empty() && std::isspace(static_cast<unsigned char>(trimmedName.back()))) trimmedName.pop_back();
            auto it = std::find_if(savedInvites_.begin(), savedInvites_.end(),
                                   [&](const auto& p) { return p.first == normalized; });
            if (it == savedInvites_.end()) {
                savedInvites_.emplace_back(normalized, trimmedName);
                saveList();
                PushToast(ToastTone::Success, "Saved ID", "Added to your quick invite list.");
            } else if (!trimmedName.empty() && it->second != trimmedName) {
                it->second = trimmedName;
                saveList();
                PushToast(ToastTone::Success, "Updated Name", "Updated the saved name for this ID.");
            } else {
                PushToast(ToastTone::Info, "Saved ID", "That ID is already in your quick invite list.");
            }
        }
    }

    SkipTop(area, m.lg);
    const float rowH = std::round(48.0f * scale);
    const float listHeaderH = type::LineHeight(type::Role::BodyStrong) + m.xs;
    const float listContentH = savedInvites_.empty()
                                   ? std::round(40.0f * scale)
                                   : static_cast<float>(savedInvites_.size()) * rowH;
    ImRect listPanel = TakeTop(area, m.lg * 2.0f + listHeaderH + m.sm + listContentH);
    Surface(listPanel);
    ImRect listBody = Inset(listPanel, m.xl, m.lg);
    draw::TextIn(dl, type::Role::BodyStrong, TakeTop(listBody, listHeaderH), c.textPrimary,
                 "Quick invite list", draw::Align::Left);
    SkipTop(listBody, m.sm);

    if (savedInvites_.empty()) {
        draw::TextIn(dl, type::Role::Secondary, TakeTop(listBody, std::round(40.0f * scale)),
                     c.textTertiary, "No saved IDs yet. Enter an Epic ID above and click Save to list.",
                     draw::Align::Left);
    } else {
        size_t removeIdx = savedInvites_.size();
        for (size_t i = 0; i < savedInvites_.size(); ++i) {
            const auto& [targetId, targetName] = savedInvites_[i];
            ImRect row = TakeTop(listBody, rowH);
            if (i > 0) RowDivider(row, 0.0f);
            ButtonOptions remOpts;
            remOpts.variant = ButtonVariant::Ghost;
            remOpts.size = ButtonSize::Small;
            const float remW = ButtonWidth("Remove", remOpts);
            ImRect remBox = RightCenter(row, ImVec2(remW, ButtonHeight(remOpts.size)));
            row.Max.x = remBox.Min.x - m.sm;

            ButtonOptions invOpts;
            invOpts.variant = ButtonVariant::Primary;
            invOpts.size = ButtonSize::Small;
            const float invW = ButtonWidth("Invite", invOpts);
            ImRect invBox = RightCenter(row, ImVec2(invW, ButtonHeight(invOpts.size)));
            row.Max.x = invBox.Min.x - m.md;

            if (!targetName.empty()) {
                const float nameW = std::min(row.GetWidth() * 0.55f, type::Measure(type::Role::BodyStrong, targetName.c_str()).x + m.md);
                ImRect nameBox = TakeLeft(row, nameW);
                draw::TextIn(dl, type::Role::BodyStrong, nameBox, c.textPrimary, targetName.c_str(), draw::Align::Left);
                draw::TextIn(dl, type::Role::Secondary, row, c.textSecondary, shortId(targetId).c_str(), draw::Align::Left);
            } else {
                draw::TextIn(dl, type::Role::BodyStrong, row, c.textPrimary, shortId(targetId).c_str(), draw::Align::Left);
            }

            if (Button(("##quickInvite" + std::to_string(i)).c_str(), invBox, "Invite", invOpts)) {
                dispatchInvite(targetId);
            }
            if (Button(("##quickRemove" + std::to_string(i)).c_str(), remBox, "Remove", remOpts)) {
                removeIdx = i;
            }
        }
        if (removeIdx < savedInvites_.size()) {
            savedInvites_.erase(savedInvites_.begin() + static_cast<std::ptrdiff_t>(removeIdx));
            saveList();
        }
    }

    ReserveTo(area.Min.y + PageBottomPadding());
    EndScrollArea();
}

void MiscellaneousPage::DrawAutoGG(const ImRect& content, PageContext&) {
    const auto& m = theme::M();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##autoGG", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = MiscToolColumn(content.GetWidth());
    auto config = backend::LoadInstantSuite();
    auto save = [&] {
        std::string error;
        if (!backend::SaveInstantSuite(config, error))
            PushToast(ToastTone::Error, "Auto GG", error.c_str());
    };
    const char* help = "Automatically sends 'gg' in global match chat as soon as an online match ends. Works with or without Instant Suite.";
    const float toggleW = ToggleSize().x;
    const float rowH = ListRowHeight(help, area.GetWidth() - m.xl * 2.0f - toggleW - m.x3l);
    const ImRect panel = TakeTop(area, rowH + m.md * 2.0f);
    Surface(panel);
    ImRect body = Inset(panel, 0.0f, m.md);
    const ImRect row = TakeTop(body, rowH);
    if (Toggle("##autoGGEnabled", ListRow(row, "Enable Auto GG", help, toggleW, false, ToggleSize().y), config.autoGG)) {
        save();
    }
    ReserveTo(area.Min.y + PageBottomPadding());
    EndScrollArea();
}

void MiscellaneousPage::DrawCarTrim(const ImRect& content, PageContext&) {
    const auto& m = theme::M();
    const auto& c = theme::C();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##carTrim", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = MiscToolColumn(content.GetWidth());
    auto settings = backend::LoadAppearance();
    auto* dl = ImGui::GetWindowDrawList();
    auto save = [&] {
        std::string error;
        if (!backend::SaveAppearance(settings, error))
            PushToast(ToastTone::Error, "Car Trim", error.c_str());
    };

    float color[3]{0.64f, 0.47f, 1.0f};
    ParseArenaHex(settings.carTrimColor, color);
    if (carTrimHex_.empty()) {
        carTrimHex_ = ArenaHexFromColor(color);
        if (!carTrimHex_.empty() && carTrimHex_.front() == '#') carTrimHex_.erase(0, 1);
    }

    const float headerH = std::round(44.f * scale);
    const float pickerH = std::round(138.f * scale);
    const float swatchH = std::round(24.f * scale);
    const float hexRowH = SearchFieldHeight();
    const float speedRowH = std::round(46.f * scale);
    const float bodyContentH = settings.carTrimRainbow
        ? speedRowH
        : (pickerH + m.md + swatchH + m.md + hexRowH);
    const float panelH = m.lg * 2.f + headerH + m.md + bodyContentH;

    const ImRect panel = TakeTop(area, panelH);
    Surface(panel);
    ImRect body = Inset(panel, m.xl, m.lg);

    ImRect header = TakeTop(body, headerH);
    ButtonOptions rainbowBtn;
    rainbowBtn.size = ButtonSize::Small;
    rainbowBtn.variant = settings.carTrimRainbow ? ButtonVariant::Primary : ButtonVariant::Secondary;
    ButtonOptions solidBtn;
    solidBtn.size = ButtonSize::Small;
    solidBtn.variant = !settings.carTrimRainbow ? ButtonVariant::Primary : ButtonVariant::Secondary;
    const float solidW = ButtonWidth("Custom color", solidBtn);
    const float rainbowW = ButtonWidth("Rainbow", rainbowBtn);
    const float btnH = ButtonHeight(ButtonSize::Small);
    const ImRect solidBox = RightCenter(header, ImVec2(solidW, btnH));
    const ImRect rainbowBox(solidBox.Min.x - m.xs - rainbowW, solidBox.Min.y,
                            solidBox.Min.x - m.xs, solidBox.Max.y);
    if (Button("##carTrimRGB", rainbowBox, "Rainbow", rainbowBtn)) {
        settings.carTrimRainbow = true;
        save();
    }
    if (Button("##carTrimSolid", solidBox, "Custom color", solidBtn)) {
        settings.carTrimRainbow = false;
        save();
    }
    header.Max.x = rainbowBox.Min.x - m.lg;

    const ImRect toggleBox = LeftCenter(header, ToggleSize());
    if (Toggle("##carTrimEnabled", toggleBox, settings.carTrimEnabled)) save();
    draw::TextIn(dl, type::Role::BodyStrong,
                 ImRect(toggleBox.Max.x + m.sm, header.Min.y, header.Max.x, header.Max.y),
                 c.textPrimary, "Enable");

    SkipTop(body, m.sm);
    RowDivider(body, 0.f);
    SkipTop(body, m.sm);

    if (settings.carTrimRainbow) {
        ImRect row = TakeTop(body, speedRowH);
        const float labelW = std::round(124.f * scale);
        draw::TextIn(dl, type::Role::BodyStrong,
                     ImRect(row.Min.x, row.Min.y, row.Min.x + labelW, row.Max.y),
                     settings.carTrimEnabled ? c.textPrimary : c.textDisabled, "Rainbow speed");
        float speed = std::clamp((30.f - settings.carTrimPeriod) / 29.f * 100.f, 0.f, 100.f);
        ButtonOptions resetOpt;
        resetOpt.size = ButtonSize::Small;
        resetOpt.variant = ButtonVariant::Ghost;
        resetOpt.disabled = !settings.carTrimEnabled || std::abs(settings.carTrimPeriod - 6.f) < 0.05f;
        const float resetW = std::max(std::round(66.f * scale), ButtonWidth("Restore", resetOpt));
        const ImRect resetBox = RightCenter(row, ImVec2(resetW, btnH));
        if (Button("##carTrimSpeedReset", resetBox, "Restore", resetOpt)) {
            settings.carTrimPeriod = 6.f;
            save();
        }
        SliderOptions options;
        options.min = 0.f; options.max = 100.f; options.step = 1.f;
        options.displayScale = 1.f; options.format = "%.0f%%";
        options.disabled = !settings.carTrimEnabled;
        const ImRect sliderBox(row.Min.x + labelW + m.md,
                               row.GetCenter().y - SliderHeight() * 0.5f,
                               resetBox.Min.x - m.md,
                               row.GetCenter().y + SliderHeight() * 0.5f);
        if (Slider("##carTrimSpeed", sliderBox, speed, options)) {
            settings.carTrimPeriod = 30.f - 29.f * (speed / 100.f);
            save();
        }
    } else {
        if (ColorWheel("##carTrimColor", TakeTop(body, pickerH), color)) {
            std::string h = ArenaHexFromColor(color);
            if (!h.empty() && h.front() == '#') h.erase(0, 1);
            settings.carTrimColor = h;
            carTrimHex_ = h;
            save();
        }
        SkipTop(body, m.md);
        static constexpr unsigned int kCarTrimSwatches[] = {
            0xFFFFFF, 0x00E5FF, 0x3B82F6, 0x8B5CF6, 0xEC4899,
            0xEF4444, 0xF97316, 0xFACC15, 0x22C55E, 0x111827,
        };
        if (ColorSwatches("##carTrimSwatches", TakeTop(body, swatchH), color, kCarTrimSwatches, 10)) {
            std::string h = ArenaHexFromColor(color);
            if (!h.empty() && h.front() == '#') h.erase(0, 1);
            settings.carTrimColor = h;
            carTrimHex_ = h;
            save();
        }
        SkipTop(body, m.md);
        ImRect hexRow = TakeTop(body, hexRowH);
        const float chipSz = std::round(24.f * scale);
        const ImRect chipBox = LeftCenter(hexRow, ImVec2(chipSz, chipSz));
        draw::Rect(dl, chipBox,
                   ImGui::ColorConvertFloat4ToU32(ImVec4(color[0], color[1], color[2], 1.f)),
                   std::round(5.f * scale));
        draw::RectOutline(dl, chipBox, c.borderStrong, std::round(5.f * scale));
        const float hexLabelW = std::round(38.f * scale);
        draw::TextIn(dl, type::Role::Caption,
                     ImRect(chipBox.Max.x + m.md, hexRow.Min.y, chipBox.Max.x + m.md + hexLabelW, hexRow.Max.y),
                     c.textSecondary, "HEX");
        TextFieldOptions hexOpt;
        hexOpt.placeholder = "RRGGBB";
        hexOpt.maxLength = 6;
        const float fieldX = chipBox.Max.x + m.md + hexLabelW;
        const ImRect fieldBox(fieldX, hexRow.Min.y, std::min(fieldX + 148.f * scale, hexRow.Max.x), hexRow.Max.y);
        if (TextField("##carTrimHex", fieldBox, carTrimHex_, hexOpt)) {
            float parsed[3]{};
            if (ParseArenaHex(carTrimHex_, parsed)) {
                std::string h = ArenaHexFromColor(parsed);
                if (!h.empty() && h.front() == '#') h.erase(0, 1);
                settings.carTrimColor = h;
                save();
            }
        }
    }

    ReserveTo(area.Min.y + PageBottomPadding());
    EndScrollArea();
}

void MiscellaneousPage::DrawBoostColors(const ImRect& content, PageContext&) {
    const auto& m = theme::M();
    const auto& c = theme::C();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##boostColors", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = MiscToolColumn(content.GetWidth());
    auto settings = backend::LoadAppearance();
    auto* dl = ImGui::GetWindowDrawList();
    auto save = [&] {
        std::string error;
        if (!backend::SaveAppearance(settings, error))
            PushToast(ToastTone::Error, "Boost Colors", error.c_str());
    };

    float color[3]{0.64f, 0.47f, 1.0f};
    ParseArenaHex(settings.boostColor, color);
    if (boostColorHex_.empty()) {
        boostColorHex_ = ArenaHexFromColor(color);
        if (!boostColorHex_.empty() && boostColorHex_.front() == '#') boostColorHex_.erase(0, 1);
    }

    const float headerH = std::round(44.f * scale);
    const float pickerH = std::round(138.f * scale);
    const float swatchH = std::round(24.f * scale);
    const float hexRowH = SearchFieldHeight();
    const float speedRowH = std::round(46.f * scale);
    const float bodyContentH = settings.boostColorRainbow
        ? speedRowH
        : (pickerH + m.md + swatchH + m.md + hexRowH);
    const float panelH = m.lg * 2.f + headerH + m.md + bodyContentH;

    const ImRect panel = TakeTop(area, panelH);
    Surface(panel);
    ImRect body = Inset(panel, m.xl, m.lg);

    ImRect header = TakeTop(body, headerH);
    ButtonOptions rainbowBtn;
    rainbowBtn.size = ButtonSize::Small;
    rainbowBtn.variant = settings.boostColorRainbow ? ButtonVariant::Primary : ButtonVariant::Secondary;
    ButtonOptions solidBtn;
    solidBtn.size = ButtonSize::Small;
    solidBtn.variant = !settings.boostColorRainbow ? ButtonVariant::Primary : ButtonVariant::Secondary;
    const float solidW = ButtonWidth("Custom color", solidBtn);
    const float rainbowW = ButtonWidth("Rainbow", rainbowBtn);
    const float btnH = ButtonHeight(ButtonSize::Small);
    const ImRect solidBox = RightCenter(header, ImVec2(solidW, btnH));
    const ImRect rainbowBox(solidBox.Min.x - m.xs - rainbowW, solidBox.Min.y,
                            solidBox.Min.x - m.xs, solidBox.Max.y);
    if (Button("##boostColorRGB", rainbowBox, "Rainbow", rainbowBtn)) {
        settings.boostColorRainbow = true;
        save();
    }
    if (Button("##boostColorSolid", solidBox, "Custom color", solidBtn)) {
        settings.boostColorRainbow = false;
        save();
    }
    header.Max.x = rainbowBox.Min.x - m.lg;

    const ImRect toggleBox = LeftCenter(header, ToggleSize());
    if (Toggle("##boostColorEnabled", toggleBox, settings.boostColorEnabled)) save();
    draw::TextIn(dl, type::Role::BodyStrong,
                 ImRect(toggleBox.Max.x + m.sm, header.Min.y, header.Max.x, header.Max.y),
                 c.textPrimary, "Enable");

    SkipTop(body, m.sm);
    RowDivider(body, 0.f);
    SkipTop(body, m.sm);

    if (settings.boostColorRainbow) {
        ImRect row = TakeTop(body, speedRowH);
        const float labelW = std::round(124.f * scale);
        draw::TextIn(dl, type::Role::BodyStrong,
                     ImRect(row.Min.x, row.Min.y, row.Min.x + labelW, row.Max.y),
                     settings.boostColorEnabled ? c.textPrimary : c.textDisabled, "Rainbow speed");
        float speed = std::clamp((30.f - settings.boostColorPeriod) / 29.f * 100.f, 0.f, 100.f);
        ButtonOptions resetOpt;
        resetOpt.size = ButtonSize::Small;
        resetOpt.variant = ButtonVariant::Ghost;
        resetOpt.disabled = !settings.boostColorEnabled || std::abs(settings.boostColorPeriod - 4.f) < 0.05f;
        const float resetW = std::max(std::round(66.f * scale), ButtonWidth("Restore", resetOpt));
        const ImRect resetBox = RightCenter(row, ImVec2(resetW, btnH));
        if (Button("##boostColorSpeedReset", resetBox, "Restore", resetOpt)) {
            settings.boostColorPeriod = 4.f;
            save();
        }
        SliderOptions options;
        options.min = 0.f; options.max = 100.f; options.step = 1.f;
        options.displayScale = 1.f; options.format = "%.0f%%";
        options.disabled = !settings.boostColorEnabled;
        const ImRect sliderBox(row.Min.x + labelW + m.md,
                               row.GetCenter().y - SliderHeight() * 0.5f,
                               resetBox.Min.x - m.md,
                               row.GetCenter().y + SliderHeight() * 0.5f);
        if (Slider("##boostColorSpeed", sliderBox, speed, options)) {
            settings.boostColorPeriod = 30.f - 29.f * (speed / 100.f);
            save();
        }
    } else {
        if (ColorWheel("##boostColorWheel", TakeTop(body, pickerH), color)) {
            std::string h = ArenaHexFromColor(color);
            if (!h.empty() && h.front() == '#') h.erase(0, 1);
            settings.boostColor = h;
            boostColorHex_ = h;
            save();
        }
        SkipTop(body, m.md);
        static constexpr unsigned int kBoostSwatches[] = {
            0xFFFFFF, 0x00E5FF, 0x3B82F6, 0xA277FF, 0xEC4899,
            0xEF4444, 0xF97316, 0xFACC15, 0x22C55E, 0x111827,
        };
        if (ColorSwatches("##boostColorSwatches", TakeTop(body, swatchH), color, kBoostSwatches, 10)) {
            std::string h = ArenaHexFromColor(color);
            if (!h.empty() && h.front() == '#') h.erase(0, 1);
            settings.boostColor = h;
            boostColorHex_ = h;
            save();
        }
        SkipTop(body, m.md);
        ImRect hexRow = TakeTop(body, hexRowH);
        const float chipSz = std::round(24.f * scale);
        const ImRect chipBox = LeftCenter(hexRow, ImVec2(chipSz, chipSz));
        draw::Rect(dl, chipBox,
                   ImGui::ColorConvertFloat4ToU32(ImVec4(color[0], color[1], color[2], 1.f)),
                   std::round(5.f * scale));
        draw::RectOutline(dl, chipBox, c.borderStrong, std::round(5.f * scale));
        const float hexLabelW = std::round(38.f * scale);
        draw::TextIn(dl, type::Role::Caption,
                     ImRect(chipBox.Max.x + m.md, hexRow.Min.y, chipBox.Max.x + m.md + hexLabelW, hexRow.Max.y),
                     c.textSecondary, "HEX");
        TextFieldOptions hexOpt;
        hexOpt.placeholder = "RRGGBB";
        hexOpt.maxLength = 6;
        const float fieldX = chipBox.Max.x + m.md + hexLabelW;
        const ImRect fieldBox(fieldX, hexRow.Min.y, std::min(fieldX + 148.f * scale, hexRow.Max.x), hexRow.Max.y);
        if (TextField("##boostColorHex", fieldBox, boostColorHex_, hexOpt)) {
            float parsed[3]{};
            if (ParseArenaHex(boostColorHex_, parsed)) {
                std::string h = ArenaHexFromColor(parsed);
                if (!h.empty() && h.front() == '#') h.erase(0, 1);
                settings.boostColor = h;
                save();
            }
        }
    }

    ReserveTo(area.Min.y + PageBottomPadding());
    EndScrollArea();
}

void MiscellaneousPage::DrawFakeCredits(const ImRect& content, PageContext&) {
    const auto& m = theme::M();
    const auto& c = theme::C();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##miscFakeCredits", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = MiscToolColumn(content.GetWidth());
    auto* dl = ImGui::GetWindowDrawList();
    auto settings = backend::LoadAppearance();
    if (!fakeCreditsLoaded_) {
        fakeCreditsInput_ = std::to_string(settings.creditsAmount);
        fakeTourCreditsInput_ = std::to_string(settings.tournamentCreditsAmount);
        fakeCreditsLoaded_ = true;
    }

    auto save = [&](const char* toastMsg) {
        settings.fakeWalletRevision++;
        std::string error;
        if (!backend::SaveAppearance(settings, error)) {
            PushToast(ToastTone::Error, "Fake Credits", error.c_str());
        } else {
            backend::ResetFakeWalletBalance();
            if (toastMsg && *toastMsg) {
                PushToast(ToastTone::Success, "Fake Credits", toastMsg);
            }
        }
    };

    auto parseAmount = [](const std::string& text, int& out) -> bool {
        if (text.empty() || text.size() > 10) return false;
        if (!std::all_of(text.begin(), text.end(), [](unsigned char ch) { return std::isdigit(ch) != 0; })) return false;
        try {
            const long long v = std::stoll(text);
            if (v < 0 || v > 2000000000) return false;
            out = static_cast<int>(v);
            return true;
        } catch (...) {
            return false;
        }
    };

    const float toggleW = ToggleSize().x;
    const auto drawCurrencyCard = [&](const char* cardId, const char* title, const char* help,
                                      const char* placeholder, bool& enabled, int& amount,
                                      std::string& input, int toggleAction, int saveAction) {
        const float rowH = ListRowHeight(help, area.GetWidth() - m.xl * 2.0f - toggleW - m.x3l);
        const float panelH = rowH + m.md * 2.f + 36.f * scale + m.md + 36.f * scale + m.lg;
        const ImRect panel = TakeTop(area, panelH);
        Surface(panel);
        ImRect body = Inset(panel, 0.0f, m.md);

        const ImRect toggleRow = TakeTop(body, rowH);
        bool nextEnabled = enabled;
        if (Toggle((std::string("##toggle_") + cardId).c_str(),
                   ListRow(toggleRow, title, help, toggleW, false, ToggleSize().y),
                   nextEnabled)) {
            if (nextEnabled && !settings.fakeCreditsDisclaimerAccepted) {
                pendingFakeCreditsAction_ = toggleAction;
                OpenModal("##fakeCreditsDisclaimer");
            } else {
                enabled = nextEnabled;
                save(enabled ? "Enabled for next launch." : "Disabled for next launch.");
            }
        }

        ImRect controls = Inset(body, m.xl, 0.0f);
        SkipTop(controls, m.sm);
        TextFieldOptions fieldOpt;
        fieldOpt.placeholder = placeholder;
        TextField((std::string("##amount_") + cardId).c_str(), TakeTop(controls, 36.f * scale), input, fieldOpt);

        int parsed = 0;
        const bool valid = parseAmount(input, parsed);
        SkipTop(controls, m.md);
        ImRect actions = TakeTop(controls, 36.f * scale);

        ButtonOptions saveBtn;
        saveBtn.variant = ButtonVariant::Primary;
        saveBtn.disabled = !valid;
        if (Button((std::string("##save_") + cardId).c_str(), TakeLeft(actions, 150.f * scale), "Save amount", saveBtn)) {
            if (!settings.fakeCreditsDisclaimerAccepted) {
                pendingFakeCreditsAction_ = saveAction;
                pendingFakeCreditsAmount_ = parsed;
                OpenModal("##fakeCreditsDisclaimer");
            } else {
                enabled = true;
                amount = parsed;
                save("Amount saved for next launch.");
            }
        }
        actions.Min.x += m.md;
        ButtonOptions resetBtn;
        resetBtn.variant = ButtonVariant::Secondary;
        if (Button((std::string("##reset_") + cardId).c_str(), TakeLeft(actions, 120.f * scale), "Reset", resetBtn)) {
            enabled = false;
            amount = 0;
            input = "0";
            save("Reset to 0 and disabled.");
        }
    };

    drawCurrencyCard(
        "credits",
        "Fake Credits (Experimental)",
        "Client-side Credits balance for the Item Shop. Purchases deduct locally and spawn items into RocketSwap.",
        "Credits amount (0 - 2000000000)",
        settings.creditsEnabled,
        settings.creditsAmount,
        fakeCreditsInput_,
        1, 3);

    SkipTop(area, m.lg);

    drawCurrencyCard(
        "tourCredits",
        "Fake Tournament Credits (Experimental)",
        "Client-side Tournament Credits balance for Tournament Cups. Redeemed rewards spawn into RocketSwap.",
        "Tournament Credits amount (0 - 2000000000)",
        settings.tournamentCreditsEnabled,
        settings.tournamentCreditsAmount,
        fakeTourCreditsInput_,
        2, 4);

    SkipTop(area, m.md);
    draw::TextIn(dl, type::Role::Caption, TakeTop(area, 24.f * scale), c.textSecondary,
                 "Changes apply on your next launch through RocketSwap. Turning a toggle off takes effect after Rocket League closes.");

    const char* disclaimerText =
        "Fake credits are only visible to you, and purchases are meant to stay on your PC. "
        "Real purchases (credits, Rocket Pass, blueprints) are blocked while this is on. "
        "This feature is still being tested, and a bug could cause a real purchase. "
        "We recommend using it on an account with no real credits. "
        "RocketSwap isn't responsible for real credits spent and can't refund them.";
    ModalOptions modalOpt;
    modalOpt.title = "Experimental feature";
    modalOpt.width = 480.f * scale;
    const float bodyW = modalOpt.width - m.xl * 2.f;
    const float bodyH = draw::TextWrappedHeight(type::Role::Body, bodyW, disclaimerText) + m.md;
    const float footerH = ButtonHeight(ButtonSize::Medium);
    if (const ModalFrame modal = BeginModal("##fakeCreditsDisclaimer", modalOpt, bodyH, footerH); modal.open) {
        draw::TextWrapped(ImGui::GetWindowDrawList(), type::Role::Body, modal.body.Min,
                          modal.body.GetWidth(), c.textSecondary, disclaimerText);
        ImRect footer = modal.footer;
        ButtonOptions acceptBtn;
        acceptBtn.variant = ButtonVariant::Primary;
        const float acceptW = ButtonWidth("I understand, turn it on", acceptBtn);
        if (Button("##acceptFakeCredits", TakeRight(footer, acceptW), "I understand, turn it on", acceptBtn)) {
            settings.fakeCreditsDisclaimerAccepted = true;
            if (pendingFakeCreditsAction_ == 1) settings.creditsEnabled = true;
            else if (pendingFakeCreditsAction_ == 2) settings.tournamentCreditsEnabled = true;
            else if (pendingFakeCreditsAction_ == 3) { settings.creditsEnabled = true; settings.creditsAmount = pendingFakeCreditsAmount_; }
            else if (pendingFakeCreditsAction_ == 4) { settings.tournamentCreditsEnabled = true; settings.tournamentCreditsAmount = pendingFakeCreditsAmount_; }
            pendingFakeCreditsAction_ = 0;
            save("Enabled for next launch.");
            CloseModal();
        }
        footer.Max.x -= m.sm;
        ButtonOptions cancelBtn;
        cancelBtn.variant = ButtonVariant::Secondary;
        const float cancelW = ButtonWidth("Cancel", cancelBtn);
        if (Button("##cancelFakeCredits", TakeRight(footer, cancelW), "Cancel", cancelBtn)) {
            pendingFakeCreditsAction_ = 0;
            CloseModal();
        }
        EndModal(modal);
    }

    ReserveTo(area.Min.y + PageBottomPadding());
    EndScrollArea();
}

void MiscellaneousPage::DrawFakeDrops(const ImRect& content, PageContext& context) {
    const auto& m = theme::M();
    const auto& c = theme::C();
    const float scale = theme::Active().scale();

    if (dropBusy_ && dropTask_.valid() &&
        dropTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const auto result = dropTask_.get();
        dropBusy_ = false;
        if (context.services.loadouts) context.services.loadouts->RefreshSpawnedItems();
        PushToast(result.first ? ToastTone::Success : ToastTone::Error,
                  "Fake Drops", result.second.c_str());
    }

    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##miscFakeDrops", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = MiscToolColumn(content.GetWidth());
    auto* dl = ImGui::GetWindowDrawList();

    struct DropDef {
        int productId;
        const char* name;
        const char* rarity;
    };
    static constexpr std::array<DropDef, 6> kDrops{{
        {5302, "Sport Drop", "Uncommon"},
        {5301, "Special Drop", "Rare"},
        {5303, "Deluxe Drop", "Very Rare"},
        {5300, "Import Drop", "Import"},
        {5299, "Exotic Drop", "Exotic"},
        {5298, "Black Market Drop", "Black Market"},
    }};

    auto* loadouts = context.services.loadouts;
    auto* catalog = context.services.items;
    std::array<int, 6> counts{};
    int totalDrops = 0;
    if (loadouts) {
        for (const auto& spawned : loadouts->SpawnedItems()) {
            for (size_t i = 0; i < kDrops.size(); ++i) {
                if (spawned.productId == kDrops[i].productId) {
                    counts[i]++;
                    totalDrops++;
                    break;
                }
            }
        }
    }

    auto findDropItem = [&](int productId, const char* fallbackName) -> backend::Item {
        if (catalog) {
            for (const auto& item : catalog->All()) {
                if (item.productId == productId) return item;
            }
        }
        backend::Item fallback;
        fallback.id = std::to_string(productId);
        fallback.productId = productId;
        fallback.name = fallbackName;
        fallback.category = backend::ItemCategory::Other;
        return fallback;
    };

    static constexpr int kMaxDropBatch = 25;
    static constexpr int kMaxTotalFakeDrops = 100;

    // Summary & bulk actions bar
    const ImRect summaryPanel = TakeTop(area, 76.f * scale);
    Surface(summaryPanel);
    ImRect summaryBody = Inset(summaryPanel, m.xl, m.md);
    const std::string summaryText = std::to_string(totalDrops) + " / " + std::to_string(kMaxTotalFakeDrops) + " fake drops spawned";
    const ImRect delAllBox = TakeRight(summaryBody, 185.f * scale);
    summaryBody.Max.x -= m.md;
    const ImRect refreshBox = TakeRight(summaryBody, 100.f * scale);
    summaryBody.Max.x -= m.md;
    draw::TextIn(dl, type::Role::Body, TakeTop(summaryBody, 24.f * scale), c.textPrimary, summaryText.c_str());
    draw::TextIn(dl, type::Role::Caption, TakeTop(summaryBody, 20.f * scale), c.textSecondary,
                 "Open spawned Drops in Garage > Manage Inventory > Reward Items. Max 25 per click, 100 total.");

    ButtonOptions refreshBtn;
    refreshBtn.variant = ButtonVariant::Secondary;
    refreshBtn.disabled = dropBusy_ || !loadouts;
    if (Button("##refreshFakeDrops",
               ImRect(refreshBox.Min.x, refreshBox.Min.y + 6.f * scale, refreshBox.Max.x, refreshBox.Min.y + 42.f * scale),
               "Refresh", refreshBtn)) {
        loadouts->RefreshSpawnedItems();
    }

    ButtonOptions delAllBtn;
    delAllBtn.variant = ButtonVariant::Secondary;
    delAllBtn.disabled = dropBusy_ || !loadouts || totalDrops == 0;
    if (Button("##deleteAllFakeDrops",
               ImRect(delAllBox.Min.x, delAllBox.Min.y + 6.f * scale, delAllBox.Max.x, delAllBox.Min.y + 42.f * scale),
               dropBusy_ ? "Working..." : "Delete all fake drops", delAllBtn)) {
        dropBusy_ = true;
        dropTask_ = std::async(std::launch::async, [loadouts] {
            std::size_t removed = 0;
            loadouts->RefreshSpawnedItems();
            const auto snapshot = loadouts->SpawnedItems();
            for (const auto& item : snapshot) {
                if (item.productId >= 5298 && item.productId <= 5303) {
                    if (loadouts->RemoveSpawned(item)) removed++;
                }
            }
            return std::make_pair(true, "Removed " + std::to_string(removed) + " fake drop" + (removed == 1 ? "." : "s."));
        });
    }

    SkipTop(area, m.lg);

    // Individual Drop rows
    const float rowH = 68.f * scale;
    const ImRect listPanel = TakeTop(area, rowH * static_cast<float>(kDrops.size()) + m.md * 2.f);
    Surface(listPanel);
    ImRect listBody = Inset(listPanel, m.xl, m.md);

    for (size_t i = 0; i < kDrops.size(); ++i) {
        const auto& def = kDrops[i];
        ImRect row = TakeTop(listBody, rowH);
        if (i + 1 < kDrops.size()) {
            dl->AddLine(ImVec2(row.Min.x, row.Max.y), ImVec2(row.Max.x, row.Max.y), c.borderSubtle, 1.0f);
        }

        const ImRect delBox = TakeRight(row, 84.f * scale);
        row.Max.x -= m.sm;
        const ImRect spawnBox = TakeRight(row, 96.f * scale);
        row.Max.x -= m.md;
        const ImRect plusBox = TakeRight(row, 34.f * scale);
        row.Max.x -= 4.f * scale;
        const ImRect qtyBox = TakeRight(row, 38.f * scale);
        row.Max.x -= 4.f * scale;
        const ImRect minusBox = TakeRight(row, 34.f * scale);
        row.Max.x -= m.md;

        ImRect textCol = Inset(row, 0.f, 10.f * scale);
        draw::TextIn(dl, type::Role::Body, TakeTop(textCol, 24.f * scale), c.textPrimary, def.name);
        const std::string sub = std::string(def.rarity) + "  |  " + std::to_string(counts[i]) + " spawned";
        draw::TextIn(dl, type::Role::Caption, TakeTop(textCol, 20.f * scale), c.textSecondary, sub.c_str());

        const float btnY = row.Min.y + (row.GetHeight() - 34.f * scale) * 0.5f;
        int& qty = dropQuantities_[i];
        qty = std::clamp(qty, 1, kMaxDropBatch);

        auto drawStepper = [&](const std::string& id, const ImRect& rect, const char* symbol, bool enabled) -> bool {
            const auto hit = Interactive(id.c_str(), rect, !enabled);
            const ImU32 bg = !enabled ? c.surface
                : hit.held ? c.surfaceActive
                : hit.hover > 0.01f ? c.surfaceHover : c.surfaceRaised;
            draw::Rect(dl, rect, bg, m.radiusSm);
            draw::RectOutline(dl, rect, c.borderSubtle, m.radiusSm);
            draw::TextIn(dl, type::Role::SectionTitle, rect, enabled ? c.textPrimary : c.textDisabled, symbol, draw::Align::Center);
            return enabled && hit.pressed;
        };

        if (drawStepper("##dropMinus_" + std::to_string(def.productId),
                        ImRect(minusBox.Min.x, btnY, minusBox.Max.x, btnY + 34.f * scale),
                        "-", !dropBusy_ && qty > 1)) {
            qty = std::max(1, qty - 1);
        }

        const ImRect qtyRect(qtyBox.Min.x, btnY, qtyBox.Max.x, btnY + 34.f * scale);
        draw::Rect(dl, qtyRect, c.surfaceRaised, m.radiusSm);
        draw::RectOutline(dl, qtyRect, c.borderSubtle, m.radiusSm);
        const std::string qtyStr = std::to_string(qty);
        draw::TextIn(dl, type::Role::Body, qtyRect, c.textPrimary, qtyStr.c_str(), draw::Align::Center);

        if (drawStepper("##dropPlus_" + std::to_string(def.productId),
                        ImRect(plusBox.Min.x, btnY, plusBox.Max.x, btnY + 34.f * scale),
                        "+", !dropBusy_ && qty < kMaxDropBatch)) {
            qty = std::min(kMaxDropBatch, qty + 1);
        }

        const int remainingCapacity = std::max(0, kMaxTotalFakeDrops - totalDrops);
        ButtonOptions spBtn;
        spBtn.variant = ButtonVariant::Primary;
        spBtn.disabled = dropBusy_ || !loadouts || remainingCapacity == 0;
        if (Button((std::string("##spawnDrop_") + std::to_string(def.productId)).c_str(),
                   ImRect(spawnBox.Min.x, btnY, spawnBox.Max.x, btnY + 34.f * scale),
                   "Spawn", spBtn)) {
            const auto item = findDropItem(def.productId, def.name);
            const std::string name = def.name;
            const int toSpawn = std::min(qty, remainingCapacity);
            dropBusy_ = true;
            dropTask_ = std::async(std::launch::async, [loadouts, item, name, toSpawn] {
                std::vector<std::pair<backend::Item, int>> batch;
                batch.reserve(static_cast<size_t>(toSpawn));
                for (int n = 0; n < toSpawn; ++n) batch.emplace_back(item, 0);
                std::size_t added = 0, skipped = 0;
                if (!loadouts->SpawnItemVariants(batch, added, skipped)) {
                    const std::string err = loadouts->LastError();
                    return std::make_pair(false, err.empty() ? ("Could not spawn " + name + ".") : err);
                }
                return std::make_pair(true, "Spawned " + std::to_string(added) + " " + name + (added == 1 ? "." : "s."));
            });
        }

        ButtonOptions rmBtn;
        rmBtn.variant = ButtonVariant::Secondary;
        rmBtn.disabled = dropBusy_ || !loadouts || counts[i] == 0;
        if (Button((std::string("##deleteDrop_") + std::to_string(def.productId)).c_str(),
                   ImRect(delBox.Min.x, btnY, delBox.Max.x, btnY + 34.f * scale),
                   "Delete", rmBtn)) {
            const int pid = def.productId;
            const std::string name = def.name;
            const int toDelete = std::min(qty, counts[i]);
            dropBusy_ = true;
            dropTask_ = std::async(std::launch::async, [loadouts, pid, name, toDelete] {
                loadouts->RefreshSpawnedItems();
                const auto snapshot = loadouts->SpawnedItems();
                int removed = 0;
                for (const auto& item : snapshot) {
                    if (item.productId == pid) {
                        if (loadouts->RemoveSpawned(item)) {
                            removed++;
                            if (removed >= toDelete) break;
                        }
                    }
                }
                if (removed == 0) {
                    const std::string err = loadouts->LastError();
                    return std::make_pair(false, err.empty() ? ("No spawned " + name + " found.") : err);
                }
                return std::make_pair(true, "Removed " + std::to_string(removed) + " " + name + (removed == 1 ? "." : "s."));
            });
        }
    }

    ReserveTo(area.Min.y + PageBottomPadding());
    EndScrollArea();
}


}  // namespace rs::ui
