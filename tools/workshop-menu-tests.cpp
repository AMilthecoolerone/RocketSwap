#include "backend/WorkshopSlots.h"
#include "update/UpdateSignature.h"

#include <windows.h>

#include <cassert>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace fs = std::filesystem;

namespace {

void WriteFileBytes(const fs::path& path, const std::string& content) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    assert(out.good());
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    assert(out.good());
}

}  // namespace

int main() {
    namespace ws = rs::backend::workshop;

    const fs::path root =
        fs::temp_directory_path() / ("rocketswap-workshop-menu-test-" + std::to_string(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(root, ec);
    assert(fs::create_directories(root, ec));

    const fs::path cooked = root / "CookedPCConsole";
    const fs::path stateRoot = root / "Workshop";
    const fs::path profilesRoot = root / "Profiles";
    assert(fs::create_directories(cooked, ec));
    assert(fs::create_directories(stateRoot, ec));
    assert(fs::create_directories(profilesRoot, ec));

    // 1. Freeplay arena table and labels
    const std::vector<std::string> expectedExhibition = {
        "Labs_Underpass_P.upk",
        "Labs_Utopia_P.upk",
        "Labs_Cosmic_V4_P.upk",
        "Labs_DoubleGoal_V2_P.upk",
        "Labs_CirclePillars_P.upk",
        "Labs_Octagon_02_P.upk",
        "Labs_Corridor_P.upk",
        "Labs_Basin_P.upk",
        "Labs_Galleon_P.upk",
        "Labs_Galleon_Mast_P.upk",
        "Labs_Holyfield_P.upk",
        "Labs_PillarGlass_P.upk",
        "Labs_PillarHeat_P.upk",
        "Labs_PillarWings_P.upk",
        "Labs_Octagon_B2B_02_P.upk",
        "Labs_4v4_Arena15_Blackout_P.upk",
        "Labs_4v4_Arena15_EuroStadium_Night_P.upk",
        "Labs_4v4_Arena15_Retro_P.upk",
    };
    for (const std::string& arena : expectedExhibition) {
        assert(ws::FreeplaySupportedArena(arena));
    }
    assert(!ws::FreeplaySupportedArena("Labs_Cosmic_P.upk"));
    assert(!ws::FreeplaySupportedArena("Labs_Underpass_v0_p.upk"));
    assert(!ws::FreeplaySupportedArena("Park_P.upk"));
    assert(ws::ArenaDisplayLabel("Labs_Underpass_P.upk") == "Underpass");
    assert(ws::ArenaMapStem("Labs_Underpass_P.upk") == "Labs_Underpass_P");

    // 2. Arena sorting & next-free slot selection
    std::vector<std::string> arenas = {
        "Labs_Cosmic_P.upk",
        "Labs_Utopia_P.upk",
        "Labs_Underpass_P.upk",
    };
    ws::SortArenasForWorkshop(arenas);
    assert(arenas[0] == "Labs_Underpass_P.upk");
    assert(arenas[1] == "Labs_Utopia_P.upk");
    assert(arenas[2] == "Labs_Cosmic_P.upk");

    std::vector<rs::backend::InstalledWorkshopSlot> slots;
    assert(ws::PickPreferredArena(arenas, slots, "") == "Labs_Underpass_P.upk");
    assert(ws::PickPreferredArena(arenas, slots, "Labs_Utopia_P.upk") == "Labs_Utopia_P.upk");

    // 3. Multi-slot persistence, dependency refcounting, and stale hash pruning
    const fs::path slot1File = cooked / "Labs_Underpass_P.upk";
    const fs::path slot2File = cooked / "Labs_Utopia_P.upk";
    WriteFileBytes(slot1File, "UNDERPASS_WORKSHOP_BYTES");
    WriteFileBytes(slot2File, "UTOPIA_WORKSHOP_BYTES");

    const std::string sha1 = rs::update::Sha256FileHex(slot1File);
    const std::string sha2 = rs::update::Sha256FileHex(slot2File);
    assert(!sha1.empty() && !sha2.empty());

    std::string error;
    rs::backend::InstalledWorkshopSlot badSlot;
    badSlot.arenaFile = "../evil.upk";
    badSlot.mapName = "Evil";
    assert(!ws::SaveInstalledSlot(cooked, badSlot, error, stateRoot));

    rs::backend::InstalledWorkshopSlot s1;
    s1.arenaFile = "Labs_Underpass_P.upk";
    s1.mapId = "map1";
    s1.mapName = "Neon Rings";
    s1.author = "Lethamyr";
    s1.category = "Rings";
    s1.installedSha256 = sha1;
    s1.dependencies = {"SharedTex.upk", "UnderpassDep.upk"};
    assert(ws::SaveInstalledSlot(cooked, s1, error, stateRoot));

    rs::backend::InstalledWorkshopSlot s2;
    s2.arenaFile = "Labs_Utopia_P.upk";
    s2.mapId = "map2";
    s2.mapName = "Dribble 2 Overhaul";
    s2.author = "dribble";
    s2.category = "Dribble";
    s2.installedSha256 = sha2;
    s2.dependencies = {"SharedTex.upk"};
    assert(ws::SaveInstalledSlot(cooked, s2, error, stateRoot));

    slots = ws::LoadInstalledSlots(cooked, stateRoot);
    assert(slots.size() == 2);
    assert(ws::PickPreferredArena(arenas, slots, "Labs_Underpass_P.upk") == "Labs_Cosmic_P.upk");

    std::vector<std::string> unusedDeps;
    assert(ws::RemoveInstalledSlot(cooked, "Labs_Underpass_P.upk", unusedDeps, error, stateRoot));
    assert(unusedDeps.size() == 1 && unusedDeps[0] == "UnderpassDep.upk");
    slots = ws::LoadInstalledSlots(cooked, stateRoot);
    assert(slots.size() == 1 && slots[0].arenaFile == "Labs_Utopia_P.upk");

    // Tampering live slot2 bytes should auto-prune it on load.
    WriteFileBytes(slot2File, "STOCK_RESTORED_BYTES");
    slots = ws::LoadInstalledSlots(cooked, stateRoot);
    assert(slots.empty());

    // 4. Overlay settings persistence and hotkey labels
    assert(ws::WorkshopHotkeyLabel(VK_F9) == "F9");
    assert(ws::WorkshopHotkeyLabel(VK_INSERT) == "Insert");
    rs::backend::WorkshopOverlaySettings settings;
    settings.enabled = false;
    settings.toggleVk = VK_F10;
    settings.controllerChordEnabled = false;
    settings.opacity = 0.84f;
    assert(ws::SaveWorkshopOverlaySettings(settings, error, profilesRoot));
    const auto reloaded = ws::LoadWorkshopOverlaySettings(profilesRoot);
    assert(!reloaded.enabled);
    assert(reloaded.toggleVk == VK_F10);
    assert(!reloaded.controllerChordEnabled);
    assert(std::abs(reloaded.opacity - 0.84f) < 0.02f);

    // 5. Launch request + poll state machine (Pending / BridgeUnavailable / Launched)
    rs::backend::WorkshopLaunchTicket ticket;
    assert(!ws::RequestInGameWorkshopLaunch("Labs_Cosmic_P.upk", "Legacy", ticket, error, profilesRoot));
    assert(ws::RequestInGameWorkshopLaunch("Labs_Underpass_P.upk", "Neon Rings", ticket, error, profilesRoot));
    assert(!ticket.nonce.empty());
    assert(ticket.arenaStem == "Labs_Underpass_P");
    assert(fs::is_regular_file(profilesRoot / "workshop-launch-request.json"));

    std::string statusMsg;
    assert(ws::PollInGameWorkshopLaunch(ticket, statusMsg, profilesRoot, ticket.requestedAtMs + 100) ==
           rs::backend::WorkshopLaunchPollState::Pending);
    assert(ws::PollInGameWorkshopLaunch(ticket, statusMsg, profilesRoot, ticket.requestedAtMs + 2500) ==
           rs::backend::WorkshopLaunchPollState::BridgeUnavailable);
    assert(statusMsg.find("Underpass") != std::string::npos);

    WriteFileBytes(profilesRoot / "workshop-launch-status.json",
                   nlohmann::json{{"nonce", ticket.nonce},
                                  {"map", ticket.arenaStem},
                                  {"deliveredAtMs", ticket.requestedAtMs + 50}}
                       .dump());
    assert(ws::PollInGameWorkshopLaunch(ticket, statusMsg, profilesRoot, ticket.requestedAtMs + 200) ==
           rs::backend::WorkshopLaunchPollState::Launched);
    assert(statusMsg.find("Neon Rings") != std::string::npos);

    // 6. Pending download queue persistence, PickNextAvailableArena, and missing-stage pruning
    const fs::path stage1 = stateRoot / "staged" / "map300";
    const fs::path stage2 = stateRoot / "staged" / "map301";
    WriteFileBytes(stage1 / "rings.upk", "RINGS_STAGED_BYTES");
    WriteFileBytes(stage2 / "dribble.udk", "DRIBBLE_STAGED_BYTES");

    rs::backend::PendingWorkshopInstall badPending;
    badPending.arenaFile = "Labs_Underpass_P.upk";
    badPending.mapId = "../bad";
    badPending.stageDir = ws::PathToUtf8(stage1);
    badPending.stagedMapFile = "rings.upk";
    assert(!ws::SavePendingInstall(cooked, badPending, error, stateRoot));

    rs::backend::PendingWorkshopInstall p1;
    p1.arenaFile = "Labs_Underpass_P.upk";
    p1.mapId = "300";
    p1.mapName = "Lava Rings";
    p1.stageDir = ws::PathToUtf8(stage1);
    p1.stagedMapFile = "rings.upk";
    p1.dependencies = {"SharedTex.upk"};
    assert(ws::SavePendingInstall(cooked, p1, error, stateRoot));

    rs::backend::PendingWorkshopInstall p2;
    p2.arenaFile = "Labs_Utopia_P.upk";
    p2.mapId = "301";
    p2.mapName = "Aim Training";
    p2.stageDir = ws::PathToUtf8(stage2);
    p2.stagedMapFile = "dribble.udk";
    assert(ws::SavePendingInstall(cooked, p2, error, stateRoot));

    auto loadedPending = ws::LoadPendingInstalls(cooked, stateRoot);
    assert(loadedPending.size() == 2);

    // Next available arena excludes both installed slots and pending installs.
    std::vector<rs::backend::InstalledWorkshopSlot> oneInstalled{s1};
    std::vector<rs::backend::PendingWorkshopInstall> onePending{p2};
    assert(ws::PickNextAvailableArena(arenas, oneInstalled, onePending) == "Labs_Cosmic_P.upk");

    // Deleting staged map file prunes stale entry cleanly on load.
    fs::remove(stage1 / "rings.upk", ec);
    loadedPending = ws::LoadPendingInstalls(cooked, stateRoot);
    assert(loadedPending.size() == 1 && loadedPending[0].mapId == "301");

    assert(ws::RemovePendingInstall(cooked, "301", error, stateRoot));
    loadedPending = ws::LoadPendingInstalls(cooked, stateRoot);
    assert(loadedPending.empty());

    fs::remove_all(root, ec);
    std::cout << "Workshop menu slot, pending queue, overlay settings, and Freeplay launch contracts passed.\n";
    return 0;
}
