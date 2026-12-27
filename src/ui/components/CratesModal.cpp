#include "ui/components/CratesModal.h"

#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <string>
#include <vector>

#include "app/HolidayEvent.h"
#include "ui/components/Button.h"
#include "ui/components/Modal.h"
#include "ui/components/Panel.h"
#include "ui/components/Toast.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {

void OpenCratesWebsite() {
    const auto result = reinterpret_cast<INT_PTR>(ShellExecuteW(
        nullptr, L"open", L"https://rocketswap.dev/crates", nullptr, nullptr, SW_SHOWNORMAL));
    if (result <= 32) PushToast(ToastTone::Error, "Could not open website", "Visit rocketswap.dev/crates in your browser.");
}

const char* EventCrateNote() {
    // Secret Santa closes on the last day of the Holiday '26 event.
    return app::HolidayEvent::IsActive() ? "Secret Santa is open until January 5." : nullptr;
}

void DrawCrateRow(const ImRect& bounds, PageContext& context) {
    std::vector<const char*> crates{"images/crates/swap-lab.png", "images/crates/alpha-vault.png",
                                    "images/crates/patch-day.png", "images/crates/mystery.png"};
    if (EventCrateNote()) crates.insert(crates.begin() + 2, "images/crates/secret-santa.png");
    const auto& m = theme::M();
    const float gap = m.sm;
    const float width = (bounds.GetWidth() - gap * static_cast<float>(crates.size() - 1)) / static_cast<float>(crates.size());
    ImRect row = bounds;
    for (const char* crate : crates) {
        const ImRect box = TakeLeft(row, width);
        row.Min.x += gap;
        if (const auto image = context.Image(crate); image.valid())
            draw::ImageContain(ImGui::GetWindowDrawList(), image.id, image.size, box);
    }
}

bool DrawCratesModal(app::CratesAnnouncement& announcement, PageContext& context, bool canPresent) {
    constexpr char id[] = "##cratesAnnouncement";
    const bool alreadyOpen = ImGui::IsPopupOpen(id);
    const bool otherPopup = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    if (!alreadyOpen && announcement.Poll(canPresent && !otherPopup)) OpenModal(id);
    if (!ImGui::IsPopupOpen(id)) return false;

    const auto& c = theme::C();
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    const float width = std::min(680.0f * scale, ImGui::GetMainViewport()->Size.x - 40.0f * scale);
    const float innerWidth = width - m.xxl * 2.0f;
    const char* message = "Open crates on our website, win titles and equip them in Rocket League. "
                          "All other RocketSwap users will see them!";
    struct Point { icons::Icon icon; const char* title; const char* detail; };
    const Point points[] = {
        {icons::Icon::Clock, "Free for everyone", "You get new keys every day."},
        {icons::Icon::Gift, "Special event crates",
         EventCrateNote() ? EventCrateNote() : "Only open for a limited time."},
        {icons::Icon::Titles, "Equip your titles", "Go to Titles > Crates titles."},
    };
    const float messageHeight = draw::TextWrappedHeight(type::Role::ReadingBody, innerWidth, message);
    const float cratesHeight = std::round(118.0f * scale);
    const float pointGap = m.sm;
    const float pointWidth = (innerWidth - pointGap * 2.0f) / 3.0f;
    const float pointTextWidth = pointWidth - m.md * 2.0f;
    float detailHeight = 0.0f;
    for (const auto& point : points)
        detailHeight = std::max(detailHeight, draw::TextWrappedHeight(type::Role::Caption, pointTextWidth, point.detail));
    const float iconSize = m.iconMd;
    const float titleHeight = type::LineHeight(type::Role::BodyStrong);
    const float pointHeight = m.md * 2.0f + iconSize + m.sm + titleHeight + m.xs + detailHeight;
    const float captionHeight = type::LineHeight(type::Role::Caption);
    const float barHeight = 6.0f * scale;
    const float bodyHeight = cratesHeight + m.lg + messageHeight + m.lg + pointHeight + m.lg + captionHeight + m.xs + barHeight;

    ModalOptions options;
    options.title = "New: crates are here!";
    options.icon = icons::Icon::Gift;
    options.width = width;
    // The only dismissal path is the footer button after the full countdown.
    options.showCloseButton = false;
    options.closeOnEscape = false;
    const ModalFrame frame = BeginModal(id, options, bodyHeight, ButtonHeight(ButtonSize::Large));
    if (!frame.open) return false;
    announcement.Presented();
    const int remaining = announcement.Remaining();
    const bool unlocked = announcement.CanClose();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImRect body = frame.body;

    const ImRect crates = TakeTop(body, cratesHeight);
    Surface(crates, SurfaceLevel::Inset, m.radiusMd);
    DrawCrateRow(Inset(crates, m.lg, m.md), context);
    SkipTop(body, m.lg);
    draw::TextWrapped(dl, type::Role::ReadingBody, TakeTop(body, messageHeight).Min, innerWidth, c.textPrimary, message);
    SkipTop(body, m.lg);

    ImRect row = TakeTop(body, pointHeight);
    for (const auto& point : points) {
        const ImRect card = TakeLeft(row, pointWidth);
        row.Min.x += pointGap;
        Surface(card, SurfaceLevel::Inset, m.radiusMd);
        ImRect inner = Inset(card, m.md);
        icons::Draw(dl, point.icon, TakeTop(inner, iconSize).Min, iconSize, c.accent);
        SkipTop(inner, m.sm);
        draw::TextIn(dl, type::Role::BodyStrong, TakeTop(inner, titleHeight), c.textPrimary, point.title, draw::Align::Left);
        SkipTop(inner, m.xs);
        draw::TextWrapped(dl, type::Role::Caption, inner.Min, pointTextWidth, c.textSecondary, point.detail);
    }

    SkipTop(body, m.lg);
    const std::string countdown = unlocked ? "You can now close this."
        : "Close unlocks in " + std::to_string(remaining) + (remaining == 1 ? " second" : " seconds");
    draw::TextIn(dl, type::Role::Caption, TakeTop(body, captionHeight), c.textSecondary, countdown.c_str(), draw::Align::Center);
    SkipTop(body, m.xs);
    const ImRect track = TakeTop(body, barHeight);
    draw::Rect(dl, track, c.accentSubtle, barHeight * 0.5f);
    if (announcement.Progress() > 0.0f)
        draw::Rect(dl, ImRect(track.Min, ImVec2(track.Min.x + track.GetWidth() * announcement.Progress(), track.Max.y)), c.accent, barHeight * 0.5f);

    ImRect footer = frame.footer;
    ButtonOptions open;
    open.variant = ButtonVariant::Primary;
    open.size = ButtonSize::Large;
    open.trailingIcon = icons::Icon::ExternalLink;
    if (Button("##cratesPopupOpen", TakeLeft(footer, footer.GetWidth() * 0.62f), "Open crates", open)) OpenCratesWebsite();
    footer.Min.x += m.lg;
    ButtonOptions close;
    close.size = ButtonSize::Large;
    close.disabled = !unlocked;
    const std::string label = unlocked ? "Close" : "Close (" + std::to_string(remaining) + "s)";
    const bool dismissed = Button("##cratesPopupClose", footer, label.c_str(), close) && unlocked;
    if (dismissed) {
        announcement.Dismiss();
        CloseModal();
    }
    EndModal(frame);
    return dismissed;
}

}  // namespace rs::ui
