#pragma once
#include <array>
#include <string_view>

namespace rs::backend {
struct LobbyBackground { const char* id; const char* label; };
// All 32 EMainMenuBackground arenas wired live via MENU_Main_p.upk streaming links.
inline constexpr std::array<LobbyBackground, 32> LobbyBackgrounds = {{
    {"MMBG_EuroDusk", "Mannfield (Dusk)"},
    {"MMBG_ParisSnowy", "Mannfield (Snowy)"},
    {"MMBG_AquaGrass", "AquaDome (Salty Shallows)"},
    {"MMBG_Beach", "Salty Shores (Day)"},
    {"MMBG_Beach_Night", "Salty Shores (Night)"},
    {"MMBG_BeachNightGrass", "Salty Shores (Salty Fest)"},
    {"MMBG_Woods", "Drift Woods (Day)"},
    {"MMBG_WoodsNight", "Drift Woods (Night)"},
    {"MMBG_China", "Forbidden Temple"},
    {"MMBG_FireAndIce", "Forbidden Temple (Fire & Ice)"},
    {"MMBG_TokyoArcade", "Neo Tokyo (Arcade)"},
    {"MMBG_TokyoHax", "Neo Tokyo (Hacked)"},
    {"MMBG_TokyoToon", "Neo Tokyo (Comic)"},
    {"MMBG_FutureUtopia", "Futura Garden (Day)"},
    {"MMBG_FuturaNight", "Futura Garden (Night)"},
    {"MMBG_Anniversary", "DFH Stadium (10th Anniversary)"},
    {"MMBG_Circuit", "DFH Stadium (Circuit)"},
    {"MMBG_Mall", "The Block (Mall)"},
    {"MMBG_Paris", "Estadio Vida (Dusk)"},
    {"MMBG_Vida", "Futura Dusk (Vida)"},
    {"MMBG_Outlaw", "Deadeye Canyon"},
    {"MMBG_Oasis", "Deadeye Canyon (Oasis)"},
    {"MMBG_UtopiaLux", "Utopia Coliseum (Gilded)"},
    {"MMBG_UtopiaSnow", "Utopia Coliseum (Snowy)"},
    {"MMBG_ParkDay", "Beckwith Park (Day)"},
    {"MMBG_ParkSnowy", "Beckwith Park (Snowy)"},
    {"MMBG_Halloween", "Farmstead (Spooky)"},
    {"MMBG_HauntedStation", "Urban Central (Haunted)"},
    {"MMBG_Music", "Neon Fields"},
    {"MMBG_Arc", "Starbase ARC"},
    {"MMBG_Street", "Sovereign Heights"},
    {"MMBG_ThrowbackHockey", "Throwback Stadium (Snowy)"},
}};
inline constexpr std::array<LobbyBackground, 0> UnavailableLobbyBackgrounds = {{}};
inline bool SupportedLobbyBackground(std::string_view id, bool = false) {
    for (const auto& arena : LobbyBackgrounds) if (id == arena.id) return true;
    return false;
}
}
