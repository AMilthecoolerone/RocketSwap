#include "ui/components/Toast.h"
#include "app/AppState.h"
#include "app/DiagnosticReporting.h"
#include "app/ProjectLinks.h"
#include "ui/PublicError.h"

#include <windows.h>
#include <shellapi.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <deque>

#include "ui/components/IconButton.h"
#include "ui/core/Anim.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

constexpr float kLifetime = 4.6f;
constexpr float kErrorLifetime = 9.0f;
constexpr float kFadeOut = 0.28f;
constexpr int kMaxVisible = 3;

struct Toast {
    ToastTone tone;
    std::string title;
    std::string message;
    float age = 0.0f;
    float copiedTimer = 0.0f;
    bool dismissed = false;
    float appear = 0.0f;
    float slot = -1.0f;  // animated stack position
    unsigned int serial = 0;
    bool progress = false;
};

float LifetimeFor(const Toast& toast) {
    return toast.tone == ToastTone::Error ? kErrorLifetime : kLifetime;
}

std::string BestErrorCopyText(const Toast& toast) {
    if (!toast.message.empty()) {
        const auto reports = app::RecentDiagnosticReports();
        for (const auto& report : reports) {
            if (report.json.empty()) continue;
            if (report.message == toast.message || PublicError(report.message) == toast.message) {
                return report.json;
            }
        }
    }
    if (toast.message.empty()) return toast.title;
    return toast.title + ": " + toast.message;
}

std::deque<Toast> g_toasts;
unsigned int g_serial = 1;

icons::Icon IconFor(ToastTone tone) {
    switch (tone) {
        case ToastTone::Success: return icons::Icon::CheckCircle;
        case ToastTone::Warning: return icons::Icon::Warning;
        case ToastTone::Error: return icons::Icon::ErrorCircle;
        case ToastTone::Info:
        default: return icons::Icon::Info;
    }
}

ImU32 AccentFor(ToastTone tone) {
    const theme::Palette& c = theme::C();
    switch (tone) {
        case ToastTone::Success: return c.accent;
        case ToastTone::Warning: return c.warning;
        case ToastTone::Error: return c.error;
        case ToastTone::Info:
        default: return c.accent;
    }
}

}  // namespace

void PushToast(ToastTone tone, std::string title, std::string message) {
    if (tone==ToastTone::Error || tone==ToastTone::Warning) {
        message=PublicError(message);
        if(PublicError(title)!=title) title="Operation failed";
    }
    for (Toast& existing : g_toasts) {
        if (!existing.dismissed && existing.tone == tone && existing.title == title &&
            existing.message == message) {
            existing.age = 0.0f;
            return;
        }
    }
    Toast toast;
    toast.tone = tone;
    toast.title = std::move(title);
    toast.message = std::move(message);
    toast.serial = g_serial++;
    g_toasts.push_back(std::move(toast));
    while (g_toasts.size() > static_cast<size_t>(kMaxVisible)) {
        g_toasts.pop_front();
    }
}

void ClearToasts() {
    g_toasts.clear();
}

unsigned int PushProgressToast(std::string title, std::string message) {
    PushToast(ToastTone::Info, std::move(title), std::move(message));
    g_toasts.back().progress = true;
    return g_toasts.back().serial;
}

void FinishProgressToast(unsigned int id) {
    for (auto& toast : g_toasts) if (toast.serial == id) {
        toast.progress = false;
        toast.dismissed = true;
    }
}

