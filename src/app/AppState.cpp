#include "app/AppState.h"

#include <atomic>
#include "app/Localization.h"

namespace rs::app {

float Preferences::ScaleFactor() const {
    switch (uiScaleIndex) {
        case 0: return 0.90f;
        case 2: return 1.10f;
        case 3: return 1.25f;
        case 1:
        default: return 1.0f;
    }
}

void AppState::Navigate(PageId next) {
    page = next;
}

const char* PageTitle(PageId page) {
    switch (page) {
        case PageId::Dashboard: return Tr("Dashboard");
        case PageId::ItemSwapping: return Tr("Items");
        case PageId::Spawning: return Tr("Spawning");
        case PageId::EquipItems: return Tr("Equip Items");
        case PageId::Titles: return Tr("Titles");
        case PageId::RankSpoofing: return Tr("Rank Spoofing");
        case PageId::SeasonRewards: return Tr("Season Rewards");
        case PageId::NameSpoofing: return Tr("Name Spoofing");
        case PageId::FakeFriends: return Tr("Fake Friends");
        case PageId::CustomTextures: return Tr("Custom Textures");
        case PageId::DecalStudio: return Tr("Decal Studio");
        case PageId::CarColors: return Tr("Car Colors");
        case PageId::WorkshopMaps: return Tr("Workshop Maps");
        case PageId::RLBot: return Tr("RLBot");
        case PageId::Tracker: return Tr("Tracker");
        case PageId::Overlays: return Tr("Overlays");
        case PageId::InputOverlay: return Tr("Input Overlay");
        case PageId::Miscellaneous: return Tr("Miscellaneous");
        case PageId::Console: return Tr("Console");
        case PageId::Presets: return Tr("Presets");
        case PageId::Updates: return Tr("Updates");
        case PageId::Donations: return Tr("Donate");
        case PageId::Crates: return Tr("Crates");
        case PageId::Launch: return Tr("Launch");
        case PageId::Settings: return Tr("Settings");
        default: return "RocketSwap";
    }
}

const char* PageDescription(PageId page) {
    switch (page) {
        case PageId::Dashboard:
            return Tr("Status of the application and the connected game at a glance.");
        case PageId::ItemSwapping:
            return "Browse one catalogue to spawn inventory items or create visual swaps.";
        case PageId::Spawning:
            return "Add separate painted items to your local Rocket League inventory.";
        case PageId::EquipItems:
            return "Review and remove items currently managed by RocketSwap.";
        case PageId::Titles:
            return "Choose a title and set its colour and glow.";
        case PageId::RankSpoofing:
            return "Choose a local cosmetic rank and skill rating for the Play menu.";
        case PageId::NameSpoofing:
            return "Apply a server-side display name for your next RS launch.";
        case PageId::FakeFriends:
            return "Add local-only Epic friends for Rocket League while RocketSwap is open.";
        case PageId::CustomTextures:
            return "Import local decal, ball and boost HUD texture packs.";
        case PageId::DecalStudio:
            return Tr("Paint and export custom 3D car decals ready for RocketSwap.");
        case PageId::CarColors:
            return "Build custom primary and accent color rows without replacing the stock palette.";
        case PageId::WorkshopMaps:
            return "Find community maps and manage the ones you have installed.";
        case PageId::RLBot:
            return "Play offline matches against community AI bots powered by RLBot.";
        case PageId::Tracker:
            return "Rank, session and match history.";
        case PageId::Overlays:
            return "Configure the in-game overlays and where they appear.";
        case PageId::InputOverlay:
            return "Customize and position a live controller or keyboard input display.";
        case PageId::Miscellaneous:
            return "Additional RocketSwap customization tools.";
        case PageId::Console:
            return "Application events, diagnostics and errors.";
        case PageId::Presets:
            return "Create, share and import complete RocketSwap configurations.";
        case PageId::Updates:
            return "Check your installed version and review available RocketSwap releases.";
        case PageId::Crates:
            return "Win free titles for Rocket League with daily keys and event crates.";
        case PageId::Launch:
            return Tr("Pick a platform and start Rocket League with your configuration.");
        case PageId::Settings:
            return Tr("Rocket League location and application preferences.");
        default:
            return "";
    }
}

namespace {
std::atomic<bool> g_windowAttention{false};
}

void RequestWindowAttention() {
    g_windowAttention.store(true, std::memory_order_release);
}

bool ConsumeWindowAttention() {
    return g_windowAttention.exchange(false, std::memory_order_acq_rel);
}

namespace {
std::atomic<bool> g_openRepair{false};
}

void RequestOpenRepair() {
    g_openRepair.store(true, std::memory_order_release);
}

bool ConsumeOpenRepair() {
    return g_openRepair.exchange(false, std::memory_order_acq_rel);
}

}  // namespace rs::app
