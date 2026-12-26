#include "ui/pages/LaunchPage.h"

#include <algorithm>
#include "app/DiagnosticReporting.h"
#include "backend/LaunchPreparation.h"
#include "backend/LaunchSupport.h"
#include "backend/SaveProfiles.h"
#include "backend/SkippedFeature.h"
#include "ui/PublicError.h"
#include "backend/CarColors.h"
#include "backend/NativeUnderglow.h"
#include "backend/CustomCars.h"
#include "backend/MatchMap.h"
#include "backend/WheelTrim.h"
#include "backend/Appearance.h"
#include "backend/AerialTrainer.h"
#include "ui/pages/CustomTexturesPage.h"
#include "update/GameKeys.h"
#include <cmath>
#include <cstdio>
#include <chrono>
#include <string>
#include <vector>
#include <thread>
#include <windows.h>
#include <tlhelp32.h>

#include "ui/components/Button.h"
#include "app/Localization.h"
#include "ui/components/Checkbox.h"
#include "ui/components/PageHeader.h"
#include "ui/components/Panel.h"
#include "ui/components/StatusBadge.h"
#include "ui/components/Toast.h"
#include "ui/components/Tooltip.h"
#include "ui/ConsoleLog.h"
#include "ui/core/Anim.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {
bool GameProcessRunning() {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return true;  // Unknown: never warn on a failed check.
    PROCESSENTRY32W entry{sizeof(entry)}; bool found = false;
    if (Process32FirstW(snapshot, &entry)) do {
        if (_wcsicmp(entry.szExeFile, L"RocketLeague.exe") == 0) { found = true; break; }
    } while (Process32NextW(snapshot, &entry));
    CloseHandle(snapshot); return found;
}
// Watches for the game after the launcher accepted the request (RS-L05).
std::shared_ptr<std::atomic<int>> WatchGameStart() {
    auto state = std::make_shared<std::atomic<int>>(0);
    std::thread([state] {
        for (int second = 0; second < kGameStartWaitSeconds; ++second) {
            if (GameProcessRunning()) { state->store(1); return; }
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
        const bool running = GameProcessRunning();
        state->store(running ? 1 : 2);
        if (!running) app::RequestWindowAttention();
    }).detach();
    return state;
}

const char* LogoAsset(backend::LaunchPlatform platform) {
    switch (platform) {
        case backend::LaunchPlatform::Epic: return "images/epic.png";
        case backend::LaunchPlatform::Steam: return "images/steam.png";
        case backend::LaunchPlatform::Heroic: return "images/heroic.png";
        default: return "";
    }
}

icons::Icon FallbackLogo(backend::LaunchPlatform platform) {
    switch (platform) {
        case backend::LaunchPlatform::Heroic: return icons::Icon::Cube;
        default: return icons::Icon::Launch;
    }
}


bool PlatformCard(const char* id, const ImRect& bounds, PageContext& context,
                  const backend::PlatformStatus& status, bool selected) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();

    const Interaction state = Interactive(id, Snap(bounds));
    if (!state.visible) {
        return false;
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float on = anim::Value(state.id, 23, selected ? 1.0f : 0.0f,
                                 theme::Active().motion().selection);

    draw::Rect(dl, state.bounds,
               theme::Mix(theme::Mix(c.surface, c.surfaceHover, state.hover), c.accentSubtle,
                          on * 0.9f),
               m.radiusMd);
    draw::RectOutline(dl, state.bounds,
                      theme::Mix(theme::Mix(c.border, c.borderStrong, state.hover), c.accent, on),
                      m.radiusMd, on > 0.5f ? std::max(1.0f, m.borderWidth * 1.6f)
                                            : m.borderWidth);
    draw::FocusRing(dl, state.bounds, m.radiusMd, state.focus);

    ImRect inner = Inset(state.bounds, m.xl, m.lg);

    const float logo = std::round(36.0f * scale);
    const ImRect logoBox = LeftCenter(inner, ImVec2(logo, logo));
    const platform::Texture texture = context.Image(LogoAsset(status.platform));
    if (texture.valid()) {
        draw::ImageContain(dl, texture.id, texture.size, logoBox, IM_COL32_WHITE, 2.0f * scale);
    } else {
        draw::Rect(dl, logoBox, c.surfaceRaised, m.radiusMd);
        draw::RectOutline(dl, logoBox, c.borderSubtle, m.radiusMd);
        icons::DrawCentered(dl, FallbackLogo(status.platform), logoBox.GetCenter(), logo * 0.42f,
                            c.textSecondary);
    }

    const float textX = logoBox.Max.x + m.lg;
    float y = std::round(inner.GetCenter().y -
                         (type::LineHeight(type::Role::SectionTitle) + m.xxs +
                          type::LineHeight(type::Role::Caption)) * 0.5f);
    draw::Text(dl, type::Role::SectionTitle, ImVec2(textX, y), c.textPrimary,
               backend::PlatformLabel(status.platform));
    y += type::LineHeight(type::Role::SectionTitle) + m.xxs;

    // Keep availability below the launcher name, instead of squeezing a badge into its title.
    const char* availability = status.detected ? "Launcher found" : "Launcher not found";
    const ImU32 tone = status.detected ? c.success : c.textTertiary;
    draw::Text(dl, type::Role::Secondary, ImVec2(textX, y), tone, availability);

    return state.pressed;
}

void ReadinessCard(const ImRect& bounds, const char* label,
                   const std::string& value, const char* detail, BadgeTone tone) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    Surface(bounds, SurfaceLevel::Raised, m.radiusMd);
    draw::RectOutline(dl, bounds, c.borderSubtle, m.radiusMd);
    const ImRect inner = Inset(bounds, m.xl, m.lg);
    const float textX = inner.Min.x;
    draw::Text(dl, type::Role::Caption, ImVec2(textX, inner.Min.y), c.textTertiary, label);
    draw::Text(dl, type::Role::BodyStrong,
               ImVec2(textX, inner.Min.y + type::LineHeight(type::Role::Caption) + m.xxs),
               c.textPrimary, value.c_str());
    draw::TextIn(dl, type::Role::Caption,
                 ImRect(inner.Min.x,
                        inner.Min.y + type::LineHeight(type::Role::Caption) +
                            type::LineHeight(type::Role::BodyStrong) + m.md,
                        inner.Max.x, inner.Max.y),
                 c.textSecondary, detail, draw::Align::Left);

    BadgeOptions badge;
    badge.compact = true;
    badge.dot = false;
    badge.tone = tone;
    const char* status = tone == BadgeTone::Success ? "Ready" :
                         tone == BadgeTone::Warning ? "Check" : "Active";
    const float bw = BadgeWidth(status, badge);
    StatusBadge(ImVec2(inner.Max.x - bw, inner.Min.y), status, badge);
}

}  // namespace

