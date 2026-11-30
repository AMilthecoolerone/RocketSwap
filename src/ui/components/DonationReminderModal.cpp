#include "ui/components/DonationReminderModal.h"

#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <string>

#include "ui/components/Button.h"
#include "ui/components/Modal.h"
#include "ui/components/Toast.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
bool DrawDonationReminderModal(app::DonationReminder& reminder, bool canPresent) {
    constexpr char id[] = "##donationReminder";
    const bool alreadyOpen = ImGui::IsPopupOpen(id);
    const bool otherPopup = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    if (!alreadyOpen && reminder.Poll(canPresent && !otherPopup)) OpenModal(id);
    if (!ImGui::IsPopupOpen(id)) return false;

    const auto& c = theme::C();
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    const float width = std::min(540.0f * scale, ImGui::GetMainViewport()->Size.x - 40.0f * scale);
    const float innerWidth = width - m.xxl * 2.0f;
    const char* message = "Rocket Swap is free for everyone. Donations help us keep developing updates and cover hosting costs.";
    const char* optional = "Donating is completely optional. Thank you for being part of Rocket Swap!";
    const float firstHeight = draw::TextWrappedHeight(type::Role::ReadingBody, innerWidth, message);
    const float optionalHeight = draw::TextWrappedHeight(type::Role::Body, innerWidth, optional);
    const float numberHeight = type::LineHeight(type::Role::NumericLarge);
    const float captionHeight = type::LineHeight(type::Role::BodyStrong);
    const float barHeight = 8.0f * scale;
    const float bodyHeight = firstHeight + m.lg + optionalHeight + m.xxl + numberHeight +
                             m.sm + captionHeight + m.lg + barHeight;
    ModalOptions options;
    options.title = "Help keep Rocket Swap free";
    options.icon = icons::Icon::Heart;
    options.width = width;
    // The only dismissal path is the footer button after the full countdown.
    options.showCloseButton = false;
    options.closeOnEscape = false;
    const ModalFrame frame = BeginModal(id, options, bodyHeight, ButtonHeight(ButtonSize::Large));
    if (!frame.open) return false;
    reminder.Presented();
    const int remaining = reminder.Remaining();
    const bool unlocked = reminder.CanClose();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImRect body = frame.body;
    draw::TextWrapped(dl, type::Role::ReadingBody, TakeTop(body, firstHeight).Min, innerWidth, c.textPrimary, message);
    SkipTop(body, m.lg);
    draw::TextWrapped(dl, type::Role::Body, TakeTop(body, optionalHeight).Min, innerWidth, c.textSecondary, optional);
    SkipTop(body, m.xxl);
    const std::string seconds = unlocked ? "Ready" : std::to_string(remaining) + "s";
    draw::TextIn(dl, type::Role::NumericLarge, TakeTop(body, numberHeight), c.accent, seconds.c_str(), draw::Align::Center);
    SkipTop(body, m.sm);
    const std::string explanation = unlocked ? "You can now close this reminder." : "Close unlocks in " + std::to_string(remaining) + (remaining == 1 ? " second" : " seconds");
    draw::TextIn(dl, type::Role::BodyStrong, TakeTop(body, captionHeight), c.textSecondary, explanation.c_str(), draw::Align::Center);
    SkipTop(body, m.lg);
    const ImRect track = TakeTop(body, barHeight);
    draw::Rect(dl, track, c.accentSubtle, barHeight * 0.5f);
    if (reminder.Progress() > 0.0f)
        draw::Rect(dl, ImRect(track.Min, ImVec2(track.Min.x + track.GetWidth() * reminder.Progress(), track.Max.y)), c.accent, barHeight * 0.5f);

    ImRect footer = frame.footer;
    const float half = (footer.GetWidth() - m.lg) * 0.5f;
    ButtonOptions donate;
    donate.variant = ButtonVariant::Primary;
    donate.size = ButtonSize::Large;
    donate.leadingIcon = icons::Icon::Heart;
    if (Button("##reminderDonate", TakeLeft(footer, half), "Donate", donate)) {
        const auto result = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", L"https://rocketswap.dev/donate", nullptr, nullptr, SW_SHOWNORMAL));
        if (result <= 32) PushToast(ToastTone::Error, "Could not open website", "Visit rocketswap.dev/donate in your browser.");
    }
    footer.Min.x += m.lg;
    ButtonOptions close;
    close.size = ButtonSize::Large;
    close.disabled = !unlocked;
    const std::string label = unlocked ? "Close" : "Close (" + std::to_string(remaining) + "s)";
    const bool dismissed = Button("##reminderClose", footer, label.c_str(), close) && unlocked;
    if (dismissed) {
        reminder.Dismiss();
        CloseModal();
    }
    EndModal(frame);
    return dismissed;
}
}  // namespace rs::ui
