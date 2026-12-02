#include "backend/WorkshopSlots.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <fstream>
#include <unordered_set>

#include <nlohmann/json.hpp>

#include "backend/LobbyAppearanceChanged.h"
#include "update/UpdateSignature.h"

namespace rs::backend::workshop {
namespace {

using Json = nlohmann::json;

struct ArenaInfo {
    const char* file;
    const char* label;
    bool freeplaySupported;
};

// Exhibition Labs arenas verified in TAGame.upk (MapList.Sets.Exhibition).
// Listed in a clean user-friendly order so the best training slots come first.
constexpr std::array<ArenaInfo, 24> kKnownLabsArenas{{
    {"Labs_Underpass_P.upk", "Underpass", true},
    {"Labs_Utopia_P.upk", "Utopia Retro", true},
    {"Labs_Cosmic_V4_P.upk", "Cosmic", true},
    {"Labs_DoubleGoal_V2_P.upk", "Double Goal", true},
    {"Labs_CirclePillars_P.upk", "Pillars", true},
    {"Labs_Octagon_02_P.upk", "Octagon", true},
    {"Labs_Corridor_P.upk", "Corridor", true},
    {"Labs_Basin_P.upk", "Basin", true},
    {"Labs_Galleon_P.upk", "Galleon", true},
    {"Labs_Galleon_Mast_P.upk", "Galleon (Mast)", true},
    {"Labs_Holyfield_P.upk", "Holyfield", true},
    {"Labs_PillarGlass_P.upk", "Pillars (Glass)", true},
    {"Labs_PillarHeat_P.upk", "Pillars (Heat)", true},
    {"Labs_PillarWings_P.upk", "Pillars (Wings)", true},
    {"Labs_Octagon_B2B_02_P.upk", "Octagon (B2B)", true},
    {"Labs_4v4_Arena15_Blackout_P.upk", "4v4 Blackout", true},
    {"Labs_4v4_Arena15_EuroStadium_Night_P.upk", "4v4 EuroStadium Night", true},
    {"Labs_4v4_Arena15_Retro_P.upk", "4v4 Utopia Retro", true},
    {"Labs_Cosmic_P.upk", "Cosmic (Legacy)", false},
    {"Labs_DoubleGoal_P.upk", "Double Goal (Legacy)", false},
    {"Labs_Holyfield_Space_P.upk", "Loophole (Space)", false},
    {"Labs_Octagon_P.upk", "Octagon (Legacy)", false},
    {"Labs_Octagon_Vent_P.upk", "Octagon (Vent)", false},
    {"Labs_Underpass_v0_p.upk", "Underpass (v0)", false},
}};

std::string LowerAscii(std::string value) {
    for (char& ch : value) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return value;
}

bool SafeSingleFileName(const std::string& name) {
    if (name.empty()) return false;
    if (name.find('/') != std::string::npos || name.find('\\') != std::string::npos) return false;
    if (name == "." || name == "..") return false;
    const std::filesystem::path p = PathFromUtf8(name);
    return !p.empty() && p.filename() == p;
}

bool SafeLabsArenaFile(const std::string& arenaFile) {
    if (!SafeSingleFileName(arenaFile)) return false;
    const std::string low = LowerAscii(arenaFile);
    return low.starts_with("labs_") && low.ends_with(".upk");
}

std::string NormalizeCookedKey(const std::filesystem::path& cooked) {
    if (cooked.empty()) return {};
    std::error_code ec;
    std::filesystem::path norm = std::filesystem::weakly_canonical(cooked, ec);
    if (ec) norm = cooked.lexically_normal();
    std::string text = PathToUtf8(norm);
    while (!text.empty() && (text.back() == '\\' || text.back() == '/')) text.pop_back();
    return LowerAscii(std::move(text));
}

const ArenaInfo* LookupArenaInfo(const std::string& arenaFile) {
    const std::string low = LowerAscii(PathToUtf8(PathFromUtf8(arenaFile).filename()));
    for (const ArenaInfo& info : kKnownLabsArenas) {
        if (LowerAscii(info.file) == low) return &info;
    }
    return nullptr;
}

int ArenaPriority(const std::string& arenaFile) {
    const std::string low = LowerAscii(PathToUtf8(PathFromUtf8(arenaFile).filename()));
    for (size_t i = 0; i < kKnownLabsArenas.size(); ++i) {
        if (LowerAscii(kKnownLabsArenas[i].file) == low) return static_cast<int>(i);
    }
    return static_cast<int>(kKnownLabsArenas.size()) + 100;
}

std::int64_t NowEpochMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::int64_t NowEpochSec() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

bool WriteJsonAtomic(const std::filesystem::path& path, const Json& value, std::string& error) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec) {
        error = "Could not create RocketSwap settings folder: " + ec.message();
        return false;
    }
    const std::filesystem::path tmp = path.wstring() + L".tmp." + std::to_wstring(GetCurrentProcessId());
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "Could not stage settings file.";
            return false;
        }
        const std::string dumped = value.dump(2);
        out.write(dumped.data(), static_cast<std::streamsize>(dumped.size()));
        out.flush();
        if (!out) {
            out.close();
            std::filesystem::remove(tmp, ec);
            error = "Could not write settings file.";
            return false;
        }
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::filesystem::remove(tmp, ec);
        error = "Could not save settings file atomically.";
        return false;
    }
    return true;
}

