// Backend contracts.
//
// Stage one ships placeholder implementations of every interface below. When
// the real swapping, tracking and launching systems are ported they implement
// these same interfaces and get registered on the hub — no page code changes.
#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "backend/Types.h"

namespace rs::backend {

class IItemCatalog {
public:
    virtual ~IItemCatalog() = default;
    virtual const std::vector<Item>& All() const = 0;
    virtual const std::vector<Paint>& Paints() const = 0;
    virtual const std::vector<Paint>& SpawnPaints() const = 0;
    virtual const Item* Find(const std::string& id) const = 0;
    virtual const Paint* FindPaint(const std::string& id) const = 0;
    virtual const Paint* FindSpawnPaint(const std::string& id) const = 0;
    virtual std::vector<int> DetectOwnedProductIds(std::string& error) const = 0;
};

class ILoadoutService {
public:
    virtual ~ILoadoutService() = default;
    virtual const std::vector<Loadout>& Loadouts() const = 0;
    virtual const Loadout* Active() const = 0;
    virtual void SetActive(const std::string& loadoutId) = 0;
    virtual void Equip(const std::string& loadoutId, ItemCategory category,
                       const std::string& itemId, const std::string& paintId) = 0;
    virtual void Clear(const std::string& loadoutId, ItemCategory category) = 0;
    virtual bool SetCosmeticCredits(int amount) { return false; }
    virtual bool SpawnLocal(const Item& item, const Paint* paint) = 0;
    virtual bool SpawnAllLocal(const std::vector<Item>& items, const std::vector<Paint>& paints,
                               std::size_t& added, std::size_t& skipped) = 0;
    virtual bool SpawnItemVariants(const std::vector<std::pair<Item, int>>& variants,
                                   std::size_t& added, std::size_t& skipped) = 0;
    virtual const std::vector<SpawnedLocalItem>& SpawnedItems() const = 0;
    virtual bool RefreshSpawnedItems() = 0;
    virtual bool RemoveSpawned(const SpawnedLocalItem& item) = 0;
    virtual bool RemoveAllSpawned(std::size_t& removed) = 0;
    virtual bool RemoveAllSpawnedTitles(std::size_t& removed) = 0;
    virtual const std::string& LastError() const = 0;
};

class ITitleCatalog {
public:
    virtual ~ITitleCatalog() = default;
    virtual const std::vector<Title>& All() const = 0;
    virtual const std::vector<TitleColor>& Colors() const = 0;
    virtual const TitleColor* FindColor(const std::string& id) const = 0;
    virtual std::string EquippedTitleId() const = 0;
    // Live local inventory delivery. Empty result means acknowledged delivery.
    virtual std::string SpawnTitle(const std::string& titleId) = 0;
    virtual std::string SpawnCustomTitle(const std::string& text, const std::string& color, const std::string& glow) = 0;
    virtual void RefreshCustomTitles() = 0;
    virtual std::string SpawnAllTitles(std::size_t& added, std::size_t& skipped) = 0;
    virtual std::vector<std::string> DetectOwnedTitleIds(std::string& error) const = 0;
    virtual void SetEquippedTitle(const std::string& titleId) = 0;
    virtual const std::vector<PreparedTitleSwap>& PreparedSwaps() const = 0;
    virtual bool RevertPreparedSwap(const std::string& sourceId) = 0;
    virtual bool RevertAllPreparedSwaps() = 0;
    virtual bool PrepareSwap(const Title& target, const Title& visual,
                             const std::string& visualText,
                             const std::string& colorId,
                             const std::string& glowId) = 0;
    virtual const ArenaThemeConfig& ArenaTheme() const = 0;
    virtual const PlaylistReskinConfig& PlaylistReskin() const = 0;
    virtual const ExtendedCameraConfig& ExtendedCamera() const = 0;
    virtual const MainMenuBackgroundConfig& MainMenuBackground() const = 0;
    virtual bool SetArenaTheme(const ArenaThemeConfig& config) = 0;
    // Clears the persisted arena-theme "enabled" flag without touching the live
    // title proxy. Used when RocketSwap reverts the on-disk TAGame.upk patch on
    // close so the page state and the game file stay consistent.
    virtual void MarkArenaThemeReverted() = 0;
    virtual bool SetPlaylistReskin(const PlaylistReskinConfig& config) = 0;
    virtual bool SetExtendedCamera(const ExtendedCameraConfig& config) = 0;
    virtual bool SetMainMenuBackground(const MainMenuBackgroundConfig& config) = 0;
    virtual bool StartPreparedProxy() = 0;
    virtual std::pair<bool, std::string> FixItemsAndTitles() = 0;
    virtual bool StopPreparedProxy() = 0;
    virtual const std::string& LastError() const = 0;
};

class IWorkshopCatalog {
public:
    virtual ~IWorkshopCatalog() = default;
    virtual const std::vector<WorkshopMap>& All() const = 0;
    virtual void SetInstalled(const std::string& mapId, bool installed) = 0;
    virtual std::vector<std::string> Arenas(const std::string& cooked) = 0;
    virtual std::vector<InstalledWorkshopSlot> InstalledSlots(const std::string&) { return {}; }
    virtual std::vector<PendingWorkshopInstall> PendingInstalls(const std::string&) { return {}; }
    virtual void SyncInstalled(const std::string&) {}
    virtual bool Install(const std::string& mapId, const std::string& cooked,
                         const std::string& arena) = 0;
    virtual bool QueueDownload(const std::string&, const std::string&,
                               const std::string& = {}, PendingWorkshopInstall* = nullptr) {
        return false;
    }
    virtual WorkshopInstallOutcome DownloadAndInstall(const std::string&, const std::string&,
                                                      const std::string& = {}) {
        return {};
    }
    virtual bool InstallPending(const std::string&, int* = nullptr) { return true; }
    virtual bool Restore(const std::string& cooked, const std::string& arena) = 0;
    virtual bool RestoreAll(const std::string&) { return false; }
    virtual bool RestoreArenaVisuals(const std::string& cooked) = 0;
    virtual bool ArenaVisualActive(const std::string& cooked) const = 0;
    virtual std::vector<ArenaVisualOption> MenuBackgrounds(const std::string& cooked) = 0;
    virtual bool ApplyMenuBackground(const std::string& cooked, const std::string& backgroundFile) = 0;
    virtual bool RestoreMenuBackground(const std::string& cooked) = 0;
    virtual bool MenuBackgroundActive(const std::string& cooked) const = 0;
      virtual bool OpenFolder(const std::string& cooked) = 0;
      virtual const std::string& LastError() const = 0;
      virtual std::string OperationStatus() const = 0;
};

class ITrackerService {
public:
    virtual ~ITrackerService() = default;
    virtual bool Enabled() const = 0;
    virtual void SetEnabled(bool enabled) = 0;
    virtual const std::vector<PlaylistRank>& Playlists() const = 0;
    virtual const std::vector<MatchRecord>& RecentMatches() const = 0;
    virtual const SessionSummary& Session() const = 0;
    virtual const LiveTrackerMatch& Live() const = 0;
    // True when the data shown is demonstration content rather than a real
    // account. The UI must label it as such.
    virtual bool IsPlaceholder() const = 0;
};

class IOverlayService {
public:
    virtual ~IOverlayService() = default;
    virtual std::vector<OverlayConfig>& Overlays() = 0;
    virtual const std::vector<OverlayConfig>& Overlays() const = 0;
};

class ILaunchService {
public:
    virtual ~ILaunchService() = default;
    virtual const std::vector<PlatformStatus>& Platforms() const = 0;
    virtual LaunchPlatform Preferred() const = 0;
    virtual void SetPreferred(LaunchPlatform platform) = 0;
    virtual void Refresh() = 0;
    virtual bool JoyToKeyInstalled() const = 0;
    virtual bool JoyToKeyEnabled() const = 0;
    virtual void SetJoyToKeyEnabled(bool enabled) = 0;
    virtual bool RestartJoyToKey() = 0;
    virtual bool Launch(LaunchPlatform platform, const std::string& arguments) = 0;
    virtual bool RestoreIntroBranding() = 0;
    virtual bool RestoreMenuAdvertisement() = 0;
    virtual const std::string& LastError() const = 0;
};

class IGameStatusService {
public:
    virtual ~IGameStatusService() = default;
    // A snapshot: Refresh() may run on a background thread (launch preparation)
    // while the UI and error reports read the status.
    virtual GameStatus Status() const = 0;
    virtual void Refresh() = 0;
};

class IItemSwapService {
public:
    virtual ~IItemSwapService() = default;
    virtual bool Apply(const Item& target, const Item& donor, const Paint& paint,
                       const std::string& boostColorHex = {}) = 0;
    virtual bool RestoreAll() = 0;
    // Restore Rocket League's original packages without forgetting the user's
    // equipped swap selections.
    virtual bool RestoreSessionFiles() = 0;
    // Reinstall the saved equipped selections immediately before an RS launch.
    virtual bool ApplyEquipped() = 0;
    // Check exact product IDs, paint and installed package hashes before launch.
    virtual bool VerifyEquipped() = 0;
    virtual bool Revert(const AppliedSwap& swap) = 0;
    // When RocketSwap closes during a running match the game has the edited
    // packages open. A detached cleanup helper waits for that process to end,
    // then restores the verified originals before another launch can occur.
    virtual bool RestoreWhenGameCloses() = 0;
    virtual int ActiveCount() const = 0;
    virtual std::vector<AppliedSwap> Active() const = 0;
    virtual std::string LastError() const = 0;
};

// On-screen controller / keyboard+mouse input overlay, rendered by a standalone
// helper process so it can float over Rocket League. Mode: 0 Xbox, 1 PS4, 2 PS5,
// 3 Keyboard+Mouse.
class IInputOverlayService {
public:
    virtual ~IInputOverlayService() = default;
    virtual void Start(int mode) = 0;
    virtual void Stop() = 0;
    virtual bool IsRunning() = 0;
    virtual int CurrentMode() const = 0;
    virtual InputOverlayConfig Config(int mode) const = 0;
    virtual void SetConfig(int mode, const InputOverlayConfig& config) = 0;
};

// ---------------------------------------------------------------------------
// Aggregate handed to every page.
// ---------------------------------------------------------------------------

struct ServiceHub {
    IItemCatalog* items = nullptr;
    ILoadoutService* loadouts = nullptr;
    ITitleCatalog* titles = nullptr;
    IWorkshopCatalog* workshop = nullptr;
    ITrackerService* tracker = nullptr;
    IOverlayService* overlays = nullptr;
    ILaunchService* launch = nullptr;
    IGameStatusService* game = nullptr;
    IItemSwapService* swaps = nullptr;
    IInputOverlayService* inputOverlay = nullptr;
};

// Builds a hub backed entirely by placeholder data. Ownership stays with the
// returned object; destroying it invalidates the hub.
class PlaceholderBackend {
public:
    PlaceholderBackend();
    ~PlaceholderBackend();
    PlaceholderBackend(const PlaceholderBackend&) = delete;
    PlaceholderBackend& operator=(const PlaceholderBackend&) = delete;

    ServiceHub hub();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace rs::backend
