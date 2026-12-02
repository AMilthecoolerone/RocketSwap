#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "backend/Types.h"

namespace rs::backend::workshop {

// UTF-8 <-> std::filesystem::path conversion helpers (C++20 /Zc:char8_t safe).
std::string PathToUtf8(const std::filesystem::path& path);
std::filesystem::path PathFromUtf8(const std::string& utf8);

// Returns the RocketSwap data root (%LOCALAPPDATA%\RocketSwapRS) or empty if unavailable.
std::filesystem::path DefaultDataRoot();

// Returns the Workshop slot-tracking state folder (%LOCALAPPDATA%\RocketSwapRS\Workshop).
std::filesystem::path DefaultWorkshopStateRoot();

// Returns the Profiles folder (%LOCALAPPDATA%\RocketSwapRS\Profiles).
std::filesystem::path DefaultProfilesRoot();

// True if |arenaFile| is one of the Labs arenas present in Rocket League's
// Freeplay Exhibition map list (MapList.Sets.Exhibition).
bool FreeplaySupportedArena(const std::string& arenaFile);

// Friendly in-game display name for a Labs arena (e.g. "Labs_Underpass_P.upk" -> "Underpass").
std::string ArenaDisplayLabel(const std::string& arenaFile);

// Package stem without ".upk" (e.g. "Labs_Underpass_P.upk" -> "Labs_Underpass_P").
std::string ArenaMapStem(const std::string& arenaFile);

// Sorts arenas with Freeplay-supported Exhibition arenas first, prioritized in user-friendly order.
void SortArenasForWorkshop(std::vector<std::string>& arenas);

// Chooses an arena from |arenas|: keeps |current| if valid and unoccupied, otherwise
// selects the first unoccupied Freeplay-supported arena (falling back to any free arena or |current|).
std::string PickPreferredArena(const std::vector<std::string>& arenas,
                               const std::vector<InstalledWorkshopSlot>& slots,
                               const std::string& current);

// Chooses the next arena not occupied by either |slots| or |pending| installs.
std::string PickNextAvailableArena(const std::vector<std::string>& arenas,
                                   const std::vector<InstalledWorkshopSlot>& slots,
                                   const std::vector<PendingWorkshopInstall>& pending,
                                   const std::string& preferredArena = {});

// Loads persisted pre-installed slots, validating against |cooked| when non-empty.
// Stale slots (missing live package, restored to backup, or SHA-256 mismatch) are pruned cleanly.
std::vector<InstalledWorkshopSlot> LoadInstalledSlots(
    const std::filesystem::path& cooked,
    const std::filesystem::path& stateRoot = {});

// Inserts or updates |slot| in installed-slots.json atomically.
bool SaveInstalledSlot(const std::filesystem::path& cooked,
                       const InstalledWorkshopSlot& slot,
                       std::string& error,
                       const std::filesystem::path& stateRoot = {});

// Removes the entry for |arenaFile| from installed-slots.json and returns any dependency
// filenames that were added for that slot and are no longer used by any remaining slot.
bool RemoveInstalledSlot(const std::filesystem::path& cooked,
                         const std::string& arenaFile,
                         std::vector<std::string>& unusedDependencies,
                         std::string& error,
                         const std::filesystem::path& stateRoot = {});

// Loads queued Workshop installs (%LOCALAPPDATA%\RocketSwapRS\Workshop\pending-installs.json),
// pruning entries whose staged map package no longer exists on disk.
std::vector<PendingWorkshopInstall> LoadPendingInstalls(
    const std::filesystem::path& cooked,
    const std::filesystem::path& stateRoot = {});

// Inserts or updates |item| in pending-installs.json atomically (replacing any entry for the same
// mapId or arenaFile).
bool SavePendingInstall(const std::filesystem::path& cooked,
                        const PendingWorkshopInstall& item,
                        std::string& error,
                        const std::filesystem::path& stateRoot = {});

// Removes queued entries matching |mapIdOrArena| from pending-installs.json atomically.
bool RemovePendingInstall(const std::filesystem::path& cooked,
                          const std::string& mapIdOrArena,
                          std::string& error,
                          const std::filesystem::path& stateRoot = {});

// Loads and saves the hotkey/overlay preferences (%LOCALAPPDATA%\RocketSwapRS\Profiles\workshop-overlay.json).
WorkshopOverlaySettings LoadWorkshopOverlaySettings(const std::filesystem::path& profilesRoot = {});
bool SaveWorkshopOverlaySettings(const WorkshopOverlaySettings& settings,
                                 std::string& error,
                                 const std::filesystem::path& profilesRoot = {});

// Human-readable key label for an overlay hotkey virtual-key code (e.g. VK_F9 -> "F9").
std::string WorkshopHotkeyLabel(int vk);

// Writes a one-shot Freeplay launch request for the live game bridge and pulses
// Local\RocketSwapLobbyAppearanceV4 so an updated NativeAvatar bridge receives it immediately.
bool RequestInGameWorkshopLaunch(const std::string& arenaFile,
                                 const std::string& mapName,
                                 WorkshopLaunchTicket& ticket,
                                 std::string& error,
                                 const std::filesystem::path& profilesRoot = {});

// Polls workshop-launch-status.json for confirmation of |ticket|.
WorkshopLaunchPollState PollInGameWorkshopLaunch(const WorkshopLaunchTicket& ticket,
                                                 std::string& statusMessage,
                                                 const std::filesystem::path& profilesRoot = {},
                                                 std::int64_t nowMs = 0);

}  // namespace rs::backend::workshop