std::filesystem::path SlotsJsonPath(const std::filesystem::path& stateRoot) {
    const std::filesystem::path root = stateRoot.empty() ? DefaultWorkshopStateRoot() : stateRoot;
    return root.empty() ? std::filesystem::path{} : root / L"installed-slots.json";
}

std::filesystem::path PendingJsonPath(const std::filesystem::path& stateRoot) {
    const std::filesystem::path root = stateRoot.empty() ? DefaultWorkshopStateRoot() : stateRoot;
    return root.empty() ? std::filesystem::path{} : root / L"pending-installs.json";
}

std::filesystem::path OverlaySettingsJsonPath(const std::filesystem::path& profilesRoot) {
    const std::filesystem::path root = profilesRoot.empty() ? DefaultProfilesRoot() : profilesRoot;
    return root.empty() ? std::filesystem::path{} : root / L"workshop-overlay.json";
}

Json SerializeSlots(const std::filesystem::path& cooked,
                    const std::vector<InstalledWorkshopSlot>& slots) {
    Json arr = Json::array();
    for (const InstalledWorkshopSlot& s : slots) {
        arr.push_back(Json{
            {"arena", s.arenaFile},
            {"arenaLabel", s.arenaLabel},
            {"mapId", s.mapId},
            {"mapName", s.mapName},
            {"author", s.author},
            {"category", s.category},
            {"thumbnailPath", s.thumbnailPath},
            {"installedSha256", s.installedSha256},
            {"dependencies", s.dependencies},
            {"installedAt", s.installedAt},
        });
    }
    return Json{
        {"version", 1},
        {"cooked", PathToUtf8(cooked)},
        {"slots", std::move(arr)},
    };
}

