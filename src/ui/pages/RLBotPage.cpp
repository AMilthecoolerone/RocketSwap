#include "ui/pages/RLBotPage.h"

#include "app/platform/TextureStore.h"
#include "backend/Appearance.h"
#include "backend/CarColors.h"
#include "backend/CustomCars.h"
#include "backend/LaunchSupport.h"
#include "backend/MatchMap.h"
#include "backend/NativeAvatar.h"
#include "backend/NativeUnderglow.h"
#include "backend/WheelTrim.h"
#include "ui/ConsoleLog.h"
#include "ui/components/Button.h"
#include "ui/components/Checkbox.h"
#include "ui/components/Dropdown.h"
#include "ui/components/PageHeader.h"
#include "ui/components/Panel.h"
#include "ui/components/SearchField.h"
#include "ui/components/StatusBadge.h"
#include "ui/components/Toast.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Icons.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"
#include "update/GameKeys.h"

#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shobjidl.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <filesystem>

namespace rs::ui {
namespace {

constexpr ImU32 kBlueAccent = IM_COL32(59, 158, 255, 255);
constexpr ImU32 kBlueBg = IM_COL32(30, 74, 138, 42);
constexpr ImU32 kBlueBgHot = IM_COL32(45, 118, 224, 78);
constexpr ImU32 kBlueBorder = IM_COL32(59, 158, 255, 115);

constexpr ImU32 kOrangeAccent = IM_COL32(255, 146, 56, 255);
constexpr ImU32 kOrangeBg = IM_COL32(142, 70, 22, 42);
constexpr ImU32 kOrangeBgHot = IM_COL32(230, 118, 34, 78);
constexpr ImU32 kOrangeBorder = IM_COL32(255, 146, 56, 115);

std::string PathToUtf8(const std::filesystem::path& p) {
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::string Lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool ContainsCI(const std::string& hay, const std::string& needle) {
    if (needle.empty()) return true;
    return Lower(hay).find(Lower(needle)) != std::string::npos;
}

bool HasTagLike(const backend::RLBotBotEntry& bot, const char* needle) {
    for (const auto& t : bot.tags) {
        if (ContainsCI(t, needle)) return true;
    }
    return false;
}

bool MatchesBotFilter(const backend::RLBotBotEntry& bot, const std::string& q, int filterTab) {
    if (filterTab == 1) return false;  // Built-in only
    if (filterTab == 2 && !bot.isCustom) return false;  // Custom only
    if (filterTab == 3 && !HasTagLike(bot, "1v1")) return false;
    if (filterTab == 4 && !(HasTagLike(bot, "team") || HasTagLike(bot, "2v2") || HasTagLike(bot, "3v3"))) return false;
    if (filterTab == 5 && !(HasTagLike(bot, "meme") || HasTagLike(bot, "goalie") || HasTagLike(bot, "heatseeker") ||
                            HasTagLike(bot, "hoops") || HasTagLike(bot, "dropshot") || HasTagLike(bot, "snowday"))) return false;
    if (q.empty()) return true;
    if (ContainsCI(bot.name, q) || ContainsCI(bot.developer, q) ||
        ContainsCI(bot.description, q) || ContainsCI(bot.language, q)) {
        return true;
    }
    for (const auto& tag : bot.tags) {
        if (ContainsCI(tag, q)) return true;
    }
    return false;
}

void OpenUrl(const wchar_t* url) {
    const auto r = reinterpret_cast<INT_PTR>(
        ShellExecuteW(nullptr, L"open", url, nullptr, nullptr, SW_SHOWNORMAL));
    if (r <= 32) PushToast(ToastTone::Error, "Browser", "Could not open the link in your browser.");
}

bool PickBotTomlFile(std::filesystem::path& outPath) {
    wchar_t buf[32768]{};
    OPENFILENAMEW ofn{sizeof(ofn)};
    ofn.hwndOwner = GetActiveWindow();
    ofn.lpstrFile = buf;
    ofn.nMaxFile = 32768;
    ofn.lpstrTitle = L"Select an RLBot v5 bot.toml file";
    ofn.lpstrFilter = L"RLBot bot config (bot.toml; *.toml)\0*.toml\0All Files (*.*)\0*.*\0\0";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return false;
    outPath = std::filesystem::path(buf);
    return true;
}

bool PickBotFolder(std::filesystem::path& outPath) {
    const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool didInit = SUCCEEDED(hrInit);
    bool picked = false;
    IFileOpenDialog* dlg = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) && dlg) {
        DWORD opts = 0;
        if (SUCCEEDED(dlg->GetOptions(&opts))) {
            dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        }
        dlg->SetTitle(L"Select a folder containing custom RLBot v5 bots");
        if (SUCCEEDED(dlg->Show(GetActiveWindow()))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dlg->GetResult(&item)) && item) {
                PWSTR pszPath = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) && pszPath) {
                    outPath = std::filesystem::path(pszPath);
                    picked = true;
                    CoTaskMemFree(pszPath);
                }
                item->Release();
            }
        }
        dlg->Release();
    }
    if (didInit) CoUninitialize();
    return picked;
}

ImU32 AccentForName(const std::string& name) {
    static constexpr ImU32 kSwatches[] = {
        IM_COL32(24, 199, 192, 255),
        IM_COL32(99, 102, 241, 255),
        IM_COL32(236, 72, 153, 255),
        IM_COL32(59, 158, 255, 255),
        IM_COL32(245, 158, 11, 255),
        IM_COL32(16, 185, 129, 255),
        IM_COL32(168, 85, 247, 255),
    };
    uint32_t h = 2166136261u;
    for (unsigned char c : name) { h ^= c; h *= 16777619u; }
    return kSwatches[h % (sizeof(kSwatches) / sizeof(kSwatches[0]))];
}

std::string Monogram(const std::string& name) {
    std::string out;
    for (size_t i = 0; i < name.size() && out.size() < 2; ++i) {
        const unsigned char c = static_cast<unsigned char>(name[i]);
        if (c >= 33 && c <= 126 && (out.empty() || std::isalnum(c))) {
            out.push_back(static_cast<char>(std::toupper(c)));
        }
    }
    return out.empty() ? "?" : out;
}

void DrawBotAvatar(ImDrawList* dl, const ImRect& box, PageContext& context,
                   backend::RLBotPlayerKind kind, const std::string& name,
                   const std::filesystem::path& logoPath, float rounding) {
    const auto& c = theme::C();
    dl->AddRectFilled(box.Min, box.Max, c.surfaceInset, rounding);

    if (kind == backend::RLBotPlayerKind::CustomBot && !logoPath.empty() && context.textures) {
        const auto tex = context.textures->Get(PathToUtf8(logoPath));
        if (tex.valid()) {
            draw::ImageCover(dl, tex.id, tex.size, box, rounding);
            draw::RectOutline(dl, box, IM_COL32(255, 255, 255, 34), rounding, 1.0f);
            return;
        }
    }

    if (kind == backend::RLBotPlayerKind::Human) {
        dl->AddRectFilled(box.Min, box.Max, IM_COL32(24, 199, 192, 48), rounding);
        draw::RectOutline(dl, box, IM_COL32(24, 199, 192, 160), rounding, 1.2f);
        icons::Draw(dl, icons::Icon::User, box.GetCenter(), box.GetHeight() * 0.56f, IM_COL32(125, 240, 232, 255));
        return;
    }

    if (kind == backend::RLBotPlayerKind::PsyonixBot) {
        dl->AddRectFilled(box.Min, box.Max, IM_COL32(139, 92, 246, 52), rounding);
        draw::RectOutline(dl, box, IM_COL32(167, 139, 250, 160), rounding, 1.2f);
        icons::Draw(dl, icons::Icon::Star, box.GetCenter(), box.GetHeight() * 0.56f, IM_COL32(196, 181, 253, 255));
        return;
    }

    const ImU32 tint = AccentForName(name);
    const ImU32 bg = (tint & 0x00FFFFFFu) | (54u << 24);
    const ImU32 bd = (tint & 0x00FFFFFFu) | (150u << 24);
    dl->AddRectFilled(box.Min, box.Max, bg, rounding);
    draw::RectOutline(dl, box, bd, rounding, 1.0f);
    const std::string mono = Monogram(name);
    draw::TextIn(dl, type::Role::BodyStrong, box, tint, mono.c_str(), draw::Align::Center);
}

struct EnumOption {
    const char* label;
    const char* value;
};

