#include "ui/components/HolidayEventModal.h"

#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <cstdint>
#include <iterator>
#include <string>

#include "ui/components/Button.h"
#include "ui/components/Modal.h"
#include "ui/components/Panel.h"
#include "ui/components/Toast.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

constexpr ImU32 HexCol(uint32_t rgb, uint8_t alpha = 255) {
    return IM_COL32((rgb >> 16) & 0xFFu, (rgb >> 8) & 0xFFu, rgb & 0xFFu, alpha);
}

struct EventRole {
    const char* name;
    const char* detail;
    const char* iconPath;
    uint32_t color;
    uint32_t glow;
};

constexpr EventRole kTierRoles[] = {
    {"Santa's Helper '26", "Any Holiday '26 donation", "images/holiday-roles/santas-helper.png", 0xFFE066u, 0xFF0000u},
    {"Head Toymaker '26",  "$25 CAD Holiday '26 total", "images/holiday-roles/head-toymaker.png", 0x3F79F4u, 0xFACC15u},
    {"Holiday Hero '26",   "$50 CAD Holiday '26 total", "images/holiday-roles/holiday-hero.png",  0xFF0000u, 0x008A03u},
};

constexpr EventRole kReindeerRoles[] = {
    {"Dasher '26",  "Common",   "images/holiday-roles/dasher.png",  0x38BDF8u, 0xBAE6FDu},
    {"Dancer '26",  "Common",   "images/holiday-roles/dancer.png",  0x955BC9u, 0xFDE047u},
    {"Prancer '26", "Common",   "images/holiday-roles/prancer.png", 0xF87171u, 0xF8FAFCu},
    {"Vixen '26",   "Uncommon", "images/holiday-roles/vixen.png",   0x22C55Eu, 0xFB7185u},
    {"Donner '26",  "Uncommon", "images/holiday-roles/donner.png",  0x60A5FAu, 0x686868u},
    {"Cupid '26",   "Rare",     "images/holiday-roles/cupid.png",   0xFF5DA2u, 0xFBCFE8u},
    {"Comet '26",   "Rare",     "images/holiday-roles/comet.png",   0x2268EEu, 0x000000u},
    {"Blitzen '26", "Epic",     "images/holiday-roles/blitzen.png", 0x5561F7u, 0xFACC15u},
    {"Rudolph '26", "Mythic",   "images/holiday-roles/rudolph.png", 0xFF1E38u, 0xFFD700u},
};

constexpr const char* kSpinTiers[] = {
    "$5 -> 3 spins",
    "$10 -> 8 spins",
    "$25 -> 25 spins",
    "$50 -> 100 spins",
    "$100 -> 250 spins",
};

void OpenDonateWebsite() {
    const auto result = reinterpret_cast<INT_PTR>(ShellExecuteW(
        nullptr, L"open", L"https://rocketswap.dev/donate", nullptr, nullptr, SW_SHOWNORMAL));
    if (result <= 32) {
        PushToast(ToastTone::Error, "Could not open website", "Visit rocketswap.dev/donate in your browser.");
    }
}

void DrawRoleIcon(ImDrawList* dl, PageContext& context, const char* path, const ImRect& box) {
    const auto tex = context.Image(path);
    if (tex.valid()) {
        dl->AddImage(tex.id, box.Min, box.Max);
    }
}

}  // namespace

