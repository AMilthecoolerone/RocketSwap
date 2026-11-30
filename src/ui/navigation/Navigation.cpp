#include "ui/navigation/Navigation.h"

#include <imgui.h>

#include "ui/components/SearchField.h"

namespace rs::ui {

const std::vector<NavEntry>& NavEntries() {
    using app::PageId;
    static const std::vector<NavEntry> entries = {
        {PageId::Dashboard, "Dashboard", icons::Icon::Dashboard, nullptr, "Ctrl 1"},
        {PageId::ItemSwapping, "Items", icons::Icon::Package, nullptr, "Ctrl 2"},
        {PageId::EquipItems, "Equip Items", icons::Icon::Equip, nullptr, "Ctrl 3"},
        {PageId::Titles, "Titles", icons::Icon::Titles, nullptr, "Ctrl 4",
         "images/navigation/nav-titles.png"},
        {PageId::RankSpoofing, "Rank Spoofing", icons::Icon::Trophy, nullptr, "Ctrl 5",
         "images/navigation/fake-rank-emblem.png"},
        {PageId::NameSpoofing, "Name Spoofing", icons::Icon::User, nullptr, "Ctrl 6"},
        {PageId::CustomTextures, "Custom Textures", icons::Icon::Package, nullptr, "Ctrl 7"},
        {PageId::WorkshopMaps, "Workshop", icons::Icon::Workshop, nullptr, nullptr},
        {PageId::FakeFriends, "Fake Friends", icons::Icon::User, nullptr, nullptr},
        {PageId::Tracker, "Tracker", icons::Icon::Tracker, nullptr, nullptr},
        {PageId::Overlays, "Overlays", icons::Icon::Overlays, nullptr, nullptr},
        {PageId::Miscellaneous, "Miscellaneous", icons::Icon::Misc, nullptr, nullptr},
        {PageId::Launch, "Launch", icons::Icon::Launch, nullptr, "Ctrl L"},
        {PageId::Console, "Console", icons::Icon::ConsoleNav, nullptr, nullptr},
        {PageId::Updates, "Updates", icons::Icon::Download, nullptr, nullptr},
        {PageId::Presets, "Presets", icons::Icon::Presets, nullptr, nullptr},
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
    const std::vector<NavEntry>& entries = NavEntries();
    for (size_t i = 0; i < entries.size() && i < 8; ++i) {
        const ImGuiKey key = static_cast<ImGuiKey>(ImGuiKey_1 + static_cast<int>(i));
        if (ImGui::IsKeyPressed(key, false)) {
            state.Navigate(entries[i].page);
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