std::vector<InstalledWorkshopSlot> ReadRawSlots(const std::filesystem::path& jsonPath,
                                                const std::filesystem::path& cooked,
                                                bool* prunedOut = nullptr) {
    if (prunedOut) *prunedOut = false;
    std::vector<InstalledWorkshopSlot> result;
    if (jsonPath.empty() || !std::filesystem::is_regular_file(jsonPath)) return result;
    try {
        std::ifstream in(jsonPath, std::ios::binary);
        if (!in) return result;
        Json doc;
        in >> doc;
        if (!doc.is_object() || doc.value("version", 0) != 1) return result;
        const std::string savedCooked = doc.value("cooked", std::string{});
        if (!cooked.empty() && !savedCooked.empty() &&
            NormalizeCookedKey(PathFromUtf8(savedCooked)) != NormalizeCookedKey(cooked)) {
            return result;
        }
        const auto it = doc.find("slots");
        if (it == doc.end() || !it->is_array()) return result;
        for (const Json& item : *it) {
            if (!item.is_object()) continue;
            InstalledWorkshopSlot slot;
            slot.arenaFile = item.value("arena", std::string{});
            if (!SafeLabsArenaFile(slot.arenaFile)) {
                if (prunedOut) *prunedOut = true;
                continue;
            }
            slot.arenaLabel = item.value("arenaLabel", ArenaDisplayLabel(slot.arenaFile));
            slot.mapId = item.value("mapId", std::string{});
            slot.mapName = item.value("mapName", std::string{});
            slot.author = item.value("author", std::string{});
            slot.category = item.value("category", std::string{});
            slot.thumbnailPath = item.value("thumbnailPath", std::string{});
            slot.installedSha256 = LowerAscii(item.value("installedSha256", std::string{}));
            slot.installedAt = item.value("installedAt", std::int64_t{0});
            if (const auto depsIt = item.find("dependencies"); depsIt != item.end() && depsIt->is_array()) {
                for (const Json& dep : *depsIt) {
                    if (dep.is_string() && SafeSingleFileName(dep.get<std::string>())) {
                        slot.dependencies.push_back(dep.get<std::string>());
                    }
                }
            }
            if (!cooked.empty()) {
                const std::filesystem::path live = cooked / PathFromUtf8(slot.arenaFile);
                if (!std::filesystem::is_regular_file(live)) {
                    if (prunedOut) *prunedOut = true;
                    continue;
                }
                if (!slot.installedSha256.empty()) {
                    const std::string liveHash = LowerAscii(rs::update::Sha256FileHex(live));
                    if (liveHash != slot.installedSha256) {
                        if (prunedOut) *prunedOut = true;
                        continue;
                    }
                }
            }
            result.push_back(std::move(slot));
        }
    } catch (...) {
        return {};
    }
    return result;
}

Json SerializePending(const std::filesystem::path& cooked,
                      const std::vector<PendingWorkshopInstall>& pending) {
    Json arr = Json::array();
    for (const PendingWorkshopInstall& item : pending) {
        arr.push_back(Json{
            {"arena", item.arenaFile},
            {"arenaLabel", item.arenaLabel},
            {"mapId", item.mapId},
            {"mapName", item.mapName},
            {"author", item.author},
            {"category", item.category},
            {"thumbnailPath", item.thumbnailPath},
            {"stageDir", item.stageDir},
            {"stagedMapFile", item.stagedMapFile},
            {"dependencies", item.dependencies},
            {"queuedAt", item.queuedAt},
        });
    }
    return Json{
        {"version", 1},
        {"cooked", PathToUtf8(cooked)},
        {"pending", std::move(arr)},
    };
}