const std::vector<EnumOption>& GameModes() {
    static const std::vector<EnumOption> k = {
        {"Soccar", "Soccar"}, {"Hoops", "Hoops"}, {"Dropshot", "Dropshot"},
        {"Snowday", "Snowday"}, {"Rumble", "Rumble"}, {"Heatseeker", "Heatseeker"},
        {"Gridiron", "Gridiron"},
    };
    return k;
}
const std::vector<EnumOption>& MatchLengths() {
    static const std::vector<EnumOption> k = {
        {"5 Minutes", "FiveMinutes"}, {"10 Minutes", "TenMinutes"},
        {"20 Minutes", "TwentyMinutes"}, {"Unlimited", "Unlimited"},
    };
    return k;
}
const std::vector<EnumOption>& BoostAmounts() {
    static const std::vector<EnumOption> k = {
        {"Default", "NormalBoost"}, {"Unlimited", "UnlimitedBoost"},
        {"Recharge (Slow)", "SlowRecharge"}, {"Recharge (Fast)", "RapidRecharge"},
        {"No Boost", "NoBoost"},
    };
    return k;
}
const std::vector<EnumOption>& GameSpeeds() {
    static const std::vector<EnumOption> k = {
        {"Default", "Default"}, {"Slo-Mo", "SloMo"}, {"Time Warp", "TimeWarp"},
    };
    return k;
}
const std::vector<EnumOption>& BallTypes() {
    static const std::vector<EnumOption> k = {
        {"Default", "Default"}, {"Cube", "Cube"}, {"Puck", "Puck"},
        {"Basketball", "Basketball"}, {"Beachball", "Beachball"},
    };
    return k;
}
const std::vector<EnumOption>& Gravities() {
    static const std::vector<EnumOption> k = {
        {"Default", "Default"}, {"Low", "Low"}, {"High", "High"},
        {"Super High", "SuperHigh"}, {"Reverse", "Reverse"},
    };
    return k;
}

std::vector<std::string> LabelsOf(const std::vector<EnumOption>& opts) {
    std::vector<std::string> out;
    out.reserve(opts.size());
    for (const auto& o : opts) out.emplace_back(o.label);
    return out;
}

std::vector<std::string> MapLabels() {
    std::vector<std::string> out;
    for (const auto& m : backend::RLBotMaps()) out.emplace_back(m.label);
    return out;
}

std::pair<bool, std::string> PrepareCosmeticsForRLBot(const backend::ServiceHub& hub,
                                                      const std::filesystem::path& assets) {
    if (!hub.game || !hub.swaps || !hub.titles) {
        return {false, "RocketSwap services are unavailable."};
    }
    if (const auto keys = update::EnsureGameKeys(assets); !keys.ok) {
        return {false, keys.message};
    }
    hub.game->Refresh();
    const auto game = hub.game->Status();
    if (game.running) return {false, "Close Rocket League before starting a new RLBot match with cosmetics."};
    if (!game.installed || game.installPath.empty()) {
        return {false, "Rocket League's folder was not found. Select it in Settings first."};
    }
    if (!hub.titles->StartPreparedProxy()) return {false, hub.titles->LastError()};

    const auto gameRoot = std::filesystem::u8path(game.installPath);
    auto rollback = [&] {
        hub.titles->StopPreparedProxy();
        hub.swaps->RestoreSessionFiles();
        backend::RestoreCustomCars(assets);
        backend::RestoreMatchMap(assets, gameRoot);
        backend::RestoreAppearance(assets);
        backend::RestoreWheelTrim(assets);
        backend::RestoreCarColors(game.installPath, assets);
        backend::RestoreNativeUnderglow(assets, gameRoot);
        backend::RestoreRuntimeSession();
    };

    if (!hub.swaps->RestoreSessionFiles()) { rollback(); return {false, hub.swaps->LastError()}; }
    if (auto r = backend::RestoreCustomCars(assets); !r.first) { rollback(); return r; }
    if (auto r = backend::RestoreMatchMap(assets, gameRoot); !r.first) { rollback(); return r; }
    if (auto r = backend::RestoreAppearance(assets); !r.first) { rollback(); return r; }
    if (auto r = backend::RestoreWheelTrim(assets); !r.first) { rollback(); return r; }
    if (auto r = backend::RestoreCarColors(game.installPath, assets); !r.first) { rollback(); return r; }
    if (auto r = backend::RestoreNativeUnderglow(assets, gameRoot); !r.first) { rollback(); return r; }

    if (auto r = backend::PrepareNativeUnderglow(gameRoot, assets); !r.first) { rollback(); return r; }
    if (auto r = backend::PrepareCarColors(game.installPath, assets); !r.first) { rollback(); return r; }
    if (auto r = backend::PrepareWheelTrim(gameRoot, assets); !r.first) { rollback(); return r; }
    if (auto r = backend::PrepareAppearance(gameRoot, assets); !r.first) { rollback(); return r; }
    if (auto r = backend::PrepareCustomCars(gameRoot, assets); !r.first) { rollback(); return r; }
    if (auto r = backend::PrepareMatchMap(gameRoot, assets); !r.first) { rollback(); return r; }
    if (!hub.swaps->ApplyEquipped()) {
        const auto err = hub.swaps->LastError();
        rollback();
        return {false, "Items and titles could not be prepared: " + err};
    }
    auto session = backend::PrepareRuntimeSession();
    if (!session.first) { rollback(); return session; }
    return {true, {}};
}

struct BuiltinCard {
    const char* name;
    const char* sub;
    backend::RLBotPlayerKind kind;
    backend::RLBotPsyonixSkill skill;
};

const std::vector<BuiltinCard>& BuiltinCards() {
    static const std::vector<BuiltinCard> k = {
        {"Human", "Local player", backend::RLBotPlayerKind::Human, backend::RLBotPsyonixSkill::AllStar},
        {"Psyonix All-Star", "Built-in bot", backend::RLBotPlayerKind::PsyonixBot, backend::RLBotPsyonixSkill::AllStar},
        {"Psyonix Pro", "Built-in bot", backend::RLBotPlayerKind::PsyonixBot, backend::RLBotPsyonixSkill::Pro},
        {"Psyonix Rookie", "Built-in bot", backend::RLBotPlayerKind::PsyonixBot, backend::RLBotPsyonixSkill::Rookie},
    };
    return k;
}

}  // namespace

RLBotPage::RLBotPage() {
    roster_.push_back({backend::RLBotPlayerKind::Human, 0, "Human", "Local player", {}, {}, backend::RLBotPsyonixSkill::AllStar});
    roster_.push_back({backend::RLBotPlayerKind::PsyonixBot, 1, "Psyonix All-Star", "Built-in bot", {}, {}, backend::RLBotPsyonixSkill::AllStar});
}

RLBotPage::~RLBotPage() {
    cancelDownload_.store(true);
    if (task_.valid()) {
        try { task_.wait(); } catch (...) {}
    }
}

void RLBotPage::RefreshDiscovery() {
    serverInstalled_ = !backend::FindRLBotServerExecutable().empty();
    customPaths_ = backend::LoadCustomRLBotPaths();
    bots_ = backend::DiscoverInstalledBots();
}

void RLBotPage::BeginInstallServer() {
    if (busy_) return;
    busy_ = true;
    busyKind_ = "server";
    statusBanner_.clear();
    statusError_ = false;
    {
        std::lock_guard lock(progressMutex_);
        progress_ = {0.0f, "Downloading RLBotServer " + std::string(backend::kRLBotServerVersion) + "..."};
    }
    task_ = std::async(std::launch::async, [this]() -> std::pair<bool, std::string> {
        std::filesystem::path exe;
        std::string err;
        const bool ok = backend::DownloadRLBotServer(exe, err, [this](const backend::RLBotProgress& p) {
            std::lock_guard lock(progressMutex_);
            progress_ = p;
        });
        return ok ? std::make_pair(true, std::string("RLBot Engine ") + backend::kRLBotServerVersion + " installed and verified.")
                  : std::make_pair(false, err);
    });
}

void RLBotPage::BeginDownloadBotPack() {
    if (busy_) return;
    busy_ = true;
    busyKind_ = "botpack";
    cancelDownload_.store(false);
    statusBanner_.clear();
    statusError_ = false;
    {
        std::lock_guard lock(progressMutex_);
        progress_ = {0.0f, "Checking latest official RLBotPack..."};
    }
    task_ = std::async(std::launch::async, [this]() -> std::pair<bool, std::string> {
        std::string err;
        const bool ok = backend::DownloadOfficialBotPack(
            err,
            [this](const backend::RLBotProgress& p) {
                std::lock_guard lock(progressMutex_);
                progress_ = p;
            },
            &cancelDownload_);
        return ok ? std::make_pair(true, std::string("Official RLBotPack installed."))
                  : std::make_pair(false, err);
    });
}

