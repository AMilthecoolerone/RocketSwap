#pragma once
#include <array>

namespace rs::ui::plugins {
struct Tool {
    const char* label;
    const char* description;
    const char* aliases = "";
};
// Indices match the feature handlers in MiscellaneousPage::Draw.
inline constexpr std::array tools{
    Tool{"Arena Colors", "Set the colors for the blue and orange teams."},
    Tool{"Car Colors", "Customize your garage color palette."},
    Tool{"Ping Spoof", "Configure ping display and view diagnostics.",
         "latency"},
    Tool{"Profile Pictures", "Set your local profile picture.",
         "avatar pfp"},
    Tool{"Performance", "Configure the FPS and frame-time display.",
         "fps counter frame time"},
    Tool{"Underglow", "Configure underglow and brightness."},
    Tool{"Lobby", "Choose an arena for the main menu.",
         "main menu background"},
    Tool{"Camera", "Adjust extended camera ranges.",
         "fov field of view distance height angle"},
    Tool{"Custom Sounds", "Manage replacement sound effects.",
         "audio sfx"},
    Tool{"Quick Chat", "Set up custom quick chat messages."},
    Tool{"Wheel Camber", "Adjust how your wheels are angled."},
    Tool{"Instant Suite", "Choose what happens after a match.",
         "auto queue requeue automatically queue again enter freeplay return to main menu"},
    Tool{"Custom Cars", "Manage custom car models."},
    Tool{"Wheel Trim", "Customize wheel trim colors."},
    Tool{"Headlights", "Customize your local headlight color."},
    Tool{"Match Map", "Always play matches on your chosen arena."},
    Tool{"Reset Indicator", "Customize the color of your flip reset indicator."},
    Tool{"Demo Smoke", "Hide demolition smoke clouds for clearer visibility."},
    Tool{"Invite by ID", "Send a live in-game party invite to anyone by their Epic ID.",
         "epic invite party"},
    Tool{"Auto GG", "Automatically send 'gg' in chat when a match ends."},
    Tool{"Car Trim", "Customize your car trim/outline color or enable rainbow mode."},
    Tool{"Boost Colors", "Customize your boost color or enable rainbow mode."},
    Tool{"Map Merge", "Play one arena's field inside another arena's surroundings."},
    Tool{"Aerial Trainer", "Match approaching ghost cars mid-air in Freeplay.",
         "ghost cars training"},
};
// Flat display order without section headers (index 5 / Underglow removed).
inline constexpr std::array order{
    0, 1, 20, 21, 3, 10, 12, 13, 14, 16,
    2, 4, 6, 15, 22, 23, 17, 18, 19, 7, 8, 9, 11
};
}  // namespace rs::ui::plugins