std::vector<PendingWorkshopInstall> ReadRawPending(const std::filesystem::path& jsonPath,
                                                   const std::filesystem::path& cooked,
                                                   bool validateStageFiles,
                                                   bool* prunedOut = nullptr) {
    if (prunedOut) *prunedOut = false;
    std::vector<PendingWorkshopInstall> result;
    if (jsonPath.empty() || !std::filesystem::is_regular_file(jsonPath)) return result;
    try {
        std::ifstream in(jsonPath, std::ios::binary);
        if (!in) return result;
        Json doc;
        in >> doc;
        if (!doc.is_object() || doc.value("version", 0) != 1) return result;
        const std::string savedCooked = doc.value("cooked", std::string{});
        if (!cooked.empty() && !savedCooked.empty() &&
            NormalizeCookedKey(PathFromUtf8(savedCooked)) != NormalizeCookedKey(cooked)) {
            return result;
        }
        const auto it = doc.find("pending");
        if (it == doc.end() || !it->is_array()) return result;
        for (const Json& elem : *it) {
            if (!elem.is_object()) continue;
            PendingWorkshopInstall item;
            item.arenaFile = elem.value("arena", std::string{});
            item.mapId = elem.value("mapId", std::string{});
            item.stageDir = elem.value("stageDir", std::string{});
            item.stagedMapFile = elem.value("stagedMapFile", std::string{});
            if (!SafeLabsArenaFile(item.arenaFile) || !SafeSingleFileName(item.mapId) ||
                item.stageDir.empty() || !SafeSingleFileName(item.stagedMapFile)) {
                if (prunedOut) *prunedOut = true;
                continue;
            }
            item.arenaLabel = elem.value("arenaLabel", ArenaDisplayLabel(item.arenaFile));
            item.mapName = elem.value("mapName", std::string{});
            item.author = elem.value("author", std::string{});
            item.category = elem.value("category", std::string{});
            item.thumbnailPath = elem.value("thumbnailPath", std::string{});
            item.queuedAt = elem.value("queuedAt", std::int64_t{0});
            if (const auto depsIt = elem.find("dependencies"); depsIt != elem.end() && depsIt->is_array()) {
                for (const Json& dep : *depsIt) {
                    if (dep.is_string() && SafeSingleFileName(dep.get<std::string>())) {
                        item.dependencies.push_back(dep.get<std::string>());
                    }
                }
            }
            if (validateStageFiles) {
                const std::filesystem::path stagedMapPath =
                    PathFromUtf8(item.stageDir) / PathFromUtf8(item.stagedMapFile);
                if (!std::filesystem::is_regular_file(stagedMapPath)) {
                    if (prunedOut) *prunedOut = true;
                    continue;
                }
            }
            result.push_back(std::move(item));
        }
    } catch (...) {
        return {};
    }
    return result;
}

}  // namespace

std::string PathToUtf8(const std::filesystem::path& path) {
    const std::wstring& wide = path.native();
    if (wide.empty()) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                           nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<std::size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), needed,
                        nullptr, nullptr);
    return out;
}

std::filesystem::path PathFromUtf8(const std::string& utf8) {
    if (utf8.empty()) return {};
    const int needed =
        MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring wide(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), needed);
    return std::filesystem::path(std::move(wide));
}

std::filesystem::path DefaultDataRoot() {
    wchar_t local[32768]{};
    const DWORD len = GetEnvironmentVariableW(L"LOCALAPPDATA", local, static_cast<DWORD>(std::size(local)));
    if (len == 0 || len >= std::size(local)) return {};
    return std::filesystem::path(local) / L"RocketSwapRS";
}

std::filesystem::path DefaultWorkshopStateRoot() {
    const auto root = DefaultDataRoot();
    return root.empty() ? std::filesystem::path{} : root / L"Workshop";
}

std::filesystem::path DefaultProfilesRoot() {
    const auto root = DefaultDataRoot();
    return root.empty() ? std::filesystem::path{} : root / L"Profiles";
}

bool FreeplaySupportedArena(const std::string& arenaFile) {
    const ArenaInfo* info = LookupArenaInfo(arenaFile);
    return info != nullptr && info->freeplaySupported;
}

std::string ArenaDisplayLabel(const std::string& arenaFile) {
    if (const ArenaInfo* info = LookupArenaInfo(arenaFile)) {
        return info->label;
    }
    std::string stem = ArenaMapStem(arenaFile);
    if (LowerAscii(stem).starts_with("labs_")) stem = stem.substr(5);
    if (stem.size() >= 2 && (stem.ends_with("_P") || stem.ends_with("_p"))) {
        stem.resize(stem.size() - 2);
    }
    std::replace(stem.begin(), stem.end(), '_', ' ');
    return stem.empty() ? arenaFile : stem;
}

std::string ArenaMapStem(const std::string& arenaFile) {
    std::string file = PathToUtf8(PathFromUtf8(arenaFile).filename());
    if (file.size() >= 4 && LowerAscii(file.substr(file.size() - 4)) == ".upk") {
        file.resize(file.size() - 4);
    }
    return file;
}