void RLBotPage::BeginStartMatch(PageContext& context) {
    if (busy_) return;
    if (roster_.empty()) {
        PushToast(ToastTone::Warning, "RLBot", "Drag or add at least one player or bot to a team first.");
        return;
    }
    if (!serverInstalled_) {
        PushToast(ToastTone::Warning, "RLBot", "Install the RLBot Engine first.");
        return;
    }

    backend::RLBotMatchConfig cfg;
    cfg.launcher = launcherIndex_ == 1 ? "Steam" : "Epic";
    const auto& maps = backend::RLBotMaps();
    cfg.gameMapUpk = maps[static_cast<size_t>(std::clamp(mapIndex_, 0, static_cast<int>(maps.size()) - 1))].upk;
    cfg.gameMode = GameModes()[static_cast<size_t>(std::clamp(modeIndex_, 0, static_cast<int>(GameModes().size()) - 1))].value;
    cfg.matchLength = MatchLengths()[static_cast<size_t>(std::clamp(lengthIndex_, 0, static_cast<int>(MatchLengths().size()) - 1))].value;
    cfg.boostAmount = BoostAmounts()[static_cast<size_t>(std::clamp(boostIndex_, 0, static_cast<int>(BoostAmounts().size()) - 1))].value;
    cfg.gameSpeed = GameSpeeds()[static_cast<size_t>(std::clamp(speedIndex_, 0, static_cast<int>(GameSpeeds().size()) - 1))].value;
    cfg.ballType = BallTypes()[static_cast<size_t>(std::clamp(ballTypeIndex_, 0, static_cast<int>(BallTypes().size()) - 1))].value;
    cfg.gravity = Gravities()[static_cast<size_t>(std::clamp(gravityIndex_, 0, static_cast<int>(Gravities().size()) - 1))].value;
    cfg.skipReplays = skipReplays_;
    cfg.instantStart = instantStart_;
    cfg.freeplay = freeplay_;
    cfg.players = roster_;

    const bool withMods = applyCosmetics_;
    const auto hub = context.services;
    const auto assets = std::filesystem::u8path(context.assetsDir);

    busy_ = true;
    busyKind_ = "start";
    statusBanner_.clear();
    statusError_ = false;
    {
        std::lock_guard lock(progressMutex_);
        progress_ = {0.2f, withMods ? "Preparing RocketSwap mods & starting RLBot..." : "Starting RLBot match..."};
    }

    task_ = std::async(std::launch::async, [cfg, withMods, hub, assets]() -> std::pair<bool, std::string> {
        if (withMods) {
            const auto prep = PrepareCosmeticsForRLBot(hub, assets);
            if (!prep.first) return prep;
        }
        std::string err;
        if (!backend::RLBotRunner::Instance().StartMatch(cfg, err)) {
            return {false, err};
        }
        return {true, "RLBot match started! Rocket League is launching in offline bot mode."};
    });
}

void RLBotPage::BeginStopMatch() {
    if (busy_) return;
    busy_ = true;
    busyKind_ = "stop";
    {
        std::lock_guard lock(progressMutex_);
        progress_ = {0.5f, "Stopping RLBot match..."};
    }
    task_ = std::async(std::launch::async, []() -> std::pair<bool, std::string> {
        std::string err;
        const bool ok = backend::RLBotRunner::Instance().StopMatch(err);
        return ok ? std::make_pair(true, std::string("RLBot match stopped."))
                  : std::make_pair(false, err);
    });
}

