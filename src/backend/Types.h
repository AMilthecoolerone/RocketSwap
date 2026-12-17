// Data model shared between the UI and any future backend.
//
// Deliberately free of Rocket League logic: these are plain values the UI can
// render. When the real systems arrive they populate these same structures, so
// no page has to change.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace rs::backend {

// ---------------------------------------------------------------------------
// Items
// ---------------------------------------------------------------------------

enum class ItemCategory {
    Body,
    Wheels,
    Boost,
    Decal,
    Topper,
    Antenna,
    Trail,
    Explosion,
    Banner,
    PlayerAnthem,
    EngineAudio,
    AvatarBorder,
    Other,
    PaintFinish,
    Crate,
    Blueprint,
    BoostAudio,
    PlayerTitle,
    Currency,
    COUNT_
};

const char* CategoryLabel(ItemCategory category);
const char* CategorySlug(ItemCategory category);

enum class Rarity {
    Common,
    Uncommon,
    Rare,
    VeryRare,
    Import,
    Exotic,
    BlackMarket,
    Limited,
    COUNT_
};

const char* RarityLabel(Rarity rarity);
// Packed 0xRRGGBB accent used by rarity chips.
unsigned int RarityColor(Rarity rarity);

struct Paint {
    std::string id;
    std::string name;
    unsigned int rgb = 0;
    bool none = false;
    int gameId = 0;
    bool experimental = false;
};

struct Item {
    std::string id;
    int productId = 0;         // exact Rocket League catalog ID used by the redirect engine
    std::string name;
    ItemCategory category = ItemCategory::Body;
    Rarity rarity = Rarity::Common;
    std::string series;       // e.g. "Champions Series 3"
    bool paintable = false;
    bool licensed = false;    // licensed content cannot be swapped onto
    std::uint32_t experimentalPaintMask = 0; // Extra paint IDs supported by this product's game asset.
    std::string iconPath;     // relative to the assets root; may be empty
};

// ---------------------------------------------------------------------------
// Loadout
// ---------------------------------------------------------------------------

struct EquippedSlot {
    ItemCategory category = ItemCategory::Body;
    std::string itemId;       // empty means nothing equipped
    std::string paintId;      // empty means unpainted
};

struct Loadout {
    std::string id;
    std::string name;
    bool active = false;
    std::vector<EquippedSlot> slots;
};

struct SpawnedLocalItem {
    int productId = 0;
    std::string instanceId;
    int paintId = 0;
    std::string titleId;
};

inline bool SupportsSpawnPaintId(const Item& item, int gameId) {
    if (gameId == 0) return true;
    if (!item.paintable) return false;
    if (gameId >= 1 && gameId <= 13) return true;
    return gameId >= 14 && gameId <= 18 &&
        (item.experimentalPaintMask & (1u << gameId)) != 0;
}

inline bool SupportsSpawnPaint(const Item& item, const Paint& paint) {
    if (paint.none || paint.gameId == 0) return true;
    if (!paint.experimental && paint.gameId > 13) return false;
    return SupportsSpawnPaintId(item, paint.gameId);
}

// ---------------------------------------------------------------------------
// Titles
// ---------------------------------------------------------------------------

struct TitleColor {
    std::string id;
    std::string name;
    unsigned int rgb = 0;
};

struct Title {
    std::string id;
    std::string text;
    std::string source;       // "Season Reward", "Tournament", "Custom", ...
    std::string colorId;
    std::string glowColorId;
    bool custom = false;
};

struct PreparedTitleSwap {
    std::string sourceId;
    std::string sourceText;
    std::string visualId;
    std::string visualText;
    std::string visualCategory;
    std::string visualColor;
    std::string visualGlow;
};

struct ArenaThemeConfig {
    bool enabled = false;
    std::string name = "Neon Split";
    std::string blueColor = "#00C8FF";
    std::string orangeColor = "#FF2D91";
};

struct PlaylistReskinConfig {
    bool enabled = false;
    int playlistId = 11;
    std::string name = "RocketSwap Doubles";
    std::string description = "Custom local playlist presentation by RocketSwap.";
};

struct ExtendedCameraConfig {
    bool enabled = false;
};

struct MainMenuBackgroundConfig {
    bool enabled = false;
    bool extra = false;
    std::string id = "MMBG_FuturaNight";
};

// ---------------------------------------------------------------------------
// Workshop maps
// ---------------------------------------------------------------------------

struct WorkshopMap {
    std::string id;
    std::string name;
    std::string author;
    std::string description;
    std::string category;     // "Training", "Freeplay", "Obstacle Course", ...
    float sizeMb = 0.0f;
    int subscribers = 0;      // downloads for catalog maps
    float rating = 0.0f;      // average out of 5; 0 when unrated
    int ratingCount = 0;
    std::string updated;      // YYYY-MM-DD for catalog maps, else human readable
    bool installed = false;
    std::string thumbnailPath;
};

struct ArenaVisualOption {
    std::string label;
    std::string file;
};