void SortArenasForWorkshop(std::vector<std::string>& arenas) {
    std::sort(arenas.begin(), arenas.end(), [](const std::string& left, const std::string& right) {
        const int leftPrio = ArenaPriority(left);
        const int rightPrio = ArenaPriority(right);
        if (leftPrio != rightPrio) return leftPrio < rightPrio;
        return LowerAscii(left) < LowerAscii(right);
    });
}

std::string PickNextAvailableArena(const std::vector<std::string>& arenas,
                                   const std::vector<InstalledWorkshopSlot>& slots,
                                   const std::vector<PendingWorkshopInstall>& pending,
                                   const std::string& preferredArena) {
    auto isOccupied = [&](const std::string& candidate) {
        const std::string low = LowerAscii(candidate);
        if (std::any_of(slots.begin(), slots.end(), [&](const InstalledWorkshopSlot& s) {
                return LowerAscii(s.arenaFile) == low;
            })) {
            return true;
        }
        return std::any_of(pending.begin(), pending.end(), [&](const PendingWorkshopInstall& p) {
            return LowerAscii(p.arenaFile) == low;
        });
    };
    if (!preferredArena.empty()) {
        const std::string lowCur = LowerAscii(preferredArena);
        const bool exists = std::any_of(arenas.begin(), arenas.end(), [&](const std::string& a) {
            return LowerAscii(a) == lowCur;
        });
        if (exists && !isOccupied(preferredArena)) return preferredArena;
    }
    for (const std::string& arena : arenas) {
        if (FreeplaySupportedArena(arena) && !isOccupied(arena)) return arena;
    }
    for (const std::string& arena : arenas) {
        if (!isOccupied(arena)) return arena;
    }
    if (!preferredArena.empty()) return preferredArena;
    return arenas.empty() ? std::string("Labs_Underpass_P.upk") : arenas.front();
}

std::string PickPreferredArena(const std::vector<std::string>& arenas,
                               const std::vector<InstalledWorkshopSlot>& slots,
                               const std::string& current) {
    return PickNextAvailableArena(arenas, slots, {}, current);
}

std::vector<InstalledWorkshopSlot> LoadInstalledSlots(
    const std::filesystem::path& cooked,
    const std::filesystem::path& stateRoot) {
    const std::filesystem::path path = SlotsJsonPath(stateRoot);
    bool pruned = false;
    std::vector<InstalledWorkshopSlot> slots = ReadRawSlots(path, cooked, &pruned);
    if (pruned && !path.empty() && !cooked.empty()) {
        std::string ignored;
        WriteJsonAtomic(path, SerializeSlots(cooked, slots), ignored);
    }
    return slots;
}

bool SaveInstalledSlot(const std::filesystem::path& cooked,
                       const InstalledWorkshopSlot& slot,
                       std::string& error,
                       const std::filesystem::path& stateRoot) {
    error.clear();
    if (!SafeLabsArenaFile(slot.arenaFile)) {
        error = "Choose a valid Labs replacement arena.";
        return false;
    }
    const std::filesystem::path path = SlotsJsonPath(stateRoot);
    if (path.empty()) {
        error = "Windows local app-data folder is unavailable.";
        return false;
    }
    std::vector<InstalledWorkshopSlot> slots = ReadRawSlots(path, cooked);
    InstalledWorkshopSlot normalized = slot;
    if (normalized.arenaLabel.empty()) normalized.arenaLabel = ArenaDisplayLabel(normalized.arenaFile);
    if (normalized.installedAt <= 0) normalized.installedAt = NowEpochSec();
    normalized.installedSha256 = LowerAscii(normalized.installedSha256);

    const std::string targetLow = LowerAscii(normalized.arenaFile);
    bool replaced = false;
    for (InstalledWorkshopSlot& existing : slots) {
        if (LowerAscii(existing.arenaFile) == targetLow) {
            existing = normalized;
            replaced = true;
            break;
        }
    }
    if (!replaced) slots.push_back(std::move(normalized));
    return WriteJsonAtomic(path, SerializeSlots(cooked, slots), error);
}