void DrawToasts() {
    for (auto& toast : g_toasts) if (toast.progress) toast.age = 0.0f;
    if (g_toasts.empty()) {
        return;
    }
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    const float dt = ImGui::GetIO().DeltaTime;

    const float width = std::round(std::min(400.0f * scale, ImGui::GetMainViewport()->Size.x - m.x3l * 2));
    const float margin = m.x3l;
    const float gap = m.md;
    const float padding = m.xl;

    const ImGuiViewport* viewport = ImGui::GetMainViewport();

    // Measure first so the stack can be laid out from the bottom up.
    struct Layout {
        float height;
        float textHeight;
    };
    std::vector<Layout> layouts(g_toasts.size());
    const float badgeSize = m.x4l;
    const float closeSize = m.controlSm - 4.0f;
    const float actionRowH = std::round(26.0f * scale);
    for (size_t i = 0; i < g_toasts.size(); ++i) {
        const float iconSpace = (g_toasts[i].tone == ToastTone::Success || g_toasts[i].tone == ToastTone::Info) ? 0.0f : badgeSize + m.lg;
        const float textWidth = width - padding * 2.0f - iconSpace - closeSize - m.md;
        float height = type::LineHeight(type::Role::BodyStrong);
        float text = 0.0f;
        if (!g_toasts[i].message.empty()) {
            text = draw::TextWrappedHeight(type::Role::Secondary, textWidth,
                                           g_toasts[i].message.c_str());
            height += m.xs + text;
        }
        if (g_toasts[i].tone == ToastTone::Error) {
            height += m.md + actionRowH;
        }
        layouts[i] = {std::round(std::max(height, iconSpace > 0 ? badgeSize : 0.0f) + padding * 2.0f + m.xs), text};
    }

    float totalHeight = 0.0f;
    for (const Layout& layout : layouts) {
        totalHeight += layout.height + gap;
    }

    const ImVec2 hostPos(viewport->Pos.x + viewport->Size.x - width - margin,
                         viewport->Pos.y + viewport->Size.y - totalHeight - margin);

    ImGui::SetNextWindowPos(hostPos);
    ImGui::SetNextWindowSize(ImVec2(width, totalHeight + gap));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);

    ImGui::Begin("##toasts", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                     ImGuiWindowFlags_NoNav);
    // Painted on the foreground list so notifications always sit above the
    // page, whatever the window stacking is; the window above exists only to
    // give the dismiss button something to hit-test against.
    ImDrawList* dl = ImGui::GetForegroundDrawList();

    float y = hostPos.y;
    for (size_t i = 0; i < g_toasts.size(); ++i) {
        Toast& toast = g_toasts[i];
        // Let users read longer messages without racing the dismissal timer.
        if (!ImGui::IsWindowHovered()) toast.age += dt;
        if (toast.copiedTimer > 0.0f) toast.copiedTimer = std::max(0.0f, toast.copiedTimer - dt);

        const float lifetime = LifetimeFor(toast);
        const bool leaving = toast.dismissed || toast.age > lifetime;
        const float targetAppear = leaving ? 0.0f : 1.0f;
        toast.appear = anim::Approach(toast.appear, targetAppear, leaving ? 24.0f : 18.0f, dt);
        if (!leaving && toast.appear > 0.999f) {
            toast.appear = 1.0f;
        }

        const float eased = anim::EaseOutCubic(toast.appear);
        const float slide = (1.0f - eased) * 24.0f * scale;
        const float height = layouts[i].height;

        const ImRect box(std::round(hostPos.x + slide), std::round(y),
                         std::round(hostPos.x + width + slide), std::round(y + height));

        dl->PushClipRectFullScreen();
        draw::Shadow(dl, box, m.radiusLg, 20.0f * scale, eased, ImVec2(0.0f, 6.0f));
        dl->PopClipRect();

        draw::Rect(dl, box, theme::WithAlpha(c.surfaceRaised, eased), m.radiusLg);
        draw::RectOutline(dl, box, theme::WithAlpha(c.borderSubtle, eased), m.radiusLg);

        const ImU32 accent = AccentFor(toast.tone);
        ImRect content = Inset(box, padding, padding);

        if (toast.tone != ToastTone::Success && toast.tone != ToastTone::Info) {
        const ImRect badge(content.Min, ImVec2(content.Min.x + badgeSize, content.Min.y + badgeSize));
        draw::Rect(dl, badge, theme::WithAlpha(theme::Mix(c.surfaceRaised, accent, 0.13f), eased), m.radiusMd);
        icons::DrawCentered(dl, IconFor(toast.tone), badge.GetCenter(),
                            m.iconMd, theme::WithAlpha(accent, eased));
        content.Min.x += badgeSize + m.lg;
        }

        // The dismiss control is hit-tested through the host window but painted
        // on the foreground list, so it stays with the rest of the toast.
        ImGui::PushID(static_cast<int>(toast.serial));
        const ImRect closeBox(box.Max.x - padding - closeSize, box.Min.y + padding - 2.0f,
                              box.Max.x - padding, box.Min.y + padding - 2.0f + closeSize);
        const Interaction close = Interactive("##dismiss", closeBox);
        ImGui::PopID();

        if (close.hover > 0.01f) {
            dl->AddCircleFilled(closeBox.GetCenter(), closeBox.GetWidth() * 0.5f,
                                theme::WithAlpha(c.surfaceHover, close.hover * eased), 20);
        }
        icons::DrawCentered(dl, icons::Icon::Close, closeBox.GetCenter(), m.iconSm,
                            theme::WithAlpha(
                                theme::Mix(c.textTertiary, c.textPrimary, close.hover), eased));
        if (close.pressed) {
            toast.dismissed = true;
        }
        content.Max.x = closeBox.Min.x - m.md;

        draw::TextIn(dl, type::Role::BodyStrong,
                     ImRect(content.Min.x, content.Min.y, content.Max.x,
                            content.Min.y + type::LineHeight(type::Role::BodyStrong)),
                     theme::WithAlpha(c.textPrimary, eased), toast.title.c_str(),
                     draw::Align::Left, false);
        if (!toast.message.empty()) {
            draw::TextWrapped(dl, type::Role::Secondary,
                              ImVec2(content.Min.x,
                                     content.Min.y + type::LineHeight(type::Role::BodyStrong) +
                                         m.xs),
                              content.GetWidth(), theme::WithAlpha(c.textSecondary, eased),
                              toast.message.c_str());
        }

        if (toast.tone == ToastTone::Error) {
            const float btnY = box.Max.y - padding - m.xs - actionRowH;
            const float btnGap = std::round(6.0f * scale);
            const float rowLeft = box.Min.x + padding;
            const float rowRight = box.Max.x - padding;
            const float btnW = std::floor((rowRight - rowLeft - btnGap * 2.0f) / 3.0f);
            const float iconSz = std::round(13.0f * scale);
            const float iconGap = std::round(5.0f * scale);

            const char* copyLabel = toast.copiedTimer > 0.0f ? "Copied" : "Copy error";
            const char* repairLabel = "Repair";
            const char* discordLabel = "Discord";

            const ImRect copyBox(rowLeft, btnY, rowLeft + btnW, btnY + actionRowH);
            const ImRect repairBox(copyBox.Max.x + btnGap, btnY, copyBox.Max.x + btnGap + btnW, btnY + actionRowH);
            const ImRect discordBox(repairBox.Max.x + btnGap, btnY, rowRight, btnY + actionRowH);

            ImGui::PushID(static_cast<int>(toast.serial));
            const Interaction copyInter = Interactive("##toastCopyError", copyBox);
            const Interaction repairInter = Interactive("##toastRepair", repairBox);
            const Interaction discordInter = Interactive("##toastJoinDiscord", discordBox);
            ImGui::PopID();

            auto drawActionBtn = [&](const ImRect& r, const Interaction& inter,
                                     icons::Icon icon, const char* label,
                                     ImU32 bgBase, ImU32 bgHover, ImU32 borderCol, ImU32 fgCol) {
                const ImU32 bg = theme::Mix(bgBase, bgHover, inter.hover);
                draw::Rect(dl, r, theme::WithAlpha(bg, eased), m.radiusSm);
                draw::RectOutline(dl, r, theme::WithAlpha(borderCol, eased), m.radiusSm);
                const float textW = draw::TextSize(type::Role::ButtonSmall, label).x;
                const float totalW = iconSz + iconGap + textW;
                const float startX = std::round(r.GetCenter().x - totalW * 0.5f);
                const float cy = r.GetCenter().y;
                icons::DrawCentered(dl, icon, ImVec2(startX + iconSz * 0.5f, cy), iconSz,
                                    theme::WithAlpha(fgCol, eased));
                draw::TextIn(dl, type::Role::ButtonSmall,
                             ImRect(startX + iconSz + iconGap, r.Min.y, r.Max.x, r.Max.y),
                             theme::WithAlpha(fgCol, eased), label, draw::Align::Left);
            };

            drawActionBtn(copyBox, copyInter,
                          toast.copiedTimer > 0.0f ? icons::Icon::Check : icons::Icon::Clipboard,
                          copyLabel, c.surface, c.surfaceHover, c.border,
                          toast.copiedTimer > 0.0f ? c.success : c.textPrimary);
            drawActionBtn(repairBox, repairInter, icons::Icon::Wrench, repairLabel,
                          c.surface, c.surfaceHover, c.border, c.textPrimary);
            drawActionBtn(discordBox, discordInter, icons::Icon::Discord, discordLabel,
                          theme::Mix(c.surface, c.accent, 0.22f),
                          theme::Mix(c.surface, c.accent, 0.40f),
                          c.accentBorder, c.textPrimary);

            if (copyInter.pressed) {
                const std::string payload = BestErrorCopyText(toast);
                ImGui::SetClipboardText(payload.c_str());
                toast.copiedTimer = 2.0f;
                toast.age = 0.0f;
            }
            if (repairInter.pressed) {
                toast.dismissed = true;
                app::RequestOpenRepair();
            }
            if (discordInter.pressed) {
                ShellExecuteA(nullptr, "open", ROCKETSWAP_DISCORD_INVITE_URL,
                              nullptr, nullptr, SW_SHOWNORMAL);
            }
        }

        const float remaining = std::clamp(1.0f - toast.age / lifetime, 0.0f, 1.0f);
        const ImRect track(box.Min.x + padding, box.Max.y - m.xs - m.xxs,
                           box.Max.x - padding, box.Max.y - m.xs);
        draw::Rect(dl, track, theme::WithAlpha(c.borderSubtle, eased), m.radiusPill);
        if (toast.progress) {
            const float phase = static_cast<float>(std::fmod(ImGui::GetTime() * 0.7, 1.0));
            const float start = std::max(0.0f, phase * 1.3f - 0.3f);
            const float end = std::min(1.0f, phase * 1.3f);
            draw::Rect(dl, ImRect(ImVec2(track.Min.x + track.GetWidth() * start, track.Min.y),
                ImVec2(track.Min.x + track.GetWidth() * end, track.Max.y)),
                theme::WithAlpha(accent, eased), m.radiusPill);
        } else if (remaining > 0.0f) draw::Rect(dl, ImRect(track.Min, ImVec2(track.Min.x + track.GetWidth() * remaining, track.Max.y)),
                                      theme::WithAlpha(accent, eased * 0.65f), m.radiusPill);

        y += height + gap;
    }

    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();

    // Reap fully faded entries.
    while (!g_toasts.empty()) {
        const Toast& front = g_toasts.front();
        const bool leaving = front.dismissed || front.age > LifetimeFor(front) + kFadeOut;
        if (leaving && front.appear < 0.01f) {
            g_toasts.pop_front();
        } else {
            break;
        }
    }
}

}  // namespace rs::ui