void DrawHolidayEventBanner(const ImRect& bounds, app::HolidayEvent& event, PageContext& context) {
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    ImGui::SetCursorScreenPos(bounds.Min);
    const bool clicked = ImGui::InvisibleButton("##holidayEventBanner", bounds.GetSize());
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    // Festive Christmas red -> pine green gradient background
    const ImU32 bgLeft  = hovered ? HexCol(0x7A1822u) : HexCol(0x63131Bu);
    const ImU32 bgRight = hovered ? HexCol(0x16522Eu) : HexCol(0x104023u);
    dl->AddRectFilledMultiColor(bounds.Min, bounds.Max, bgLeft, bgRight, bgRight, bgLeft);

    // Subtle festive bottom accent border (red -> gold -> green)
    const float borderH = std::max(1.5f, 2.0f * scale);
    const float midX = (bounds.Min.x + bounds.Max.x) * 0.5f;
    dl->AddRectFilledMultiColor(
        ImVec2(bounds.Min.x, bounds.Max.y - borderH),
        ImVec2(midX, bounds.Max.y),
        HexCol(0xEF4444u, 210), HexCol(0xFACC15u, 210),
        HexCol(0xFACC15u, 210), HexCol(0xEF4444u, 210));
    dl->AddRectFilledMultiColor(
        ImVec2(midX, bounds.Max.y - borderH),
        ImVec2(bounds.Max.x, bounds.Max.y),
        HexCol(0xFACC15u, 210), HexCol(0x22C55Eu, 210),
        HexCol(0x22C55Eu, 210), HexCol(0xFACC15u, 210));

    ImRect inner = Inset(bounds, m.xl, m.sm);

    // Festive Rudolph icon on the left
    const float iconSize = 24.0f * scale;
    ImRect iconSlot = TakeLeft(inner, iconSize);
    const ImRect iconBox(iconSlot.Min.x, iconSlot.GetCenter().y - iconSize * 0.5f,
                         iconSlot.Max.x, iconSlot.GetCenter().y + iconSize * 0.5f);
    DrawRoleIcon(dl, context, "images/holiday-roles/rudolph.png", iconBox);
    inner.Min.x += m.sm;

    // Left festive pill badge
    const char* badgeText = "HOLIDAY '26 EVENT";
    const float badgeW = type::Measure(type::Role::Caption, badgeText).x + m.md * 2.0f;
    const float badgeH = 24.0f * scale;
    ImRect badgeSlot = TakeLeft(inner, badgeW);
    const ImRect badge(badgeSlot.Min.x, badgeSlot.GetCenter().y - badgeH * 0.5f,
                       badgeSlot.Max.x, badgeSlot.GetCenter().y + badgeH * 0.5f);
    draw::Rect(dl, badge, HexCol(0xDC2626u), m.radiusSm);
    draw::RectOutline(dl, badge, HexCol(0xFACC15u, 190), m.radiusSm);
    draw::TextIn(dl, type::Role::Caption, badge, HexCol(0xFFFDF5u), badgeText, draw::Align::Center);
    inner.Min.x += m.md;

    // Right CTA pill
    const char* ctaText = "View event";
    const float ctaW = type::Measure(type::Role::BodyStrong, ctaText).x + 28.0f * scale;
    const float ctaH = 28.0f * scale;
    ImRect ctaSlot = TakeRight(inner, ctaW);
    const ImRect cta(ctaSlot.Min.x, ctaSlot.GetCenter().y - ctaH * 0.5f,
                     ctaSlot.Max.x, ctaSlot.GetCenter().y + ctaH * 0.5f);
    draw::Rect(dl, cta, hovered ? HexCol(0x22964Cu) : HexCol(0x16803Cu), m.radiusMd);
    draw::RectOutline(dl, cta, HexCol(0x86EFACu, 140), m.radiusMd);
    draw::TextIn(dl, type::Role::BodyStrong, cta, HexCol(0xFFFFFFu), ctaText, draw::Align::Center);
    inner.Max.x -= m.md;

    // Center/left message
    const char* headline = inner.GetWidth() >= 480.0f * scale
        ? "Ongoing Event (Dec 18, 2026 - Jan 5, 2027)  |  Limited-time Roles, In-Game Titles & Reindeer Wheel"
        : "Ongoing Event: Dec 18, 2026 - Jan 5, 2027  |  Holiday '26 Roles & Reindeer Wheel";
    draw::TextIn(dl, type::Role::BodyStrong, inner, HexCol(0xFFF9EEu), headline, draw::Align::Left);

    if (clicked) {
        event.OpenManually();
    }
}