bool RemoveInstalledSlot(const std::filesystem::path& cooked,
                         const std::string& arenaFile,
                         std::vector<std::string>& unusedDependencies,
                         std::string& error,
                         const std::filesystem::path& stateRoot) {
    unusedDependencies.clear();
    error.clear();
    if (!SafeLabsArenaFile(arenaFile)) {
        error = "Choose a valid Labs replacement arena.";
        return false;
    }
    const std::filesystem::path path = SlotsJsonPath(stateRoot);
    if (path.empty()) return true;

    std::vector<InstalledWorkshopSlot> slots = ReadRawSlots(path, {});
    const std::string targetLow = LowerAscii(arenaFile);
    std::vector<std::string> removedDeps;
    std::vector<InstalledWorkshopSlot> remaining;
    for (InstalledWorkshopSlot& slot : slots) {
        if (LowerAscii(slot.arenaFile) == targetLow) {
            removedDeps.insert(removedDeps.end(), slot.dependencies.begin(), slot.dependencies.end());
        } else {
            remaining.push_back(std::move(slot));
        }
    }

    std::unordered_set<std::string> stillNeeded;
    for (const InstalledWorkshopSlot& slot : remaining) {
        for (const std::string& dep : slot.dependencies) {
            stillNeeded.insert(LowerAscii(dep));
        }
    }
    std::unordered_set<std::string> emitted;
    for (const std::string& dep : removedDeps) {
        const std::string depLow = LowerAscii(dep);
        if (!stillNeeded.contains(depLow) && emitted.insert(depLow).second) {
            unusedDependencies.push_back(dep);
        }
    }
    return WriteJsonAtomic(path, SerializeSlots(cooked, remaining), error);
}

std::vector<PendingWorkshopInstall> LoadPendingInstalls(const std::filesystem::path& cooked,
                                                        const std::filesystem::path& stateRoot) {
    const std::filesystem::path path = PendingJsonPath(stateRoot);
    bool pruned = false;
    std::vector<PendingWorkshopInstall> items = ReadRawPending(path, cooked, true, &pruned);
    if (pruned && !path.empty() && !cooked.empty()) {
        std::string ignored;
        WriteJsonAtomic(path, SerializePending(cooked, items), ignored);
    }
    return items;
}

bool SavePendingInstall(const std::filesystem::path& cooked,
                        const PendingWorkshopInstall& item,
                        std::string& error,
                        const std::filesystem::path& stateRoot) {
    error.clear();
    if (!SafeLabsArenaFile(item.arenaFile)) {
        error = "Choose a valid Labs replacement arena.";
        return false;
    }
    if (!SafeSingleFileName(item.mapId) || item.stageDir.empty() ||
        !SafeSingleFileName(item.stagedMapFile)) {
        error = "Staged Workshop map metadata is invalid.";
        return false;
    }
    const std::filesystem::path path = PendingJsonPath(stateRoot);
    if (path.empty()) {
        error = "Windows local app-data folder is unavailable.";
        return false;
    }
    std::vector<PendingWorkshopInstall> items = ReadRawPending(path, cooked, false);
    PendingWorkshopInstall normalized = item;
    if (normalized.arenaLabel.empty()) normalized.arenaLabel = ArenaDisplayLabel(normalized.arenaFile);
    if (normalized.queuedAt <= 0) normalized.queuedAt = NowEpochSec();

    const std::string arenaLow = LowerAscii(normalized.arenaFile);
    const std::string mapLow = LowerAscii(normalized.mapId);
    std::vector<PendingWorkshopInstall> updated;
    updated.reserve(items.size() + 1);
    for (PendingWorkshopInstall& existing : items) {
        if (LowerAscii(existing.arenaFile) == arenaLow || LowerAscii(existing.mapId) == mapLow) {
            continue;
        }
        updated.push_back(std::move(existing));
    }
    updated.push_back(std::move(normalized));
    return WriteJsonAtomic(path, SerializePending(cooked, updated), error);
}