void RLBotPage::Draw(const ImRect& content, PageContext& context) {
    if (!initialized_) {
        initialized_ = true;
        if (context.services.launch) {
            launcherIndex_ = context.services.launch->Preferred() == backend::LaunchPlatform::Steam ? 1 : 0;
        }
        RefreshDiscovery();
    }

    if (busy_ && task_.valid() &&
        task_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        std::pair<bool, std::string> res;
        try {
            res = task_.get();
        } catch (const std::exception& ex) {
            res = {false, ex.what()};
        } catch (...) {
            res = {false, "An unexpected error occurred in RLBot."};
        }
        busy_ = false;
        statusError_ = !res.first;
        statusBanner_ = res.second;
        if (res.first) {
            PushToast(ToastTone::Success, "RLBot", res.second);
            LogInfo("RLBot", res.second);
        } else {
            PushToast(ToastTone::Error, "RLBot", res.second);
            LogError("RLBot", res.second);
        }
        if (busyKind_ == "server" || busyKind_ == "botpack") RefreshDiscovery();
        busyKind_.clear();
    }

    const auto& c = theme::C();
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    const bool serverRunning = backend::RLBotRunner::Instance().IsServerRunning();
    const ImVec2 mouse = ImGui::GetIO().MousePos;

    // Update drag threshold
    if (drag_.pressed && !drag_.dragging) {
        const float dx = mouse.x - drag_.pressPos.x;
        const float dy = mouse.y - drag_.pressPos.y;
        if (dx * dx + dy * dy >= 36.0f) drag_.dragging = true;
    }

    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##rlbotScroll", content.GetSize())) {
        EndScrollArea();
        return;
    }

    ImRect area = PageColumn(content.GetWidth(), 1160.0f * scale);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // =========================================================================
    // 1. HEADER & ENGINE / BOTPACK TOOLBAR
    // =========================================================================
    PageHeader(TakeTop(area, PageHeaderHeight(
                   "Drag bots onto Blue or Orange, pick your arena, and start an offline match.",
                   area.GetWidth())),
               "RLBot",
               "Drag bots onto Blue or Orange, pick your arena, and start an offline match.");
    SkipTop(area, m.lg);

    const float btnH = ButtonHeight(ButtonSize::Medium);
    const float smBtnH = ButtonHeight(ButtonSize::Small);
    backend::RLBotProgress curProg;
    {
        std::lock_guard lock(progressMutex_);
        curProg = progress_;
    }

    const float barH = m.lg * 2 + smBtnH +
                       (busy_ ? (m.sm + type::LineHeight(type::Role::Caption) + 8.0f * scale) : 0.0f) +
                       (statusBanner_.empty() ? 0.0f : (m.sm + type::LineHeight(type::Role::Caption)));
    ImRect statusBar = TakeTop(area, barH);
    Surface(statusBar, SurfaceLevel::Raised, m.radiusLg);
    draw::RectOutline(dl, statusBar, serverInstalled_ ? c.borderSubtle : c.accentBorder, m.radiusLg);
    ImRect sb = Inset(statusBar, m.lg);
    ImRect sbRow = TakeTop(sb, smBtnH);

    BadgeOptions engBadge;
    engBadge.dot = true;
    engBadge.tone = serverRunning ? BadgeTone::Success : (serverInstalled_ ? BadgeTone::Accent : BadgeTone::Warning);
    const char* engText = serverRunning ? "RLBot Live" : (serverInstalled_ ? "Engine v5.0.1 Ready" : "Engine Missing");
    const float w1 = BadgeWidth(engText, engBadge);
    StatusBadgeIn(ImRect(sbRow.Min.x, sbRow.Min.y, sbRow.Min.x + w1, sbRow.Max.y), engText, engBadge);

    BadgeOptions botBadge;
    botBadge.tone = bots_.empty() ? BadgeTone::Neutral : BadgeTone::Info;
    const std::string botText = std::to_string(bots_.size()) + (bots_.size() == 1 ? " community bot" : " community bots");
    const float w2 = BadgeWidth(botText.c_str(), botBadge);
    StatusBadgeIn(ImRect(sbRow.Min.x + w1 + m.sm, sbRow.Min.y, sbRow.Min.x + w1 + m.sm + w2, sbRow.Max.y),
                  botText.c_str(), botBadge);

    float rx = sbRow.Max.x;
    auto rightAction = [&](const char* id, const char* lbl, ButtonVariant var, icons::Icon ic, bool dis) -> bool {
        ButtonOptions o;
        o.variant = var;
        o.size = ButtonSize::Small;
        o.leadingIcon = ic;
        o.disabled = dis;
        const float w = ButtonWidth(lbl, o);
        ImRect r(rx - w, sbRow.Min.y, rx, sbRow.Max.y);
        rx -= (w + m.xs);
        return Button(id, r, lbl, o);
    };
    if (rightAction("##rlbotRefresh", "Refresh", ButtonVariant::Ghost, icons::Icon::Refresh, busy_)) {
        RefreshDiscovery();
        PushToast(ToastTone::Info, "RLBot", "Found " + std::to_string(bots_.size()) + " bot(s).");
    }
    if (rightAction("##rlbotCustomToggle",
                    customPaths_.empty() ? "Add Custom Bot" : ("Custom Bots (" + std::to_string(customPaths_.size()) + ")").c_str(),
                    showCustomBots_ ? ButtonVariant::Primary : ButtonVariant::Secondary, icons::Icon::Plus, false)) {
        showCustomBots_ = !showCustomBots_;
    }
    if (busy_ && busyKind_ == "botpack") {
        if (rightAction("##rlbotCancel", "Cancel", ButtonVariant::Secondary, icons::Icon::Close, false)) {
            cancelDownload_.store(true);
        }
    } else if (rightAction("##rlbotPack", bots_.empty() ? "Download BotPack" : "Update BotPack",
                           ButtonVariant::Secondary, icons::Icon::Download, busy_)) {
        BeginDownloadBotPack();
    }
    if (!serverInstalled_ &&
        rightAction("##rlbotInstall", "Install RLBot Engine", ButtonVariant::Primary, icons::Icon::Download, busy_)) {
        BeginInstallServer();
    }

    if (busy_) {
        SkipTop(sb, m.sm);
        draw::TextIn(dl, type::Role::Caption, TakeTop(sb, type::LineHeight(type::Role::Caption)),
                     c.textSecondary, curProg.stage.c_str(), draw::Align::Left);
        SkipTop(sb, 4.0f * scale);
        ImRect bar = TakeTop(sb, 4.0f * scale);
        dl->AddRectFilled(bar.Min, bar.Max, c.surfaceInset, 2.0f * scale);
        dl->AddRectFilled(bar.Min, ImVec2(bar.Min.x + bar.GetWidth() * std::clamp(curProg.fraction, 0.05f, 1.0f), bar.Max.y),
                          c.accent, 2.0f * scale);
    }
    if (!statusBanner_.empty()) {
        SkipTop(sb, m.sm);
        draw::TextIn(dl, type::Role::Caption, TakeTop(sb, type::LineHeight(type::Role::Caption)),
                     statusError_ ? c.error : c.success, statusBanner_.c_str(), draw::Align::Left);
    }

    SkipTop(area, m.xl);

    // =========================================================================
    // 2. HERO TEAM ARENA (BLUE TEAM  |  VS  |  ORANGE TEAM) — DRAG & DROP ZONES
    // =========================================================================
    const int blueCount = static_cast<int>(std::count_if(roster_.begin(), roster_.end(),
                                                         [](const auto& s) { return s.team == 0; }));
    const int orangeCount = static_cast<int>(roster_.size()) - blueCount;
    const float slotH = 50.0f * scale;
    const int maxRows = std::max(2, std::max(blueCount, orangeCount));
    const float teamCardH = m.xl * 2 + type::LineHeight(type::Role::SectionTitle) + m.md +
                            static_cast<float>(maxRows) * (slotH + m.xs) + 34.0f * scale;
    const float vsColW = 78.0f * scale;
    const float teamColW = (area.GetWidth() - vsColW - m.md * 2) * 0.5f;

    ImRect arenaRow = TakeTop(area, teamCardH);
    ImRect blueZone(arenaRow.Min.x, arenaRow.Min.y, arenaRow.Min.x + teamColW, arenaRow.Max.y);
    ImRect vsZone(blueZone.Max.x + m.md, arenaRow.Min.y, blueZone.Max.x + m.md + vsColW, arenaRow.Max.y);
    ImRect orangeZone(vsZone.Max.x + m.md, arenaRow.Min.y, arenaRow.Max.x, arenaRow.Max.y);

    // Sticky top drop dock when dragging a bot while scrolled past the team arena
    const bool arenaScrolledOff = drag_.dragging && arenaRow.Max.y < content.Min.y + 72.0f * scale;
    const float dockH = 62.0f * scale;
    const float dockW = std::min(area.GetWidth(), content.GetWidth() - m.xl * 2);
    const float dockLeft = content.GetCenter().x - dockW * 0.5f;
    ImRect dockBlue(dockLeft, content.Min.y + m.sm, dockLeft + dockW * 0.5f - m.xs, content.Min.y + m.sm + dockH);
    ImRect dockOrange(dockLeft + dockW * 0.5f + m.xs, content.Min.y + m.sm, dockLeft + dockW, content.Min.y + m.sm + dockH);

    const bool overBlue = drag_.dragging && (blueZone.Contains(mouse) || (arenaScrolledOff && dockBlue.Contains(mouse)));
    const bool overOrange = drag_.dragging && (orangeZone.Contains(mouse) || (arenaScrolledOff && dockOrange.Contains(mouse)));

    int removeRosterIdx = -1;
    auto drawTeamPanel = [&](const ImRect& zone, int team, const char* title, int count,
                             ImU32 accent, ImU32 bgTint, ImU32 bgHot, ImU32 borderTint, bool hoveredDrop) {
        Surface(zone, SurfaceLevel::Raised, m.radiusXl);
        dl->AddRectFilled(zone.Min, zone.Max, hoveredDrop ? bgHot : bgTint, m.radiusXl);
        // Top colored team accent strip
        dl->AddRectFilled(zone.Min, ImVec2(zone.Max.x, zone.Min.y + 3.5f * scale), accent, m.radiusXl, ImDrawFlags_RoundCornersTop);
        draw::RectOutline(dl, zone,
                          hoveredDrop ? accent : (drag_.dragging ? borderTint : c.borderSubtle),
                          m.radiusXl, hoveredDrop ? 2.5f : 1.0f);

        ImRect inner = Inset(zone, m.xl);
        ImRect hdr = TakeTop(inner, type::LineHeight(type::Role::SectionTitle));
        draw::TextIn(dl, type::Role::SectionTitle, hdr, accent, title, draw::Align::Left);
        const std::string cnt = std::to_string(count) + (count == 1 ? " player" : " players");
        draw::TextIn(dl, type::Role::Caption, hdr, c.textSecondary, cnt.c_str(), draw::Align::Right);
        SkipTop(inner, m.md);

        for (int i = 0; i < static_cast<int>(roster_.size()); ++i) {
            const auto& slot = roster_[static_cast<size_t>(i)];
            if (slot.team != team) continue;
            ImRect row = TakeTop(inner, slotH);
            const bool beingDragged = drag_.dragging && drag_.fromRosterIndex == i;

            // Invisible interactive grab target (excluding the remove button on the right)
            const float rmSize = 26.0f * scale;
            ImRect rmBox(row.Max.x - rmSize - m.sm, row.GetCenter().y - rmSize * 0.5f,
                         row.Max.x - m.sm, row.GetCenter().y + rmSize * 0.5f);
            ImRect grabBox(row.Min.x, row.Min.y, rmBox.Min.x - m.xs, row.Max.y);

            const bool grabHover = !drag_.dragging && grabBox.Contains(mouse) && ImGui::IsWindowHovered(ImGuiHoveredFlags_None);
            if (grabHover && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                drag_.pressed = true;
                drag_.dragging = false;
                drag_.fromRosterIndex = i;
                drag_.pressPos = mouse;
                drag_.slot = slot;
            }
            if (grabHover) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

            dl->AddRectFilled(row.Min, row.Max,
                              beingDragged ? IM_COL32(255, 255, 255, 10) : (grabHover ? c.surfaceHover : c.surface),
                              m.radiusMd);
            draw::RectOutline(dl, row,
                              beingDragged ? accent : (grabHover ? borderTint : c.borderSubtle),
                              m.radiusMd, 1.0f);

            // Bot avatar icon
            const float avSize = 34.0f * scale;
            ImRect avBox(row.Min.x + m.sm, row.GetCenter().y - avSize * 0.5f,
                         row.Min.x + m.sm + avSize, row.GetCenter().y + avSize * 0.5f);
            DrawBotAvatar(dl, avBox, context, slot.kind, slot.name, slot.logoPath, 8.0f * scale);

            // Name + subtitle
            ImRect textR(avBox.Max.x + m.md, row.Min.y + 6.0f * scale, rmBox.Min.x - m.sm, row.Max.y - 6.0f * scale);
            const float th = type::LineHeight(type::Role::BodyStrong);
            draw::TextIn(dl, type::Role::BodyStrong, ImRect(textR.Min.x, textR.Min.y, textR.Max.x, textR.Min.y + th),
                         beingDragged ? c.textTertiary : c.textPrimary, slot.name.c_str(), draw::Align::Left);
            const std::string sub = !slot.developer.empty() ? slot.developer :
                                    (slot.kind == backend::RLBotPlayerKind::Human ? "Local player" : "RLBot");
            draw::TextIn(dl, type::Role::Caption, ImRect(textR.Min.x, textR.Min.y + th, textR.Max.x, textR.Max.y),
                         c.textTertiary, sub.c_str(), draw::Align::Left);

            // Remove button
            ButtonOptions rmOpt;
            rmOpt.variant = ButtonVariant::Ghost;
            rmOpt.size = ButtonSize::Small;
            if (Button(("##rmPlayer_" + std::to_string(i)).c_str(), rmBox, "x", rmOpt)) {
                removeRosterIdx = i;
            }
            SkipTop(inner, m.xs);
        }

        // Dashed/tinted drop hint footer inside team panel
        ImRect hintBox(inner.Min.x, zone.Max.y - m.xl - 28.0f * scale, inner.Max.x, zone.Max.y - m.xl);
        dl->AddRectFilled(hintBox.Min, hintBox.Max,
                          hoveredDrop ? ((accent & 0x00FFFFFFu) | (55u << 24)) : IM_COL32(255, 255, 255, 8),
                          m.radiusSm);
        draw::RectOutline(dl, hintBox,
                          hoveredDrop ? accent : IM_COL32(255, 255, 255, 26),
                          m.radiusSm, hoveredDrop ? 1.5f : 1.0f);
        draw::TextIn(dl, type::Role::Caption, hintBox,
                     hoveredDrop ? accent : c.textTertiary,
                     hoveredDrop ? (team == 0 ? "Release to add to Blue Team" : "Release to add to Orange Team")
                                 : (count == 0 ? "Drag bots here" : "Drop more bots here"),
                     draw::Align::Center);
    };

    drawTeamPanel(blueZone, 0, "BLUE TEAM", blueCount, kBlueAccent, kBlueBg, kBlueBgHot, kBlueBorder, overBlue);
    drawTeamPanel(orangeZone, 1, "ORANGE TEAM", orangeCount, kOrangeAccent, kOrangeBg, kOrangeBgHot, kOrangeBorder, overOrange);

    if (removeRosterIdx >= 0 && removeRosterIdx < static_cast<int>(roster_.size())) {
        roster_.erase(roster_.begin() + removeRosterIdx);
    }

    // Center VS & quick team actions
    {
        const float cy = vsZone.GetCenter().y;
        const float badgeS = 44.0f * scale;
        ImRect vsCircle(vsZone.GetCenter().x - badgeS * 0.5f, cy - badgeS - m.sm,
                        vsZone.GetCenter().x + badgeS * 0.5f, cy - m.sm);
        dl->AddRectFilled(vsCircle.Min, vsCircle.Max, c.surfaceRaised, badgeS * 0.5f);
        draw::RectOutline(dl, vsCircle, c.border, badgeS * 0.5f, 1.2f);
        draw::TextIn(dl, type::Role::BodyStrong, vsCircle, c.textPrimary, "VS", draw::Align::Center);

        ButtonOptions midOpt;
        midOpt.variant = ButtonVariant::Secondary;
        midOpt.size = ButtonSize::Small;
        if (Button("##rlbotSwapTeams", ImRect(vsZone.Min.x, cy, vsZone.Max.x, cy + smBtnH), "Swap", midOpt)) {
            for (auto& s : roster_) s.team = (s.team == 0 ? 1 : 0);
        }
        ButtonOptions clrOpt;
        clrOpt.variant = ButtonVariant::Ghost;
        clrOpt.size = ButtonSize::Small;
        if (Button("##rlbotClearAll", ImRect(vsZone.Min.x, cy + smBtnH + m.xs, vsZone.Max.x, cy + smBtnH * 2 + m.xs), "Clear", clrOpt)) {
            roster_.clear();
        }
    }

    SkipTop(area, m.lg);

    // =========================================================================
    // 3. COMPACT MATCH CONTROLS BAR + COLLAPSIBLE MUTATORS DRAWER
    // =========================================================================
    const float ddH = DropdownHeight();
    const float cbH = 26.0f * scale;
    const float capH = type::LineHeight(type::Role::Caption);
    const float mutDrawerH = showMutators_ ? (m.lg + capH + 2.0f * scale + ddH + m.md + cbH) : 0.0f;
    const float matchBarH = m.lg * 2 + capH + 2.0f * scale + std::max(ddH, btnH) + mutDrawerH;

    ImRect matchBar = TakeTop(area, matchBarH);
    Surface(matchBar, SurfaceLevel::Raised, m.radiusLg);
    draw::RectOutline(dl, matchBar, c.borderSubtle, m.radiusLg);
    ImRect mi = Inset(matchBar, m.lg);

    static const std::vector<std::string> kLaunchers = {"Epic Games", "Steam"};
    static const auto kMaps = MapLabels();
    static const auto kModes = LabelsOf(GameModes());
    static const auto kLengths = LabelsOf(MatchLengths());
    static const auto kBoosts = LabelsOf(BoostAmounts());
    static const auto kSpeeds = LabelsOf(GameSpeeds());
    static const auto kBalls = LabelsOf(BallTypes());
    static const auto kGravs = LabelsOf(Gravities());

    const float startW = 178.0f * scale;
    const float stopW = serverRunning ? 88.0f * scale : 0.0f;
    const float mutBtnW = 114.0f * scale;
    const float controlsW = mi.GetWidth() - startW - (serverRunning ? (stopW + m.xs) : 0.0f) - mutBtnW - m.sm * 4;
    const float mapW = controlsW * 0.44f;
    const float modeW = controlsW * 0.28f;
    const float platW = controlsW * 0.28f;

    ImRect lblRow = TakeTop(mi, capH);
    draw::TextIn(dl, type::Role::Caption, ImRect(lblRow.Min.x, lblRow.Min.y, lblRow.Min.x + mapW, lblRow.Max.y), c.textTertiary, "Arena Map", draw::Align::Left);
    draw::TextIn(dl, type::Role::Caption, ImRect(lblRow.Min.x + mapW + m.sm, lblRow.Min.y, lblRow.Min.x + mapW + m.sm + modeW, lblRow.Max.y), c.textTertiary, "Game Mode", draw::Align::Left);
    draw::TextIn(dl, type::Role::Caption, ImRect(lblRow.Min.x + mapW + modeW + m.sm * 2, lblRow.Min.y, lblRow.Min.x + controlsW + m.sm * 2, lblRow.Max.y), c.textTertiary, "Launcher", draw::Align::Left);
    SkipTop(mi, 2.0f * scale);

    ImRect ctrlRow = TakeTop(mi, std::max(ddH, btnH));
    float cx = ctrlRow.Min.x;
    Dropdown("##rlbotMap", ImRect(cx, ctrlRow.Min.y, cx + mapW, ctrlRow.Min.y + ddH), kMaps, mapIndex_);
    cx += mapW + m.sm;
    Dropdown("##rlbotMode", ImRect(cx, ctrlRow.Min.y, cx + modeW, ctrlRow.Min.y + ddH), kModes, modeIndex_);
    cx += modeW + m.sm;
    Dropdown("##rlbotLauncher", ImRect(cx, ctrlRow.Min.y, cx + platW, ctrlRow.Min.y + ddH), kLaunchers, launcherIndex_);
    cx += platW + m.sm;

    ButtonOptions mutBtn;
    mutBtn.variant = showMutators_ ? ButtonVariant::Primary : ButtonVariant::Secondary;
    mutBtn.leadingIcon = icons::Icon::Sliders;
    if (Button("##rlbotMutToggle", ImRect(cx, ctrlRow.Min.y, cx + mutBtnW, ctrlRow.Min.y + btnH), "Mutators", mutBtn)) {
        showMutators_ = !showMutators_;
    }

    // Start / Stop on the far right
    float rightEdge = ctrlRow.Max.x;
    if (serverRunning) {
        ButtonOptions stopBtn;
        stopBtn.variant = ButtonVariant::Secondary;
        stopBtn.disabled = busy_;
        ImRect stopR(rightEdge - stopW, ctrlRow.Min.y, rightEdge, ctrlRow.Min.y + btnH);
        if (Button("##rlbotStop", stopR, "Stop", stopBtn)) BeginStopMatch();
        rightEdge -= (stopW + m.xs);
    }
    ButtonOptions startBtn;
    startBtn.variant = ButtonVariant::Primary;
    startBtn.leadingIcon = icons::Icon::Launch;
    startBtn.disabled = busy_ || !serverInstalled_ || roster_.empty();
    ImRect startR(rightEdge - startW, ctrlRow.Min.y, rightEdge, ctrlRow.Min.y + btnH);
    if (Button("##rlbotStart", startR,
               busy_ && busyKind_ == "start" ? "Starting..." : "Start Match", startBtn)) {
        BeginStartMatch(context);
    }

    if (showMutators_) {
        SkipTop(mi, m.lg);
        const float mw = (mi.GetWidth() - m.sm * 4) / 5.0f;
        ImRect mLbl = TakeTop(mi, capH);
        const char* mNames[5] = {"Match Length", "Boost Amount", "Game Speed", "Ball Type", "Gravity"};
        for (int k = 0; k < 5; ++k) {
            draw::TextIn(dl, type::Role::Caption,
                         ImRect(mLbl.Min.x + k * (mw + m.sm), mLbl.Min.y, mLbl.Min.x + k * (mw + m.sm) + mw, mLbl.Max.y),
                         c.textTertiary, mNames[k], draw::Align::Left);
        }
        SkipTop(mi, 2.0f * scale);
        ImRect mDd = TakeTop(mi, ddH);
        Dropdown("##rlbotLen", ImRect(mDd.Min.x + 0 * (mw + m.sm), mDd.Min.y, mDd.Min.x + 0 * (mw + m.sm) + mw, mDd.Max.y), kLengths, lengthIndex_);
        Dropdown("##rlbotBoost", ImRect(mDd.Min.x + 1 * (mw + m.sm), mDd.Min.y, mDd.Min.x + 1 * (mw + m.sm) + mw, mDd.Max.y), kBoosts, boostIndex_);
        Dropdown("##rlbotSpeed", ImRect(mDd.Min.x + 2 * (mw + m.sm), mDd.Min.y, mDd.Min.x + 2 * (mw + m.sm) + mw, mDd.Max.y), kSpeeds, speedIndex_);
        Dropdown("##rlbotBall", ImRect(mDd.Min.x + 3 * (mw + m.sm), mDd.Min.y, mDd.Min.x + 3 * (mw + m.sm) + mw, mDd.Max.y), kBalls, ballTypeIndex_);
        Dropdown("##rlbotGrav", ImRect(mDd.Min.x + 4 * (mw + m.sm), mDd.Min.y, mDd.Min.x + 4 * (mw + m.sm) + mw, mDd.Max.y), kGravs, gravityIndex_);

        SkipTop(mi, m.md);
        ImRect cbRow = TakeTop(mi, cbH);
        const float cw = cbRow.GetWidth() * 0.25f;
        CheckboxWithLabel("##rlbotCosmetics", ImRect(cbRow.Min.x, cbRow.Min.y, cbRow.Min.x + cw * 1.25f, cbRow.Max.y),
                          "Apply RocketSwap cosmetics", applyCosmetics_);
        CheckboxWithLabel("##rlbotSkipReplays", ImRect(cbRow.Min.x + cw * 1.25f, cbRow.Min.y, cbRow.Min.x + cw * 2.15f, cbRow.Max.y),
                          "Skip replays", skipReplays_);
        CheckboxWithLabel("##rlbotInstantStart", ImRect(cbRow.Min.x + cw * 2.15f, cbRow.Min.y, cbRow.Min.x + cw * 3.10f, cbRow.Max.y),
                          "Instant start", instantStart_);
        CheckboxWithLabel("##rlbotFreeplay", ImRect(cbRow.Min.x + cw * 3.10f, cbRow.Min.y, cbRow.Max.x, cbRow.Max.y),
                          "Freeplay", freeplay_);
    }

    SkipTop(area, m.xl);

    // =========================================================================
    // 4. BOT POOL GRID (CUSTOM BOTS DRAWER + SEARCH + FILTER PILLS + ICON CARDS)
    // =========================================================================
    if (showCustomBots_) {
        const float rowH = 34.0f * scale;
        const float listH = customPaths_.empty()
            ? type::LineHeight(type::Role::Caption) + m.xs
            : static_cast<float>(customPaths_.size()) * (rowH + m.xs);
        const float drawerH = m.lg * 2 + smBtnH + m.md + listH;
        ImRect drawer = TakeTop(area, drawerH);
        Surface(drawer, SurfaceLevel::Raised, m.radiusLg);
        draw::RectOutline(dl, drawer, c.accentBorder, m.radiusLg);
        ImRect di = Inset(drawer, m.lg);

        ImRect topRow = TakeTop(di, smBtnH);
        draw::TextIn(dl, type::Role::BodyStrong,
                     ImRect(topRow.Min.x, topRow.Min.y, topRow.Min.x + 260.0f * scale, topRow.Max.y),
                     c.textPrimary, "Custom Bots & Folders", draw::Align::Left);

        ButtonOptions addFileOpt;
        addFileOpt.variant = ButtonVariant::Primary;
        addFileOpt.size = ButtonSize::Small;
        addFileOpt.leadingIcon = icons::Icon::Plus;
        const float wFile = ButtonWidth("Add bot.toml", addFileOpt);

        ButtonOptions addDirOpt;
        addDirOpt.variant = ButtonVariant::Secondary;
        addDirOpt.size = ButtonSize::Small;
        addDirOpt.leadingIcon = icons::Icon::Folder;
        const float wDir = ButtonWidth("Add Folder", addDirOpt);

        float crx = topRow.Max.x;
        if (Button("##rlbotAddFolder", ImRect(crx - wDir, topRow.Min.y, crx, topRow.Max.y), "Add Folder", addDirOpt)) {
            std::filesystem::path picked;
            if (PickBotFolder(picked)) {
                int found = 0;
                std::string err;
                if (backend::AddCustomRLBotPath(picked, found, err)) {
                    RefreshDiscovery();
                    filterTab_ = 2;  // Jump to Custom filter so the user sees their bot(s) immediately
                    PushToast(ToastTone::Success, "Custom Bots",
                              "Added folder (" + std::to_string(found) + (found == 1 ? " bot found)." : " bots found)."));
                } else {
                    PushToast(ToastTone::Error, "Custom Bots", err);
                }
            }
        }
        crx -= (wDir + m.xs);
        if (Button("##rlbotAddToml", ImRect(crx - wFile, topRow.Min.y, crx, topRow.Max.y), "Add bot.toml", addFileOpt)) {
            std::filesystem::path picked;
            if (PickBotTomlFile(picked)) {
                int found = 0;
                std::string err;
                if (backend::AddCustomRLBotPath(picked, found, err)) {
                    RefreshDiscovery();
                    filterTab_ = 2;
                    PushToast(ToastTone::Success, "Custom Bots", "Added custom bot from " + PathToUtf8(picked.filename()) + ".");
                } else {
                    PushToast(ToastTone::Error, "Custom Bots", err);
                }
            }
        }

        SkipTop(di, m.md);
        if (customPaths_.empty()) {
            draw::TextIn(dl, type::Role::Caption, TakeTop(di, type::LineHeight(type::Role::Caption)),
                         c.textSecondary,
                         "No custom bot sources added yet. Pick any RLBot v5 bot.toml file or a folder containing custom bots.",
                         draw::Align::Left);
        } else {
            std::filesystem::path toRemove;
            for (size_t i = 0; i < customPaths_.size(); ++i) {
                const auto& p = customPaths_[i];
                ImRect r = TakeTop(di, rowH);
                dl->AddRectFilled(r.Min, r.Max, c.surfaceInset, m.radiusSm);
                draw::RectOutline(dl, r, c.borderSubtle, m.radiusSm);

                std::error_code ec;
                const bool isDir = std::filesystem::is_directory(p, ec);
                BadgeOptions kindB;
                kindB.tone = isDir ? BadgeTone::Info : BadgeTone::Accent;
                const char* kindTxt = isDir ? "Folder" : "bot.toml";
                const float kw = BadgeWidth(kindTxt, kindB);
                const float bh = 22.0f * scale;
                StatusBadgeIn(ImRect(r.Min.x + m.sm, r.GetCenter().y - bh * 0.5f,
                                     r.Min.x + m.sm + kw, r.GetCenter().y + bh * 0.5f),
                              kindTxt, kindB);

                const float actW = 28.0f * scale;
                ImRect rmR(r.Max.x - actW - m.xs, r.GetCenter().y - actW * 0.5f,
                           r.Max.x - m.xs, r.GetCenter().y + actW * 0.5f);
                ImRect openR(rmR.Min.x - actW - m.xs, rmR.Min.y, rmR.Min.x - m.xs, rmR.Max.y);

                const std::string pUtf8 = PathToUtf8(p);
                draw::TextIn(dl, type::Role::Caption,
                             ImRect(r.Min.x + m.sm + kw + m.sm, r.Min.y, openR.Min.x - m.sm, r.Max.y),
                             c.textPrimary, pUtf8.c_str(), draw::Align::Left);

                ButtonOptions icOpt;
                icOpt.variant = ButtonVariant::Ghost;
                icOpt.size = ButtonSize::Small;
                icOpt.leadingIcon = icons::Icon::Folder;
                if (Button(("##rlbotOpenCustom_" + std::to_string(i)).c_str(), openR, "", icOpt)) {
                    const auto target = isDir ? p : p.parent_path();
                    ShellExecuteW(nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                }
                ButtonOptions delOpt;
                delOpt.variant = ButtonVariant::Ghost;
                delOpt.size = ButtonSize::Small;
                delOpt.leadingIcon = icons::Icon::Trash;
                if (Button(("##rlbotDelCustom_" + std::to_string(i)).c_str(), rmR, "", delOpt)) {
                    toRemove = p;
                }
                SkipTop(di, m.xs);
            }
            if (!toRemove.empty()) {
                backend::RemoveCustomRLBotPath(toRemove);
                RefreshDiscovery();
                PushToast(ToastTone::Info, "Custom Bots", "Removed custom bot source.");
            }
        }
        SkipTop(area, m.md);
    }

    ImRect poolHeader = TakeTop(area, SearchFieldHeight());
    const float searchW = std::min(300.0f * scale, poolHeader.GetWidth() * 0.36f);
    SearchFieldOptions sfo;
    sfo.placeholder = "Search bots by name, dev, tag...";
    SearchField("##rlbotPoolSearch", ImRect(poolHeader.Min.x, poolHeader.Min.y, poolHeader.Min.x + searchW, poolHeader.Max.y), search_, sfo);

    const char* filterLabels[6] = {"All", "Built-in", "Custom", "1v1", "Teamplay", "Special"};
    float fx = poolHeader.Min.x + searchW + m.md;
    for (int f = 0; f < 6; ++f) {
        ButtonOptions fo;
        fo.variant = (filterTab_ == f) ? ButtonVariant::Primary : ButtonVariant::Secondary;
        fo.size = ButtonSize::Small;
        const float fw = ButtonWidth(filterLabels[f], fo);
        if (fx + fw <= poolHeader.Max.x + 2.0f) {
            const float fy = poolHeader.GetCenter().y - smBtnH * 0.5f;
            if (Button(("##rlbotFilter_" + std::to_string(f)).c_str(), ImRect(fx, fy, fx + fw, fy + smBtnH), filterLabels[f], fo)) {
                filterTab_ = f;
            }
            fx += fw + m.xs;
        }
    }
    SkipTop(area, m.md);

    // Build unified card list: Built-ins (if matching) + ALL matching community bots
    struct PoolTile {
        backend::RLBotSlot slot;
        std::string subtitle;
        std::string description;
        std::string funFact;
        std::string language;
        std::vector<std::string> tags;
    };
    std::vector<PoolTile> tiles;
    if (filterTab_ == 0 || filterTab_ == 1) {
        for (const auto& b : BuiltinCards()) {
            if (search_.empty() || ContainsCI(b.name, search_) || ContainsCI(b.sub, search_)) {
                tiles.push_back({
                    {b.kind, 0, b.name, b.sub, {}, {}, b.skill},
                    b.sub,
                    b.kind == backend::RLBotPlayerKind::Human ? "Play yourself as a human driver." : "Built-in Rocket League Psyonix AI bot.",
                    "", "", {}
                });
            }
        }
    }
    for (const auto& bot : bots_) {
        if (!MatchesBotFilter(bot, search_, filterTab_)) continue;
        const std::string sub = (!bot.developer.empty() ? ("by " + bot.developer) : "") +
                                (!bot.language.empty() ? ((!bot.developer.empty() ? " · " : "") + bot.language) : "");
        tiles.push_back({
            {backend::RLBotPlayerKind::CustomBot, 0, bot.name, bot.developer, bot.tomlPath, bot.logoPath, backend::RLBotPsyonixSkill::AllStar},
            sub.empty() ? "Community bot" : sub,
            bot.description,
            bot.funFact,
            bot.language,
            bot.tags,
        });
    }

    const int cols = area.GetWidth() >= 960.0f * scale ? 4 : (area.GetWidth() >= 680.0f * scale ? 3 : 2);
    const float tileGap = m.sm;
    const float tileW = (area.GetWidth() - tileGap * (cols - 1)) / static_cast<float>(cols);
    const float tileH = 74.0f * scale;

    const PoolTile* hoveredTooltipTile = nullptr;

    if (tiles.empty()) {
        ImRect emptyBox = TakeTop(area, 72.0f * scale);
        Surface(emptyBox, SurfaceLevel::Inset, m.radiusMd);
        draw::TextIn(dl, type::Role::Body, emptyBox, c.textSecondary,
                     "No bots match this filter. Try 'All' or click 'Download BotPack'.", draw::Align::Center);
    } else {
        const int rows = static_cast<int>((tiles.size() + static_cast<size_t>(cols) - 1) / static_cast<size_t>(cols));
        for (int r = 0; r < rows; ++r) {
            ImRect rowBox = TakeTop(area, tileH);
            for (int col = 0; col < cols; ++col) {
                const size_t idx = static_cast<size_t>(r * cols + col);
                if (idx >= tiles.size()) break;
                const auto& tile = tiles[idx];
                ImRect card(rowBox.Min.x + col * (tileW + tileGap), rowBox.Min.y,
                            rowBox.Min.x + col * (tileW + tileGap) + tileW, rowBox.Max.y);

                const bool cardHover = !drag_.dragging && card.Contains(mouse) &&
                                       ImGui::IsWindowHovered(ImGuiHoveredFlags_None);

                // Quick-add B / O mini buttons on right when hovered
                const float chipW = 24.0f * scale;
                const float chipH = 22.0f * scale;
                ImRect bChip(card.Max.x - chipW - m.sm, card.Min.y + 11.0f * scale,
                             card.Max.x - m.sm, card.Min.y + 11.0f * scale + chipH);
                ImRect oChip(card.Max.x - chipW - m.sm, card.Max.y - 11.0f * scale - chipH,
                             card.Max.x - m.sm, card.Max.y - 11.0f * scale);
                const bool overMini = cardHover && (bChip.Contains(mouse) || oChip.Contains(mouse));

                if (cardHover && !overMini) {
                    hoveredTooltipTile = &tile;
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                        drag_.pressed = true;
                        drag_.dragging = false;
                        drag_.fromRosterIndex = -1;
                        drag_.pressPos = mouse;
                        drag_.slot = tile.slot;
                    }
                }

                Surface(card, SurfaceLevel::Raised, m.radiusMd);
                if (cardHover) dl->AddRectFilled(card.Min, card.Max, c.surfaceHover, m.radiusMd);
                draw::RectOutline(dl, card, cardHover ? c.accentBorder : c.borderSubtle, m.radiusMd);

                // Bot 48x48 icon
                const float avS = 48.0f * scale;
                ImRect avBox(card.Min.x + m.md, card.GetCenter().y - avS * 0.5f,
                             card.Min.x + m.md + avS, card.GetCenter().y + avS * 0.5f);
                DrawBotAvatar(dl, avBox, context, tile.slot.kind, tile.slot.name, tile.slot.logoPath, 10.0f * scale);

                // Name + subtitle
                const float textMaxX = cardHover ? (bChip.Min.x - m.xs) : (card.Max.x - m.md);
                const float nameH = type::LineHeight(type::Role::BodyStrong);
                const float subH = type::LineHeight(type::Role::Caption);
                const float ty = card.GetCenter().y - (nameH + subH + 2.0f * scale) * 0.5f;
                draw::TextIn(dl, type::Role::BodyStrong, ImRect(avBox.Max.x + m.md, ty, textMaxX, ty + nameH),
                             c.textPrimary, tile.slot.name.c_str(), draw::Align::Left);
                draw::TextIn(dl, type::Role::Caption, ImRect(avBox.Max.x + m.md, ty + nameH + 2.0f * scale, textMaxX, ty + nameH + 2.0f * scale + subH),
                             c.textSecondary, tile.subtitle.c_str(), draw::Align::Left);

                // Subtle B / O quick-add buttons on hover
                if (cardHover) {
                    auto drawChip = [&](const ImRect& rBox, const char* lbl, ImU32 col, int team) {
                        const bool hov = rBox.Contains(mouse);
                        dl->AddRectFilled(rBox.Min, rBox.Max, (col & 0x00FFFFFFu) | ((hov ? 180u : 85u) << 24), 5.0f * scale);
                        draw::RectOutline(dl, rBox, col, 5.0f * scale, 1.0f);
                        draw::TextIn(dl, type::Role::Caption, rBox, IM_COL32(255, 255, 255, 255), lbl, draw::Align::Center);
                        if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                            auto s = tile.slot;
                            s.team = team;
                            roster_.push_back(std::move(s));
                        }
                    };
                    drawChip(bChip, "B", kBlueAccent, 0);
                    drawChip(oChip, "O", kOrangeAccent, 1);
                }
            }
            SkipTop(area, tileGap);
        }
    }

    // Hover tooltip with full bot details
    if (hoveredTooltipTile && !drag_.dragging && !hoveredTooltipTile->description.empty()) {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(340.0f * scale);
        ImGui::TextUnformatted(hoveredTooltipTile->slot.name.c_str());
        if (!hoveredTooltipTile->subtitle.empty()) {
            ImGui::TextDisabled("%s", hoveredTooltipTile->subtitle.c_str());
        }
        ImGui::Separator();
        ImGui::TextWrapped("%s", hoveredTooltipTile->description.c_str());
        if (!hoveredTooltipTile->funFact.empty()) {
            ImGui::Spacing();
            ImGui::TextDisabled("Fun fact: %s", hoveredTooltipTile->funFact.c_str());
        }
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }

    // =========================================================================
    // 5. CREDITS & ATTRIBUTION FOOTER
    // =========================================================================
    SkipTop(area, m.xl);
    const char* creditText =
        "RLBot framework, RLBotServer v5, and the official BotPack are created and maintained by the RLBot team and "
        "community contributors (MIT License). Offline bot matches launch exclusively from this page.";
    const float creditW = area.GetWidth() - m.xl * 2;
    const float creditDescH = draw::TextWrappedHeight(type::Role::Caption, creditW, creditText);
    const float creditH = m.xl * 2 + type::LineHeight(type::Role::BodyStrong) + m.xs + creditDescH + m.md + smBtnH;
    ImRect creditCard = TakeTop(area, creditH);
    Surface(creditCard, SurfaceLevel::Inset, m.radiusLg);
    draw::RectOutline(dl, creditCard, c.borderSubtle, m.radiusLg);
    ImRect ci = Inset(creditCard, m.xl);
    draw::TextIn(dl, type::Role::BodyStrong, TakeTop(ci, type::LineHeight(type::Role::BodyStrong)),
                 c.textPrimary, "Powered by RLBot", draw::Align::Left);
    SkipTop(ci, m.xs);
    draw::TextWrapped(dl, type::Role::Caption, TakeTop(ci, creditDescH).Min, creditW, c.textSecondary, creditText);
    SkipTop(ci, m.md);
    ImRect linkRow = TakeTop(ci, smBtnH);
    ButtonOptions linkBtn;
    linkBtn.variant = ButtonVariant::Secondary;
    linkBtn.size = ButtonSize::Small;
    linkBtn.trailingIcon = icons::Icon::ExternalLink;
    const float wSite = ButtonWidth("rlbot.org", linkBtn);
    if (Button("##rlbotSite", ImRect(linkRow.Min.x, linkRow.Min.y, linkRow.Min.x + wSite, linkRow.Max.y), "rlbot.org", linkBtn)) {
        OpenUrl(L"https://rlbot.org");
    }
    const float wGh = ButtonWidth("github.com/RLBot", linkBtn);
    if (Button("##rlbotGh", ImRect(linkRow.Min.x + wSite + m.sm, linkRow.Min.y, linkRow.Min.x + wSite + m.sm + wGh, linkRow.Max.y),
               "github.com/RLBot", linkBtn)) {
        OpenUrl(L"https://github.com/RLBot");
    }

    // Auto-scroll smoothly when dragging near top/bottom of scroll viewport
    if (drag_.dragging) {
        const float edgeZone = 68.0f * scale;
        const float dt = ImGui::GetIO().DeltaTime;
        if (mouse.y < content.Min.y + edgeZone) {
            ImGui::SetScrollY(std::max(0.0f, ImGui::GetScrollY() - 520.0f * scale * dt));
        } else if (mouse.y > content.Max.y - edgeZone) {
            ImGui::SetScrollY(std::min(ImGui::GetScrollMaxY(), ImGui::GetScrollY() + 520.0f * scale * dt));
        }
    }

    SkipTop(area, PageBottomPadding());
    ReserveTo(area.Min.y);
    EndScrollArea();

    // =========================================================================
    // 6. FLOATING STICKY DROP DOCK + DRAG GHOST & DROP RESOLUTION
    // =========================================================================
    if (drag_.dragging) {
        ImDrawList* fg = ImGui::GetForegroundDrawList();

        // If user scrolled down into the bot grid, show floating Blue / Orange drop targets at top
        if (arenaScrolledOff) {
            auto drawDock = [&](const ImRect& rBox, const char* label, ImU32 accent, bool hot) {
                fg->AddRectFilled(ImVec2(rBox.Min.x, rBox.Min.y + 4), ImVec2(rBox.Max.x, rBox.Max.y + 4),
                                  IM_COL32(0, 0, 0, 120), m.radiusLg);
                fg->AddRectFilled(rBox.Min, rBox.Max,
                                  hot ? ((accent & 0x00FFFFFFu) | (115u << 24)) : IM_COL32(15, 21, 32, 238),
                                  m.radiusLg);
                fg->AddRectFilled(rBox.Min, ImVec2(rBox.Max.x, rBox.Min.y + 3.0f * scale),
                                  accent, m.radiusLg, ImDrawFlags_RoundCornersTop);
                draw::RectOutline(fg, rBox, hot ? accent : ((accent & 0x00FFFFFFu) | (140u << 24)),
                                  m.radiusLg, hot ? 2.5f : 1.2f);
                draw::TextIn(fg, type::Role::BodyStrong, rBox,
                             hot ? IM_COL32(255, 255, 255, 255) : accent, label, draw::Align::Center);
            };
            drawDock(dockBlue, overBlue ? "Release to join BLUE TEAM" : "Drop here for BLUE TEAM", kBlueAccent, overBlue);
            drawDock(dockOrange, overOrange ? "Release to join ORANGE TEAM" : "Drop here for ORANGE TEAM", kOrangeAccent, overOrange);
        }

        const float gw = 216.0f * scale;
        const float gh = 54.0f * scale;
        ImRect ghost(mouse.x - gw * 0.5f, mouse.y - gh * 0.5f, mouse.x + gw * 0.5f, mouse.y + gh * 0.5f);
        const ImU32 gBorder = overBlue ? kBlueAccent : (overOrange ? kOrangeAccent : c.accent);
        fg->AddRectFilled(ImVec2(ghost.Min.x + 2, ghost.Min.y + 6), ImVec2(ghost.Max.x + 2, ghost.Max.y + 6),
                          IM_COL32(0, 0, 0, 125), m.radiusMd);
        fg->AddRectFilled(ghost.Min, ghost.Max, IM_COL32(20, 26, 38, 240), m.radiusMd);
        draw::RectOutline(fg, ghost, gBorder, m.radiusMd, 2.0f);
        const float avS = 36.0f * scale;
        ImRect avBox(ghost.Min.x + m.sm, ghost.GetCenter().y - avS * 0.5f,
                     ghost.Min.x + m.sm + avS, ghost.GetCenter().y + avS * 0.5f);
        DrawBotAvatar(fg, avBox, context, drag_.slot.kind, drag_.slot.name, drag_.slot.logoPath, 8.0f * scale);
        draw::TextIn(fg, type::Role::BodyStrong,
                     ImRect(avBox.Max.x + m.sm, ghost.Min.y, ghost.Max.x - m.sm, ghost.Max.y),
                     c.textPrimary, drag_.slot.name.c_str(), draw::Align::Left);
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    }

    if (drag_.pressed && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        if (drag_.dragging) {
            if (overBlue || overOrange) {
                const int targetTeam = overBlue ? 0 : 1;
                if (drag_.fromRosterIndex >= 0 && drag_.fromRosterIndex < static_cast<int>(roster_.size())) {
                    roster_[static_cast<size_t>(drag_.fromRosterIndex)].team = targetTeam;
                } else {
                    auto s = drag_.slot;
                    s.team = targetTeam;
                    roster_.push_back(std::move(s));
                }
            } else if (drag_.fromRosterIndex >= 0 && drag_.fromRosterIndex < static_cast<int>(roster_.size())) {
                // Dragged a team player outside both team drop zones -> remove
                roster_.erase(roster_.begin() + drag_.fromRosterIndex);
            }
        }
        drag_ = {};
    }
}

}  // namespace rs::ui
