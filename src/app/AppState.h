// Application state.
//
// Everything the user can change from the interface lives here: the current
// page, preferences, and each page's filters and selection. Pages themselves
// are stateless drawers, which keeps them easy to reason about and means a
// future settings file only has to serialise this one struct.
#pragma once

#include <string>
#include <vector>

#include "backend/Types.h"
#include "ui/theme/Theme.h"

namespace rs::app {

enum class PageId {
    Dashboard,
    ItemSwapping,
    Spawning,
    EquipItems,
    Titles,
    RankSpoofing,
    NameSpoofing,
    FakeFriends,
    CustomTextures,
    DecalStudio,
    CarColors,
    WorkshopMaps,
    RLBot,
    Tracker,
    Overlays,
    InputOverlay,
    Miscellaneous,
    Console,
    Presets,
    Updates,
    Launch,
    Settings,
    SeasonRewards,
    Donations,
    COUNT_
};

// ---------------------------------------------------------------------------
// Preferences
// ---------------------------------------------------------------------------

struct Preferences {
    // Four authored dark presets share the same component system; arbitrary
    // accent/surface editing stays disabled so contrast remains intentional.
    std::string accentId = "lavender";
    std::string customFontPath;
    theme::Surface surface = theme::Surface::Midnight;
    int uiScaleIndex = 1;  // 0: 90%, 1: 100%, 2: 110%, 3: 125%
    int languageIndex = 0;
    int animatedBackground = 3;  // persisted index in AnimatedBackgroundNames()
    int newYearBackground = 4;  // seasonal choice, independent of the usual page background
    bool reduceMotion = false;
    bool showTooltips = true;
    bool confirmDestructive = true;
    bool minimiseToTray = false;
    bool launchOnStartup = false;
    bool discordRichPresence = false;
    bool automaticCertificateRemoval = false;
    bool sidebarCollapsed = false;
    bool ownedInventorySynced = false;

    float ScaleFactor() const;
};

// ---------------------------------------------------------------------------
// Per-page state
// ---------------------------------------------------------------------------

struct ItemSwappingState {
    std::string search;
    int categoryTab = 0;   // 0 = All, then one per ItemCategory
    int rarityFilter = 0;  // 0 = Any
    int sortIndex = 0;
    int viewMode = 0;      // 0 = grid, 1 = list
    bool paintableOnly = false;
    bool hideLicensed = false;
    bool ownedOnly = false;
    std::vector<int> ownedProductIds;
    int page = 0;
    std::string selectedItemId;
    std::string replacementItemId;
    bool choosingReplacement = false;
    bool choosingSpawn = false;
    std::string paintId = "none";
    bool alphaBoostCustomColor = false;
    std::string alphaBoostColorHex = "#F7A829";
};

struct EquipState {
    std::string loadoutId = "primary";
    backend::ItemCategory focusedSlot = backend::ItemCategory::Body;
    std::string search;
    int activeSwapCategory = 0;
    std::string inventorySearch;
    int inventoryCategory = 0;
    int inventoryRarity = 0;
    int inventoryPage = 0;
    std::string inventoryItemId;
    std::string inventoryPaintId = "none";
};

struct TitlesState {
    int activeTab = 0;
    std::string search;
    int sourceFilter = 0;
    bool ownedOnly = false;
    std::vector<std::string> ownedTitleIds;
    std::string selectedTitleId;
    std::string targetTitleId;
    bool choosingVisual = false;
    std::string colorId = "cobalt";
    std::string glowColorId = "sky";
    std::string customText;
    std::string customColorHex = "#FFFFFF";
    std::string customGlowHex = "#000000";
};

struct WorkshopState {
    std::string search;
    int categoryFilter = 0;
    int sortIndex = 0;
    int page = 0;
    std::string selectedMapId;
    std::string replacementArena = "Labs_Underpass_P.upk";
};

struct TrackerState {
    int viewIndex = 0;
    int playlistIndex = 0;
    int rangeIndex = 1;  // Session / Today / 7 days
};

struct OverlaysState {
    int selectedIndex = 0;
};

struct MiscState {
    int sectionIndex = 0;
};

struct LaunchState {
    bool closeRequested = false;
    bool closing = false;
    backend::LaunchPlatform platform = backend::LaunchPlatform::Epic;
    bool applyModifications = true;
    bool startOverlays = false;
    bool closeToTrayOnLaunch = false;
    int windowModeIndex = 0;
    std::string extraArguments;
};

struct SettingsState {
    int sectionIndex = 0;
    bool folderSetupOpen = false;
    bool autoStartRepair = false;
};

// ---------------------------------------------------------------------------

struct AppState {
    PageId page = PageId::Dashboard;
    bool inventoryLaunchPromptSeen = false;
    bool inventoryGameSeenRunning = false;
    std::string availableUpdateVersion;

    Preferences preferences;

    ItemSwappingState itemSwapping;
    EquipState equip;
    TitlesState titles;
    WorkshopState workshop;
    TrackerState tracker;
    OverlaysState overlays;
    MiscState misc;
    LaunchState launch;
    SettingsState settings;

    void Navigate(PageId next);
};

const char* PageTitle(PageId page);
const char* PageDescription(PageId page);

// Signals the main application loop to restore and bring RocketSwap to the
// foreground (for example, when a launch fails while the user is tabbed out).
void RequestWindowAttention();
bool ConsumeWindowAttention();
void RequestOpenRepair();
bool ConsumeOpenRepair();

}  // namespace rs::app