bool RemovePendingInstall(const std::filesystem::path& cooked,
                          const std::string& mapIdOrArena,
                          std::string& error,
                          const std::filesystem::path& stateRoot) {
    error.clear();
    const std::filesystem::path path = PendingJsonPath(stateRoot);
    if (path.empty() || !std::filesystem::is_regular_file(path)) return true;

    const std::string targetLow = LowerAscii(mapIdOrArena);
    std::vector<PendingWorkshopInstall> items = ReadRawPending(path, cooked, false);
    std::vector<PendingWorkshopInstall> remaining;
    for (PendingWorkshopInstall& existing : items) {
        if (LowerAscii(existing.mapId) == targetLow || LowerAscii(existing.arenaFile) == targetLow) {
            continue;
        }
        remaining.push_back(std::move(existing));
    }
    return WriteJsonAtomic(path, SerializePending(cooked, remaining), error);
}

WorkshopOverlaySettings LoadWorkshopOverlaySettings(const std::filesystem::path& profilesRoot) {
    WorkshopOverlaySettings settings;
    const std::filesystem::path path = OverlaySettingsJsonPath(profilesRoot);
    if (path.empty() || !std::filesystem::is_regular_file(path)) return settings;
    try {
        std::ifstream in(path, std::ios::binary);
        if (!in) return settings;
        Json doc;
        in >> doc;
        if (!doc.is_object()) return settings;
        settings.enabled = doc.value("enabled", settings.enabled);
        const int vk = doc.value("toggleVk", settings.toggleVk);
        if (vk >= 1 && vk <= 254 && vk != VK_LBUTTON && vk != VK_RBUTTON && vk != VK_ESCAPE) {
            settings.toggleVk = vk;
        }
        settings.controllerChordEnabled = doc.value("controllerChordEnabled", settings.controllerChordEnabled);
        settings.opacity = std::clamp(doc.value("opacity", settings.opacity), 0.70f, 1.0f);
    } catch (...) {}
    return settings;
}

bool SaveWorkshopOverlaySettings(const WorkshopOverlaySettings& settings,
                                 std::string& error,
                                 const std::filesystem::path& profilesRoot) {
    error.clear();
    const std::filesystem::path path = OverlaySettingsJsonPath(profilesRoot);
    if (path.empty()) {
        error = "Windows local app-data folder is unavailable.";
        return false;
    }
    const int vk = (settings.toggleVk >= 1 && settings.toggleVk <= 254 &&
                    settings.toggleVk != VK_LBUTTON && settings.toggleVk != VK_RBUTTON &&
                    settings.toggleVk != VK_ESCAPE)
                       ? settings.toggleVk
                       : VK_F9;
    const Json payload{
        {"version", 1},
        {"enabled", settings.enabled},
        {"toggleVk", vk},
        {"controllerChordEnabled", settings.controllerChordEnabled},
        {"opacity", std::clamp(settings.opacity, 0.70f, 1.0f)},
    };
    return WriteJsonAtomic(path, payload, error);
}

std::string WorkshopHotkeyLabel(int vk) {
    if (vk >= VK_F1 && vk <= VK_F24) {
        return "F" + std::to_string(vk - VK_F1 + 1);
    }
    switch (vk) {
        case VK_INSERT: return "Insert";
        case VK_HOME: return "Home";
        case VK_END: return "End";
        case VK_PRIOR: return "Page Up";
        case VK_NEXT: return "Page Down";
        case VK_TAB: return "Tab";
        case VK_OEM_3: return "~ / Grave";
        default: break;
    }
    const UINT scan = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
    wchar_t name[64]{};
    if (scan != 0 && GetKeyNameTextW(static_cast<LONG>(scan << 16), name,
                                     static_cast<int>(std::size(name))) > 0) {
        const int utf8Len = WideCharToMultiByte(CP_UTF8, 0, name, -1, nullptr, 0, nullptr, nullptr);
        if (utf8Len > 1) {
            std::string out(static_cast<std::size_t>(utf8Len - 1), '\0');
            WideCharToMultiByte(CP_UTF8, 0, name, -1, out.data(), utf8Len, nullptr, nullptr);
            return out;
        }
    }
    return "Key " + std::to_string(vk);
}

