#include "ui/pages/UpdatesPage.h"

#include <windows.h>

#include <algorithm>
#include <chrono>

#include "app/UpdateService.h"
#include "ui/components/Button.h"
#include "ui/components/PageHeader.h"
#include "ui/components/Panel.h"
#include "ui/components/StatusBadge.h"
#include "ui/components/Toast.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {

void UpdatesPage::Check() {
    if (checking_ || installing_) return;
    checking_ = true;
    checked_ = false;
    error_.clear();
    check_ = std::async(std::launch::async, app::UpdateService::Check);
}

void UpdatesPage::Install() {
    if (installing_ || !updateAvailable_ || manifest_.packageUrl.empty()) return;
    installing_ = true;
    error_.clear();
    installProgress_.store(0);
    const app::UpdateManifest manifest = manifest_;
    install_ = std::async(std::launch::async, [this, manifest] {
        return app::UpdateService::DownloadAndInstall(manifest, [this](int value) {
            installProgress_.store(value);
        });
    });
}

void UpdatesPage::Draw(const ImRect& content, PageContext&) {
    if (!checking_ && !checked_) Check();
    if (checking_ && check_.valid() && check_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        app::UpdateCheckResult result = check_.get();
        checking_ = false;
        checked_ = true;
        if (result.success) {
            manifest_ = result.manifest;
            latest_ = result.manifest.version;
            updateAvailable_ = result.updateAvailable;
        } else {
            latest_.clear();
            updateAvailable_ = false;
            error_ = result.error;
        }
    }
    if (installing_ && install_.valid() &&
        install_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const app::UpdateInstallResult result = install_.get();
        installing_ = false;
        if (result.success) {
            PushToast(ToastTone::Success, "Update downloaded",
                      "RocketSwap is closing so the updater can finish.");
            PostQuitMessage(0);
        } else {
            error_ = result.error;
            PushToast(ToastTone::Error, "Update failed", error_.c_str());
        }
    }
    const auto& c = theme::C();
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##updatesScroll", content.GetSize())) {
        EndScrollArea();
        return;
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImRect area = PageColumn(content.GetWidth(), m.pageWideMaxWidth);
    PageHeader(TakeTop(area, PageHeaderHeight(nullptr, area.GetWidth())), "Updates", nullptr);
    SkipTop(area, m.xl);

    const bool busy = checking_ || installing_;
    const std::string status = installing_ ? ("Downloading update: " + std::to_string(installProgress_.load()) + "%") :
        checking_ ? "Checking for the latest version..." : !error_.empty() ? error_ :
        updateAvailable_ ? ("Version " + latest_ + " is ready to install.") : "You're running the latest version.";
    const char* actionLabel = installing_ ? "Updating..." : checking_ ? "Checking..." :
        updateAvailable_ ? "Update now" : "Check for updates";
    ButtonOptions action;
    action.variant = ButtonVariant::Primary;
    action.disabled = busy;
    const float actionWidth = std::max(ButtonWidth(actionLabel, action), 156.0f * scale);
    const float buttonHeight = ButtonHeight(action.size);
    const bool compact = area.GetWidth() < 560.0f * scale;
    const float textWidth = area.GetWidth() - m.xl * 2 - (compact ? 0 : actionWidth + m.x3l);
    const float labelHeight = type::LineHeight(type::Role::Caption);
    const float versionHeight = type::LineHeight(type::Role::Display);
    const float statusHeight = draw::TextWrappedHeight(type::Role::Body, textWidth, status.c_str());
    const float textHeight = labelHeight + m.sm + versionHeight + m.sm + statusHeight;
    const float panelHeight = std::max(132.0f * scale,
        textHeight + m.xl * 2 + (compact ? buttonHeight + m.lg : 0) + (installing_ ? m.lg : 0));
    ImRect panel = TakeTop(area, std::round(panelHeight));
    Surface(panel, SurfaceLevel::Raised, m.radiusLg);
    draw::Rect(dl, ImRect(panel.Min.x, panel.Min.y + m.lg,
                         panel.Min.x + 3.0f * scale, panel.Max.y - m.lg), c.accent, 1.5f * scale);
    ImRect in = Inset(panel, m.xl, m.xl);
    ImRect text = in;
    text.Max.x = text.Min.x + textWidth;
    draw::TextIn(dl, type::Role::Caption, TakeTop(text, labelHeight), c.textTertiary,
                 "INSTALLED VERSION", draw::Align::Left);
    SkipTop(text, m.sm);
    const std::string version = app::UpdateService::CurrentVersion();
    draw::TextIn(dl, type::Role::Display, TakeTop(text, versionHeight), c.textPrimary,
                 version.c_str(), draw::Align::Left);
    SkipTop(text, m.sm);
    draw::TextWrapped(dl, type::Role::Body, TakeTop(text, statusHeight).Min, textWidth,
                     !error_.empty() ? c.error : updateAvailable_ ? c.accent : c.textSecondary,
                     status.c_str());
    const ImRect actionBox = compact
        ? ImRect(in.Min.x, text.Min.y + m.lg, in.Min.x + std::min(actionWidth, in.GetWidth()),
                 text.Min.y + m.lg + buttonHeight)
        : RightCenter(in, ImVec2(actionWidth, buttonHeight));
    if (Button("##updateAction", actionBox, actionLabel, action)) {
        if (updateAvailable_) Install(); else Check();
    }
    if (installing_) {
        const ImRect track(in.Min.x, panel.Max.y - 8.0f * scale,
                           in.Max.x, panel.Max.y - 5.0f * scale);
        draw::Rect(dl, track, c.borderSubtle, 1.5f * scale);
        const float progress = std::clamp(installProgress_.load() / 100.0f, 0.0f, 1.0f);
        if (progress > 0) draw::Rect(dl, ImRect(track.Min, ImVec2(track.Min.x + track.GetWidth() * progress,
                                                              track.Max.y)), c.accent, 1.5f * scale);
    }
    SkipTop(area, m.x3l);
    publishedUpdates_.DrawCards(area, 2, true);
    SkipTop(area, PageBottomPadding());
    ReserveTo(area.Min.y);
    EndScrollArea();
    publishedUpdates_.DrawReader();
}

}  // namespace rs::ui
