#pragma once
#include <array>
#include <string_view>

namespace rs::backend {
struct LobbyBackground { const char* id; const char* label; };
// MENU_Main_p in build 260918: these choices have BOTH a scene setup link
// and a level-streaming link. Enum presence and a BG package alone aren't enough.
inline constexpr std::array<LobbyBackground, 10> LobbyBackgrounds = {{
    {"MMBG_EuroDusk", "Mannfield (Dusk)"},
    {"MMBG_AquaGrass", "Aquadome (Grass)"},
    {"MMBG_BeachNightGrass", "Salty Shores (Night, Grass)"},
    {"MMBG_Woods", "Forbidden Temple (Day)"},
    {"MMBG_TokyoArcade", "Neo Tokyo (Arcade)"},
    {"MMBG_FutureUtopia", "Futura Garden (Day)"},
    {"MMBG_Anniversary", "Champions Field (Anniversary)"},
    {"MMBG_Mall", "Mall"},
    {"MMBG_Paris", "Paris (Dusk)"},
    {"MMBG_FuturaNight", "Futura Garden (Night)"},
}};
inline bool SupportedLobbyBackground(std::string_view id, bool = false) {
    for (const auto& arena : LobbyBackgrounds) if (id == arena.id) return true;
    return false;
}
}