void LaunchPage::Draw(const ImRect& content, PageContext& context) {
    if (launching_ && launchTask_.valid() &&
        launchTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        std::pair<bool,std::string> result;
        try { result=launchTask_.get(); }
        catch (...) { result={false,"Launch preparation stopped unexpectedly. Restart RocketSwap and retry. [RS-L01]"}; }
        launching_ = false;
        if (result.first) {
            lastLaunchError_.clear();
            launchLockedUntil_ = std::chrono::steady_clock::now() + std::chrono::seconds(30);
            watchedLauncher_ = backend::PlatformLabel(context.state->launch.platform);
            gameStartWatch_ = WatchGameStart();
            if (!result.second.empty()) {
                LogWarning("Launch", result.second);
                PushToast(ToastTone::Warning, "Rocket League is starting", result.second);
            } else {
                LogInfo("Launch", "Rocket League launch request was sent successfully.");
                PushToast(ToastTone::Success, "Rocket League is starting",
                          "The request was handed to the selected launcher.");
            }
        } else {
            if(!failureReported_ || !failureReported_->load())LogError("Launch", result.second);
            lastLaunchError_ = PublicError(result.second);
            app::RequestWindowAttention();
            PushToast(ToastTone::Error, "Launch failed", result.second.c_str());
        }
        app::EndDiagnosticAttempt(diagnosticAttempt_);
        diagnosticAttempt_.clear();
    }
    // RS-L05: the launcher accepted the request but the game never started.
    if (gameStartWatch_ && gameStartWatch_->load() != 0) {
        if (gameStartWatch_->load() == 2) {
            LogWarningDetailed("Launch", kGameNotStarted,
                GameNotStartedTechnical(watchedLauncher_, kGameStartWaitSeconds));
            lastLaunchError_ = kGameNotStarted;
            app::RequestWindowAttention();
            PushToast(ToastTone::Warning, "Rocket League did not start", kGameNotStarted);
        }
        gameStartWatch_.reset();
    }
    app::LaunchState& s = context.state->launch;
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    backend::SetSaveProfilePlatform(s.platform);
    ImRect scrollRegion = content;

    ImGui::SetCursorScreenPos(scrollRegion.Min);
    if (BeginScrollArea("##launchScroll", scrollRegion.GetSize())) {
        ImRect area = PageColumn(scrollRegion.GetWidth());
        const float width = area.GetWidth();

        const ImRect header = TakeTop(
            area, PageHeaderHeight("Choose where Rocket League is installed, then launch.", width));
        PageHeader(header, app::Tr("Launch Rocket League"),
                   "Choose where Rocket League is installed, then launch.");

        if (!lastLaunchError_.empty()) {
            const float padX = m.xl;
            const float padY = m.md;
            ButtonOptions dismissOpt;
            dismissOpt.size = ButtonSize::Small;
            dismissOpt.variant = ButtonVariant::Ghost;
            const float dismissW = ButtonWidth("Dismiss", dismissOpt);
            const float textW = std::max(120.0f * scale, width - padX * 2.0f - dismissW - m.md);
            const float titleH = type::LineHeight(type::Role::BodyStrong);
            const float bodyH = draw::TextWrappedHeight(type::Role::Secondary, textW, lastLaunchError_.c_str());
            const float bannerH = padY * 2.0f + titleH + m.xxs + bodyH;
            const ImRect banner = TakeTop(area, bannerH);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(banner.Min, banner.Max, c.errorSubtle, m.radiusMd);
            dl->AddRect(banner.Min, banner.Max, c.errorBorder, m.radiusMd);
            const ImRect inner = Inset(banner, padX, padY);
            draw::Text(dl, type::Role::BodyStrong, inner.Min, c.error, "Last launch error");
            draw::TextWrapped(dl, type::Role::Secondary,
                              ImVec2(inner.Min.x, inner.Min.y + titleH + m.xxs),
                              textW, c.textPrimary, lastLaunchError_.c_str());
            const ImRect btnBox(inner.Max.x - dismissW, inner.Min.y,
                                inner.Max.x, inner.Min.y + ButtonHeight(dismissOpt.size));
            if (Button("##dismissLaunchError", btnBox, "Dismiss", dismissOpt)) {
                lastLaunchError_.clear();
            }
            SkipTop(area, m.lg);
        }

        const std::vector<backend::PlatformStatus>& platforms =
            context.services.launch->Platforms();
        const auto selected = std::find_if(platforms.begin(), platforms.end(),
            [&](const backend::PlatformStatus& p) { return p.platform == s.platform; });
        const bool detected = selected != platforms.end() && selected->detected;
        const backend::GameStatus& game = context.services.game->Status();

        // --- launch command ------------------------------------------------
        {
            const bool stacked = width < 700.0f * scale;
            const float actionHeight = ButtonHeight(ButtonSize::Medium);
            const float actionWidth = std::min(width - m.x3l * 2.0f, std::round(286.0f * scale));
            const float copyWidth = width - m.x3l * 2.0f - (stacked ? 0.0f : actionWidth + m.x4l);
            const std::string detail = detected && selected != platforms.end()
                ? "RocketSwap will prepare your equipped items and local visual setup before handing the game to " +
                      std::string(backend::PlatformLabel(s.platform)) + "."
                : "Select a detected launcher below or confirm your Rocket League location in Settings.";
            const float copyHeight = type::LineHeight(type::Role::PageTitle) + m.sm +
                draw::TextWrappedHeight(type::Role::Body, copyWidth, detail.c_str());
            const float bodyHeight = stacked ? copyHeight + m.xl + actionHeight :
                std::max(copyHeight, actionHeight);
            const ImRect hero = TakeTop(area, std::ceil(bodyHeight + m.x3l * 2.0f));
            ImDrawList* dl = ImGui::GetWindowDrawList();
            draw::Panel(dl, hero, c.surfaceRaised, c.border, m.radiusXl);
            const ImRect inner = Inset(hero, m.x3l);
            ImRect action = stacked ? LeftCenter(inner, ImVec2(actionWidth, actionHeight)) :
                RightCenter(inner, ImVec2(actionWidth, actionHeight));
            if (stacked) action = Offset(action, 0.0f, inner.Max.y - action.Max.y);
            ButtonOptions close; close.variant = ButtonVariant::Danger;
            close.disabled = launching_ || backend::launchPreparing.load() || s.closing || s.closeRequested || backend::carColorsBusy.load();
            const char* closeLabel = s.closing || s.closeRequested ? "Closing..." : "Close";
            const ImRect closeBox = TakeRight(action, std::max(86.0f * scale, ButtonWidth(closeLabel, close)));
            if (Button("##closeRocketLeague", closeBox, closeLabel, close)) {
                s.closeRequested = true;
                launchLockedUntil_ = {};
            }

            ButtonOptions launch;
            launch.variant = ButtonVariant::Primary;
            launch.size = ButtonSize::Medium;
            launch.leadingIcon = icons::Icon::Launch;
            const bool launchLocked = std::chrono::steady_clock::now() < launchLockedUntil_;
            launch.disabled = !detected || launching_ || launchLocked || game.running || s.closing || s.closeRequested;
            const char* launchLabel = game.running ? app::Tr("Running") :
                launching_ ? app::Tr("Preparing launch...") : launchLocked ? app::Tr("Starting...") :
                app::Tr("Launch game");
            action.Max.x -= m.sm;
            if (Button("##launchGame", action, launchLabel, launch)) {
                lastLaunchError_.clear();
                ClearConsole();
                LogInfo("Launch", std::string("Preparing Rocket League through ") +
                                  backend::PlatformLabel(s.platform) + ".");
                auto* titles = context.services.titles;
                auto* launcher = context.services.launch;
                auto* swaps = context.services.swaps;
                auto* gameService = context.services.game;
                launcher->SetPreferred(s.platform);
                const auto assets = std::filesystem::u8path(context.assetsDir);
                const auto platform = s.platform;
                const bool launchWithJoyToKey = launcher->JoyToKeyInstalled() &&
                                                launcher->JoyToKeyEnabled();
                launching_ = true;
                // Reports raised while this launch runs share one attempt ID.
                diagnosticAttempt_ = app::BeginDiagnosticAttempt();
                failureReported_=std::make_shared<std::atomic_bool>(false);const auto failureReported=failureReported_;
                // One game folder for the whole attempt: preparation and its
                // rollback both use this copy, never a later re-read.
                const auto gameRoot = std::make_shared<std::string>();
                launchTask_ = std::async(std::launch::async,
                    [titles, launcher, swaps, gameService, assets, platform, launchWithJoyToKey,failureReported,gameRoot] {
                    auto res = backend::PrepareLaunch(
                        [titles] { return titles->StartPreparedProxy() ? std::string{} : titles->LastError(); },
                        [swaps, gameService, assets, platform, gameRoot] {
                            // The launcher selection is locked from here on; make sure
                            // it is the one this attempt will launch.
                            if (backend::SelectedSaveProfilePlatform() != platform)
                                return std::make_pair(false, std::string("The selected launcher changed while RocketSwap was preparing. Retry Launch. [RS-L01]"));
                            // The helpers need verified game keys before anything is prepared.
                            if (const auto keys = update::EnsureGameKeys(assets); !keys.ok)
                                return std::make_pair(false, keys.message);
                            gameService->Refresh();
                            const backend::GameStatus game = gameService->Status();
                            if (game.running)
                                return std::make_pair(false, std::string("Close Rocket League before launching."));
                            if (!game.installed || game.installPath.empty())
                                return std::make_pair(false, std::string("Rocket League's game folder was not found. Select its folder in Settings before launching. [RS-F02]"));
                            *gameRoot = game.installPath;
                            // Unwind the previous session before building the new
                            // base. Restore in reverse order: titles, custom
                            // cars, palette, then underglow.
                            if (!swaps->RestoreSessionFiles())
                                return std::make_pair(false, swaps->LastError());
                            const auto recoveredTrainer = backend::RestoreAerialTrainer(assets);
                            if (!recoveredTrainer.first) return recoveredTrainer;
                            const auto recoveredCars = backend::RestoreCustomCars(assets);
                            if (!recoveredCars.first) return recoveredCars;
                            const auto recoveredMatchMap = backend::RestoreMatchMap(assets, std::filesystem::u8path(*gameRoot));
                            if (!recoveredMatchMap.first) return recoveredMatchMap;
                            const auto previousAppearance = backend::RestoreAppearance(assets);
                            if (!previousAppearance.first) return previousAppearance;
                            const auto previousTrim = backend::RestoreWheelTrim(assets);
                            if (!previousTrim.first) return previousTrim;
                            const auto previousColors = backend::RestoreCarColors(*gameRoot, assets);
                            if (!previousColors.first) return previousColors;
                            auto recoveredGlow = backend::RestoreNativeUnderglow(assets, std::filesystem::u8path(*gameRoot));
                            if (!recoveredGlow.first) {
                                // A custom decal applied over Underglow's copy of the
                                // No Decal body blocks this restore; repair that case.
                                const auto settled = CustomTexturesPage::SettleDecalUnderUnderglow(assets, *gameRoot);
                                if (settled.first) {
                                    if (settled.second.rfind(CustomTexturesPage::kDecalNotReapplied, 0) == 0)
                                        LogWarning("Custom decal", settled.second);
                                    else
                                        LogInfo("Custom decal", settled.second);
                                    recoveredGlow = settled;
                                }
                            }
                            if (!recoveredGlow.first) return recoveredGlow;
                            const auto underglow = backend::PrepareNativeUnderglow(std::filesystem::u8path(*gameRoot), assets);
                            if (!underglow.first) return underglow;
                            // Game files that are not a verified version (a car changed by
                            // a game update, or a TAGame.upk changed elsewhere) are skipped
                            // with an RS-P05 notice after the first line; say so instead
                            // of failing launch.
                            if (const auto skipped = backend::ReadSkippedFeature(underglow.second)) {
                                // A custom decal changes the No Decal body on purpose;
                                // Underglow leaves that one file alone.
                                if (CustomTexturesPage::CustomDecalApplied() &&
                                    skipped->detail.find(" skipped=1 package=body_grain_SF.upk ") != std::string::npos)
                                    LogInfo("Underglow & Camber", "Underglow leaves the No Decal body to your custom decal.");
                                else
                                    LogWarningDetailed("Underglow & Camber", skipped->message, skipped->detail);
                            }
                            const auto colors = backend::PrepareCarColors(*gameRoot, assets);
                            if (!colors.first) return colors;
                            const auto wheelTrim = backend::PrepareWheelTrim(std::filesystem::u8path(*gameRoot), assets);
                            if (!wheelTrim.first) return wheelTrim;
                            const auto appearance = backend::PrepareAppearance(std::filesystem::u8path(*gameRoot), assets);
                            if (!appearance.first) return appearance;
                            const auto customCars = backend::PrepareCustomCars(std::filesystem::u8path(*gameRoot), assets);
                            if (!customCars.first) return customCars;
                            const auto matchMap = backend::PrepareMatchMap(std::filesystem::u8path(*gameRoot), assets);
                            if (!matchMap.first) return matchMap;
                            // Applied last on TAGame.upk, so it is restored first.
                            const auto aerialTrainer = backend::PrepareAerialTrainer(std::filesystem::u8path(*gameRoot), assets);
                            if (!aerialTrainer.first) return aerialTrainer;
                            if (!swaps->ApplyEquipped()) return std::make_pair(false,
                                std::string("Items and titles could not be prepared: ") + swaps->LastError());
                            auto session = backend::PrepareRuntimeSession();
                            // RS-S08: no save yet; launch anyway, items wait for next time.
                            if (session.first && session.second.find("[RS-S08]") != std::string::npos)
                                LogWarning("Items", session.second);
                            return session; },
                        [launcher,swaps,platform,launchWithJoyToKey] {
                            if (launchWithJoyToKey && !launcher->RestartJoyToKey())
                                return std::make_pair(false, launcher->LastError());
                            if (!swaps->VerifyEquipped())
                                return std::make_pair(false, "Equipped swaps changed during launch preparation: " + swaps->LastError());
                            const bool ok=launcher->Launch(platform,{});
                            return std::make_pair(ok,ok ? std::string{} : launcher->LastError()); },
                        [titles,swaps,gameService,assets,gameRoot] {
                            titles->StopPreparedProxy();
                            if(!swaps->RestoreSessionFiles())
                                LogErrorDetailed("Launch","Some changes could not be restored. Use Restore before trying again. [RS-L04]",swaps->LastError());
                            const auto aerialTrainer = backend::RestoreAerialTrainer(assets);
                            if (!aerialTrainer.first) LogError("Aerial Trainer", aerialTrainer.second);
                            const auto customCars = backend::RestoreCustomCars(assets);
                            if (!customCars.first) LogError("Custom Cars", customCars.second);
                            const auto matchMap = backend::RestoreMatchMap(assets,
                                gameRoot->empty() ? std::filesystem::path{} : std::filesystem::u8path(*gameRoot));
                            if (!matchMap.first) LogError("Match Map", matchMap.second);
                            const auto appearance = backend::RestoreAppearance(assets);
                            if (!appearance.first) LogError("Appearance",appearance.second);
                            const auto wheelTrim = backend::RestoreWheelTrim(assets);
                            if (!wheelTrim.first) LogError("Wheel Trim", wheelTrim.second);
                            // The folder this attempt prepared (unset if it failed before choosing one).
                            const auto colors = backend::RestoreCarColors(
                                gameRoot->empty() ? gameService->Status().installPath : *gameRoot, assets);
                            if (!colors.first) LogError("Car Colors", colors.second);
                            const auto underglow = backend::RestoreNativeUnderglow(assets,
                                gameRoot->empty() ? std::filesystem::path{} : std::filesystem::u8path(*gameRoot));
                            if (!underglow.first) LogError("Underglow", underglow.second);
                            const auto inventory = backend::RestoreRuntimeSession();
                            if (!inventory.first) LogError("Session cleanup", inventory.second);
                        },[failureReported](const std::string& failure){
                            if (!failureReported->exchange(true)) {
                                const auto summary = PublicError(failure);
                                const auto evidence = app::CapturedDiagnosticDetail(summary, failure);
                                LogErrorDetailed("Launch", summary, evidence.empty() ? std::string{} :
                                    "Primary launch failure before rollback:\n" + evidence);
                            }
                        });
                    if (!res.first) app::RequestWindowAttention();
                    return res;
                });
            }

            ImRect copy = LeftCenter(inner, ImVec2(copyWidth, copyHeight));
            if (stacked) copy = Offset(copy, 0.0f, inner.Min.y - copy.Min.y);
            draw::TextIn(dl, type::Role::PageTitle,
                         TakeTop(copy, type::LineHeight(type::Role::PageTitle)), c.textPrimary,
                         backend::PlatformLabel(s.platform));
            SkipTop(copy, m.sm);
            draw::TextWrapped(dl, type::Role::Body, copy.Min, copy.GetWidth(),
                              c.textSecondary, detail.c_str());
        }

        SkipTop(area, m.xl);

        // --- platforms -----------------------------------------------------
        {
            const ImRect heading =
                TakeTop(area, SectionHeadingHeight("Launch platform", nullptr, width) + m.md);
            SectionHeading(heading, "Launch platform", nullptr);
            const GridSpec grid =
                ComputeGrid(width, std::round(210.0f * scale), m.lg, 1, 3);
            const float cardHeight = std::round(84.0f * scale);
            for (size_t i = 0; i < platforms.size(); ++i) {
                const int column = static_cast<int>(i) % grid.columns;
                const int row = static_cast<int>(i) / grid.columns;
                const ImRect card(area.Min.x + (grid.cellWidth + grid.gap) * column,
                                  area.Min.y + (cardHeight + grid.gap) * row,
                                  area.Min.x + (grid.cellWidth + grid.gap) * column + grid.cellWidth,
                                  area.Min.y + (cardHeight + grid.gap) * row + cardHeight);
                char id[48];
                std::snprintf(id, sizeof(id), "##platform%zu", i);
                // The launcher cannot change while a launch is being prepared.
                if (PlatformCard(id, card, context, platforms[i],
                                 s.platform == platforms[i].platform) &&
                    !launching_ && !backend::LaunchSelectionLocked()) {
                    s.platform = platforms[i].platform;
                    context.services.launch->SetPreferred(s.platform);
                }
            }
            const int rows =
                (static_cast<int>(platforms.size()) + grid.columns - 1) / grid.columns;
            SkipTop(area, (cardHeight + grid.gap) * rows - grid.gap);
        }

        SkipTop(area, PageBottomPadding());
        ReserveTo(area.Min.y);
    }
    EndScrollArea();
}

}  // namespace rs::ui