// ---------------------------------------------------------------------------
struct InstalledWorkshopSlot {
    std::string arenaFile;
    std::string arenaLabel;
    std::string mapId;
    std::string mapName;
    std::string author;
    std::string category;
    std::string thumbnailPath;
    std::string installedSha256;
    std::vector<std::string> dependencies;
    std::int64_t installedAt = 0;
};

struct PendingWorkshopInstall {
    std::string arenaFile;
    std::string arenaLabel;
    std::string mapId;
    std::string mapName;
    std::string author;
    std::string category;
    std::string thumbnailPath;
    std::string stageDir;
    std::string stagedMapFile;
    std::vector<std::string> dependencies;
    std::int64_t queuedAt = 0;
};

struct WorkshopInstallOutcome {
    bool ok = false;
    bool installedLive = false;
    bool queuedForExit = false;
    std::string arenaFile;
    std::string arenaLabel;
    std::string mapName;
    std::string error;
};

struct WorkshopOverlaySettings {
    bool enabled = true;
    int toggleVk = 0x78;  // VK_F9
    bool controllerChordEnabled = true;
    float opacity = 0.96f;
};

enum class WorkshopLaunchPollState {
    Idle,
    Pending,
    Launched,
    BridgeUnavailable
};

struct WorkshopLaunchTicket {
    std::string nonce;
    std::string arenaFile;
    std::string arenaStem;
    std::string arenaLabel;
    std::string mapName;
    std::int64_t requestedAtMs = 0;
};

// Tracker
// ---------------------------------------------------------------------------

struct PlaylistRank {
    std::string playlist;
    std::string tier;         // "Diamond II"
    int division = 1;         // 1..4
    int mmr = 0;
    int mmrDelta = 0;
    int wins = 0;
    int losses = 0;
    int matchesToGo = 0;      // placement matches remaining, 0 when ranked
};

enum class MatchResult { Win, Loss, Draw };

struct MatchRecord {
    std::string playlist;
    MatchResult result = MatchResult::Win;
    std::string score;        // "3 - 1"
    int goals = 0;
    int assists = 0;
    int saves = 0;
    int shots = 0;
    int mmrDelta = 0;
    std::string when;         // "12 min ago"
};

struct SessionSummary {
    int wins = 0;
    int losses = 0;
    int mmrDelta = 0;
    int goals = 0;
    int assists = 0;
    int saves = 0;
    int shots = 0;
    std::string duration;     // "1h 24m"
};

struct LiveTrackerPlayer {
    std::string name;
    std::string primaryId;
    int team = 0;
    int score = 0;
    int goals = 0;
    int assists = 0;
    int saves = 0;
    int shots = 0;
    int touches = 0;
    int demos = 0;
    bool local = false;
};

struct LiveTrackerMatch {
    bool active = false;
    std::string playlist = "Match";
    std::string playerName;
    int playerTeam = 0;
    int blueScore = 0;
    int orangeScore = 0;
    int secondsRemaining = 0;
    bool overtime = false;
    float ballSpeed = 0.0f;
    std::vector<LiveTrackerPlayer> players;
};

// ---------------------------------------------------------------------------
// Overlays
// ---------------------------------------------------------------------------

enum class OverlayKind {
    Mmr,
    BallSpeed,
    MagicRank,
    PeakMmr,
    PlayerPlatforms,
    COUNT_
};

struct OverlayConfig {
    OverlayKind kind = OverlayKind::Mmr;
    std::string name;
    std::string summary;      // one short line, for the card subtitle
    std::string description;  // full sentence, for the card body
    bool enabled = false;
    float opacity = 0.9f;     // 0.2 .. 1.0
    float scale = 1.0f;       // 0.6 .. 1.8
    // Normalised screen position of the overlay's top-left corner: 0 pins it to
    // the left/top edge, 1 to the right/bottom edge. Set by dragging the overlay
    // in the Overlays page; the bridge maps it to an in-game window position.
    float posX = 0.02f;
    float posY = 0.03f;
    int nameplateMode = 2;   // 0=current, 1=peak, 2=both
    int nameplatePeakScope = 0; // 0=current match playlist, 1=highest ranked playlist
};

struct InputOverlayConfig {
    std::string color = "white";
    std::string highlight = "off";
    float opacity = 1.0f;
    float scale = 1.0f;
    float posX = 1.0f;
    float posY = 1.0f;
    bool onlyOverGame = true;
};

// ---------------------------------------------------------------------------
// Launch
// ---------------------------------------------------------------------------

enum class LaunchPlatform { Epic, Steam, Heroic, COUNT_ };

const char* PlatformLabel(LaunchPlatform platform);

struct PlatformStatus {
    LaunchPlatform platform = LaunchPlatform::Epic;
    bool detected = false;
    std::string installPath;
    std::string version;
};

// ---------------------------------------------------------------------------
// Game / application status
// ---------------------------------------------------------------------------

enum class ConnectionState { Ready, Working, Warning, Offline };

struct GameStatus {
    bool installed = false;
    bool running = false;
    std::string version;
    std::string installPath;
    int activeModifications = 0;
    ConnectionState state = ConnectionState::Offline;
};

struct AppliedSwap {
    std::string targetName;
    std::string donorName;
    std::string slot;
    std::string paint;
};

}  // namespace rs::backend
