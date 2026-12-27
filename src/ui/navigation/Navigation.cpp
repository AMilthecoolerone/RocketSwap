#include "ui/navigation/Navigation.h"

#include <array>
#include <imgui.h>

#include "ui/components/SearchField.h"

namespace rs::ui {

const std::vector<NavEntry>& NavEntries() {
    using app::PageId;
    static const std::vector<NavEntry> entries = {
        {PageId::Dashboard, "Dashboard", icons::Icon::Dashboard, nullptr, "Ctrl 1"},
        {PageId::ItemSwapping, "Items", icons::Icon::Package, "Garage", "Ctrl 2"},
        {PageId::EquipItems, "Equip Items", icons::Icon::Equip, nullptr, "Ctrl 3"},
        {PageId::Presets, "Presets", icons::Icon::Presets, nullptr, nullptr},
        {PageId::Titles, "Titles", icons::Icon::Titles, "Customization", "Ctrl 4",
         "images/navigation/nav-titles.png"},
        {PageId::RankSpoofing, "Rank Spoofing", icons::Icon::Trophy, nullptr, "Ctrl 5",
         "images/navigation/fake-rank-emblem.png"},
        {PageId::NameSpoofing, "Name Spoofing", icons::Icon::User, nullptr, "Ctrl 6"},
        {PageId::CustomTextures, "Custom Textures", icons::Icon::Palette, nullptr, "Ctrl 7"},
        {PageId::DecalStudio, "Decal Studio", icons::Icon::Sticker, nullptr, nullptr},
        {PageId::FakeFriends, "Fake Friends", icons::Icon::Users, nullptr, nullptr},
        {PageId::Miscellaneous, "Miscellaneous", icons::Icon::Misc, nullptr, nullptr},
        {PageId::WorkshopMaps, "Workshop", icons::Icon::Workshop, "Game tools", "Ctrl 8"},
        {PageId::RLBot, "RLBot", icons::Icon::Robot, nullptr, nullptr},
        {PageId::Tracker, "Tracker", icons::Icon::Tracker, nullptr, nullptr},
        {PageId::Overlays, "Overlays", icons::Icon::Overlays, nullptr, nullptr},
        {PageId::Launch, "Launch", icons::Icon::Launch, nullptr, "Ctrl L"},
        {PageId::Console, "Console", icons::Icon::ConsoleNav, "Application", nullptr},
        {PageId::Updates, "Updates", icons::Icon::Download, nullptr, nullptr},
        {PageId::Crates, "Crates", icons::Icon::Gift, nullptr, nullptr},
        {PageId::Donations, "Donate", icons::Icon::Heart, nullptr, nullptr},
        {PageId::Settings, "Settings", icons::Icon::Settings, nullptr, "Ctrl ,"},
    };
    return entries;
}

const NavEntry& NavEntryFor(app::PageId page) {
    for (const NavEntry& entry : NavEntries()) {
        if (entry.page == page) {
            return entry;
        }
    }
    static const NavEntry launch{app::PageId::Launch, "Launch", icons::Icon::Launch, nullptr,
                                 "Ctrl L"};
    static const NavEntry settings{app::PageId::Settings, "Settings", icons::Icon::Settings,
                                   nullptr, "Ctrl ,"};
    return page == app::PageId::Settings ? settings : launch;
}

void ApplyNavigationShortcuts(app::AppState& state) {
    if (AnyTextFieldActive() || !ImGui::GetIO().KeyCtrl) {
        return;
    }
    using app::PageId;
    static constexpr std::array pages{PageId::Dashboard, PageId::ItemSwapping, PageId::EquipItems,
        PageId::Titles, PageId::RankSpoofing, PageId::NameSpoofing, PageId::CustomTextures,
        PageId::WorkshopMaps};
    for (size_t i = 0; i < pages.size(); ++i) {
        const ImGuiKey key = static_cast<ImGuiKey>(ImGuiKey_1 + static_cast<int>(i));
        if (ImGui::IsKeyPressed(key, false)) {
            state.Navigate(pages[i]);
            return;
        }
    }
    if (ImGui::IsKeyPressed(ImGuiKey_L, false)) {
        state.Navigate(app::PageId::Launch);
    } else if (ImGui::IsKeyPressed(ImGuiKey_Comma, false)) {
        state.Navigate(app::PageId::Settings);
    }
}

}  // namespace rs::ui