bool DrawHolidayEventModal(app::HolidayEvent& event, PageContext& context, bool canPresent) {
    constexpr char id[] = "##holidayEvent2026";
    const bool alreadyOpen = ImGui::IsPopupOpen(id);
    const bool otherPopup = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);

    if (!alreadyOpen) {
        if (event.ConsumeManualOpen()) {
            OpenModal(id);
        } else if (event.PollAutoShow(canPresent && !otherPopup)) {
            OpenModal(id);
        }
    }
    if (!ImGui::IsPopupOpen(id)) return false;

    const auto& c = theme::C();
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    const float width = std::min(700.0f * scale, ImGui::GetMainViewport()->Size.x - 40.0f * scale);
    const float innerW = width - m.xxl * 2.0f;

    const char* intro =
        "Donations during the Holiday '26 event earn all matching base supporter roles, stackable "
        "limited-time Holiday '26 roles, and Reindeer Wheel spins. Every unlocked role also grants a "
        "matching in-game Rocket Swap title visible to other Rocket Swap users!";
    const char* footerNote =
        "Pity spin at 50/50 guarantees Rare+ (28% Epic Blitzen & 10% Mythic Rudolph). "
        "Duplicate rebate: 25% +1 spin, 1% +3 spins. Voluntary community thank-you perk for "
        "cosmetic Discord roles & in-game titles only.";

    const float accentBarH = 3.0f * scale;
    const float introH = draw::TextWrappedHeight(type::Role::Body, innerW, intro);
    const float spinPillH = 28.0f * scale;
    const float subheadH = type::LineHeight(type::Role::Caption);
    const float tierCardH = 56.0f * scale;
    const float reindeerChipH = 34.0f * scale;
    const float gridGap = m.sm;
    const float reindeerGridH = 3.0f * reindeerChipH + 2.0f * gridGap;
    const float noteH = draw::TextWrappedHeight(type::Role::Caption, innerW, footerNote);

    const bool locked = event.IsLocked();
    const float countdownCaptionH = type::LineHeight(type::Role::Caption);
    const float progressH = 6.0f * scale;
    const float countdownBlockH = locked ? (m.lg + countdownCaptionH + m.xs + progressH) : 0.0f;

    const float bodyHeight = accentBarH + m.md + introH +
                             m.md + spinPillH +
                             m.lg + subheadH + m.xs + tierCardH +
                             m.lg + subheadH + m.xs + reindeerGridH +
                             m.md + noteH +
                             countdownBlockH;

    ModalOptions options;
    options.title = "Holiday '26 Roles & Reindeer Wheel";
    options.description = "LIMITED-TIME EVENT  ·  DEC 18, 2026 - JAN 5, 2027";
    options.icon = icons::Icon::Sparkle;
    options.width = width;
    options.showCloseButton = !locked;
    options.closeOnEscape = !locked;

    const ModalFrame frame = BeginModal(id, options, bodyHeight, ButtonHeight(ButtonSize::Large));
    if (!frame.open) return false;

    event.Presented();
    const int remaining = event.Remaining();
    const bool unlocked = event.CanClose();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImRect body = frame.body;

    // Festive red -> gold -> green accent strip
    const ImRect accentBar = TakeTop(body, accentBarH);
    const float midX = (accentBar.Min.x + accentBar.Max.x) * 0.5f;
    dl->AddRectFilledMultiColor(accentBar.Min, ImVec2(midX, accentBar.Max.y),
                                HexCol(0xEF4444u), HexCol(0xFACC15u),
                                HexCol(0xFACC15u), HexCol(0xEF4444u));
    dl->AddRectFilledMultiColor(ImVec2(midX, accentBar.Min.y), accentBar.Max,
                                HexCol(0xFACC15u), HexCol(0x22C55Eu),
                                HexCol(0x22C55Eu), HexCol(0xFACC15u));
    SkipTop(body, m.md);

    // Event description
    draw::TextWrapped(dl, type::Role::Body, TakeTop(body, introH).Min, innerW, c.textPrimary, intro);
    SkipTop(body, m.md);

    // Spin tiers row (5 pills)
    const ImRect spinRow = TakeTop(body, spinPillH);
    const int spinCount = static_cast<int>(std::size(kSpinTiers));
    const float spinGap = m.xs;
    const float spinW = (spinRow.GetWidth() - spinGap * static_cast<float>(spinCount - 1)) / static_cast<float>(spinCount);
    for (int i = 0; i < spinCount; ++i) {
        const float x = spinRow.Min.x + static_cast<float>(i) * (spinW + spinGap);
        const ImRect pill(x, spinRow.Min.y, x + spinW, spinRow.Max.y);
        Surface(pill, SurfaceLevel::Inset, m.radiusSm);
        draw::RectOutline(dl, pill, HexCol(0xFACC15u, 90), m.radiusSm);
        draw::TextIn(dl, type::Role::Caption, pill, HexCol(0xFDE68Au), kSpinTiers[i], draw::Align::Center);
    }

    // Holiday '26 Tier Roles (3 cards with official icons & color accent)
    SkipTop(body, m.lg);
    draw::TextIn(dl, type::Role::Caption, TakeTop(body, subheadH), c.textTertiary,
                 "HOLIDAY '26 TIER ROLES", draw::Align::Left);
    SkipTop(body, m.xs);
    const ImRect tierRow = TakeTop(body, tierCardH);
    const int tierCount = static_cast<int>(std::size(kTierRoles));
    const float tierW = (tierRow.GetWidth() - gridGap * static_cast<float>(tierCount - 1)) / static_cast<float>(tierCount);
    for (int i = 0; i < tierCount; ++i) {
        const float x = tierRow.Min.x + static_cast<float>(i) * (tierW + gridGap);
        const ImRect card(x, tierRow.Min.y, x + tierW, tierRow.Max.y);
        Surface(card, SurfaceLevel::Inset, m.radiusMd);
        draw::RectOutline(dl, card, c.borderSubtle, m.radiusMd);

        // Two-tone bottom accent bar showing role's title colors
        const float accentH = 2.5f * scale;
        const ImU32 colA = HexCol(kTierRoles[i].color);
        const ImU32 colB = HexCol(kTierRoles[i].glow);
        dl->AddRectFilledMultiColor(
            ImVec2(card.Min.x + 2.0f, card.Max.y - accentH),
            ImVec2(card.Max.x - 2.0f, card.Max.y - 1.0f),
            colA, colB, colB, colA);

        const float iconSz = 28.0f * scale;
        const ImRect iconBox(card.Min.x + m.sm, card.GetCenter().y - iconSz * 0.5f,
                             card.Min.x + m.sm + iconSz, card.GetCenter().y + iconSz * 0.5f);
        DrawRoleIcon(dl, context, kTierRoles[i].iconPath, iconBox);

        const float textX = iconBox.Max.x + m.sm;
        const float nameH = type::LineHeight(type::Role::BodyStrong);
        const float detH = type::LineHeight(type::Role::Caption);
        const float startY = card.GetCenter().y - (nameH + detH) * 0.5f;
        draw::TextIn(dl, type::Role::BodyStrong,
                     ImRect(textX, startY, card.Max.x - m.xs, startY + nameH),
                     c.textPrimary, kTierRoles[i].name, draw::Align::Left);
        draw::TextIn(dl, type::Role::Caption,
                     ImRect(textX, startY + nameH, card.Max.x - m.xs, startY + nameH + detH),
                     c.textSecondary, kTierRoles[i].detail, draw::Align::Left);
    }

    // Reindeer '26 Collection (3x3 grid with official reindeer icons & color accents)
    SkipTop(body, m.lg);
    draw::TextIn(dl, type::Role::Caption, TakeTop(body, subheadH), c.textTertiary,
                 "REINDEER '26 WHEEL COLLECTION (9 ROLES & IN-GAME TITLES)", draw::Align::Left);
    SkipTop(body, m.xs);
    const ImRect grid = TakeTop(body, reindeerGridH);
    const int cols = 3;
    const float chipW = (grid.GetWidth() - gridGap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
    for (int i = 0; i < static_cast<int>(std::size(kReindeerRoles)); ++i) {
        const int rIdx = i / cols;
        const int cIdx = i % cols;
        const float x = grid.Min.x + static_cast<float>(cIdx) * (chipW + gridGap);
        const float y = grid.Min.y + static_cast<float>(rIdx) * (reindeerChipH + gridGap);
        const ImRect chip(x, y, x + chipW, y + reindeerChipH);
        Surface(chip, SurfaceLevel::Inset, m.radiusSm);
        draw::RectOutline(dl, chip, c.borderSubtle, m.radiusSm);

        // Two-tone vertical color bar on the left edge
        const float barW = 3.0f * scale;
        const ImU32 colA = HexCol(kReindeerRoles[i].color);
        const ImU32 colB = HexCol(kReindeerRoles[i].glow);
        dl->AddRectFilledMultiColor(
            ImVec2(chip.Min.x + 1.0f, chip.Min.y + 3.0f),
            ImVec2(chip.Min.x + 1.0f + barW, chip.Max.y - 3.0f),
            colA, colA, colB, colB);

        const float iconSz = 22.0f * scale;
        const ImRect iconBox(chip.Min.x + m.sm + 2.0f * scale, chip.GetCenter().y - iconSz * 0.5f,
                             chip.Min.x + m.sm + 2.0f * scale + iconSz, chip.GetCenter().y + iconSz * 0.5f);
        DrawRoleIcon(dl, context, kReindeerRoles[i].iconPath, iconBox);

        const ImRect nameRect(iconBox.Max.x + m.xs, chip.Min.y, chip.Max.x - 62.0f * scale, chip.Max.y);
        draw::TextIn(dl, type::Role::BodyStrong, nameRect, c.textPrimary, kReindeerRoles[i].name, draw::Align::Left);

        const ImRect rarityRect(chip.Max.x - 62.0f * scale, chip.Min.y, chip.Max.x - m.sm, chip.Max.y);
        draw::TextIn(dl, type::Role::Caption, rarityRect, c.textTertiary, kReindeerRoles[i].detail, draw::Align::Right);
    }

    // Fine print / pity spin note
    SkipTop(body, m.md);
    draw::TextWrapped(dl, type::Role::Caption, TakeTop(body, noteH).Min, innerW, c.textSecondary, footerNote);

    // 10-second countdown bar (only on automatic first-launch popup)
    if (locked) {
        SkipTop(body, m.lg);
        const std::string countdownText = unlocked
            ? "You can now close this event notice."
            : "Close unlocks in " + std::to_string(remaining) + (remaining == 1 ? " second" : " seconds");
        draw::TextIn(dl, type::Role::Caption, TakeTop(body, countdownCaptionH),
                     c.textSecondary, countdownText.c_str(), draw::Align::Center);
        SkipTop(body, m.xs);
        const ImRect track = TakeTop(body, progressH);
        draw::Rect(dl, track, HexCol(0xFFFFFFu, 24), progressH * 0.5f);
        const float prog = event.Progress();
        if (prog > 0.0f) {
            const ImRect fill(track.Min, ImVec2(track.Min.x + track.GetWidth() * prog, track.Max.y));
            dl->AddRectFilledMultiColor(fill.Min, fill.Max,
                                        HexCol(0xEF4444u), HexCol(0x22C55Eu),
                                        HexCol(0x22C55Eu), HexCol(0xEF4444u));
        }
    }

    // Footer buttons
    ImRect footer = frame.footer;
    const float donateW = footer.GetWidth() * 0.62f;
    ButtonOptions donate;
    donate.variant = ButtonVariant::Primary;
    donate.size = ButtonSize::Large;
    donate.leadingIcon = icons::Icon::Heart;
    donate.trailingIcon = icons::Icon::ExternalLink;
    if (Button("##holidayEventDonate", TakeLeft(footer, donateW), "Donate on rocketswap.dev", donate)) {
        OpenDonateWebsite();
    }
    footer.Min.x += m.lg;

    ButtonOptions close;
    close.size = ButtonSize::Large;
    close.disabled = !unlocked;
    const std::string closeLabel = unlocked ? "Close" : "Close (" + std::to_string(remaining) + "s)";
    const bool dismissed = Button("##holidayEventClose", footer, closeLabel.c_str(), close) && unlocked;
    if (dismissed) {
        event.Dismiss();
        CloseModal();
    }
    EndModal(frame);
    return dismissed;
}

}  // namespace rs::ui