bool RequestInGameWorkshopLaunch(const std::string& arenaFile,
                                 const std::string& mapName,
                                 WorkshopLaunchTicket& ticket,
                                 std::string& error,
                                 const std::filesystem::path& profilesRoot) {
    error.clear();
    if (!SafeLabsArenaFile(arenaFile) || !FreeplaySupportedArena(arenaFile)) {
        error = "This arena slot does not support direct Freeplay launch.";
        return false;
    }
    const std::filesystem::path root = profilesRoot.empty() ? DefaultProfilesRoot() : profilesRoot;
    if (root.empty()) {
        error = "Windows local app-data folder is unavailable.";
        return false;
    }
    static std::atomic<std::uint64_t> counter{0};
    const std::int64_t nowMs = NowEpochMs();
    const std::uint64_t seq = ++counter;
    ticket = WorkshopLaunchTicket{};
    ticket.nonce = std::to_string(nowMs) + std::to_string(seq % 10000);
    if (ticket.nonce.size() > 24) ticket.nonce.resize(24);
    ticket.arenaFile = arenaFile;
    ticket.arenaStem = ArenaMapStem(arenaFile);
    ticket.arenaLabel = ArenaDisplayLabel(arenaFile);
    ticket.mapName = mapName;
    ticket.requestedAtMs = nowMs;

    std::error_code ec;
    std::filesystem::remove(root / L"workshop-launch-status.json", ec);

    const Json req{
        {"nonce", ticket.nonce},
        {"map", ticket.arenaStem},
        {"label", ticket.mapName},
        {"requestedAtMs", ticket.requestedAtMs},
    };
    if (!WriteJsonAtomic(root / L"workshop-launch-request.json", req, error)) {
        return false;
    }
    NotifyLobbyAppearanceChanged();
    return true;
}

WorkshopLaunchPollState PollInGameWorkshopLaunch(const WorkshopLaunchTicket& ticket,
                                                 std::string& statusMessage,
                                                 const std::filesystem::path& profilesRoot,
                                                 std::int64_t nowMs) {
    statusMessage.clear();
    if (ticket.nonce.empty()) return WorkshopLaunchPollState::Idle;
    const std::filesystem::path root = profilesRoot.empty() ? DefaultProfilesRoot() : profilesRoot;
    if (root.empty()) return WorkshopLaunchPollState::BridgeUnavailable;

    const std::filesystem::path statusPath = root / L"workshop-launch-status.json";
    if (std::filesystem::is_regular_file(statusPath)) {
        try {
            std::ifstream in(statusPath, std::ios::binary);
            Json doc;
            if (in >> doc && doc.is_object() &&
                doc.value("nonce", std::string{}) == ticket.nonce &&
                doc.value("deliveredAtMs", std::int64_t{0}) > 0) {
                statusMessage = "Loading " + ticket.mapName + " in Freeplay (" + ticket.arenaLabel + ").";
                return WorkshopLaunchPollState::Launched;
            }
        } catch (...) {}
    }
    const std::int64_t currentMs = nowMs > 0 ? nowMs : NowEpochMs();
    if (currentMs - ticket.requestedAtMs >= 1600) {
        statusMessage = "Select \"" + ticket.arenaLabel + "\" (" + ticket.arenaStem +
                        ") in Play > Training > Free Play. Rebuild NativeAvatar runtime for instant 1-click travel.";
        return WorkshopLaunchPollState::BridgeUnavailable;
    }
    statusMessage = "Sending Freeplay launch to Rocket League...";
    return WorkshopLaunchPollState::Pending;
}

}  // namespace rs::backend::workshop
