#pragma once
#include <array>

namespace rs::ui::plugins {
enum class ToolCategory { Visuals = 1, Gameplay = 2, Utility = 3 };
struct Tool {
    const char* label;
    const char* description;
    ToolCategory category;
    const char* aliases = "";
};
// Indices match the feature handlers in MiscellaneousPage::Draw.
inline constexpr std::array tools{
    Tool{"Arena Colors", "Set the colors for the blue and orange teams.", ToolCategory::Visuals},
    Tool{"Car Colors", "Customize your garage color palette.", ToolCategory::Visuals},
    Tool{"Ping Spoof", "Configure ping display and view diagnostics.", ToolCategory::Utility,
         "latency"},
    Tool{"Profile Pictures", "Set your local profile picture.", ToolCategory::Visuals,
         "avatar pfp"},
    Tool{"Performance", "Configure the FPS and frame-time display.", ToolCategory::Utility,
         "fps counter frame time"},
    Tool{"Underglow", "Configure underglow and brightness.", ToolCategory::Visuals},
    Tool{"Lobby", "Choose an arena for the main menu.", ToolCategory::Visuals,
         "main menu background"},
    Tool{"Camera", "Adjust extended camera ranges.", ToolCategory::Gameplay,
         "fov field of view distance height angle"},
    Tool{"Custom Sounds", "Manage replacement sound effects.", ToolCategory::Utility,
         "audio sfx"},
    Tool{"Quick Chat", "Set up custom quick chat messages.", ToolCategory::Utility},
    Tool{"Wheel Camber", "Adjust how your wheels are angled.", ToolCategory::Visuals},
    Tool{"Instant Suite", "Choose what happens after a match.", ToolCategory::Gameplay,
         "auto queue requeue automatically queue again enter freeplay return to main menu"},
    Tool{"Custom Cars", "Manage custom car models.", ToolCategory::Visuals},
    Tool{"Wheel Trim", "Customize wheel trim colors.", ToolCategory::Visuals},
    Tool{"Headlights", "Customize your local headlight color.", ToolCategory::Visuals},
    Tool{"Match Map", "Always play matches on your chosen arena.", ToolCategory::Gameplay},
    Tool{"Reset Indicator", "Customize the color of your flip reset indicator.", ToolCategory::Gameplay},
    Tool{"Demo Smoke", "Hide demolition smoke clouds for clearer visibility.", ToolCategory::Gameplay},
    Tool{"Invite by ID", "Send a live in-game party invite to anyone by their Epic ID.", ToolCategory::Utility,
         "epic invite party"},
    Tool{"Auto GG", "Automatically send 'gg' in chat when a match ends.", ToolCategory::Gameplay},
    Tool{"Car Trim", "Customize your car trim/outline color or enable rainbow mode.", ToolCategory::Visuals},
    Tool{"Boost Colors", "Customize your boost color or enable rainbow mode.", ToolCategory::Visuals},
    Tool{"Map Merge", "Play one arena's field inside another arena's surroundings.", ToolCategory::Gameplay},
    Tool{"Aerial Trainer", "Match approaching ghost cars mid-air in Freeplay.", ToolCategory::Gameplay,
         "ghost cars training"},
    Tool{"Fake Credits", "Experimental: toggle client-side Credits and Tournament Credits for Item Shop and Tournament Cups.", ToolCategory::Utility},
    Tool{"Fake Drops", "Spawn and remove client-side Drops that can be opened in-game.", ToolCategory::Utility},
};
// Flat display order without section headers (index 5 / Underglow removed).
inline constexpr std::array order{
    0, 1, 20, 21, 3, 10, 12, 13, 14, 16,
    2, 4, 6, 15, 22, 23, 17, 18, 19, 7, 8, 9, 11, 24, 25
};
}  // namespace rs::ui::plugins
