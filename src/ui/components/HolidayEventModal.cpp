#include "ui/components/HolidayEventModal.h"

#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <iterator>
#include <string>

#include "backend/LobbyAppearanceChanged.h"
#include "ui/components/Button.h"
#include "ui/components/Modal.h"
#include "ui/components/Panel.h"
#include "ui/components/Toast.h"
#include "ui/core/AnimatedBackground.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/Widget.h"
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

struct ReindeerReward {
    const char* amount;
    const char* detail;
};

constexpr ReindeerReward kReindeerRewards[] = {
    {"$5",  "1 Common of your choice"},
    {"$10", "3 Commons + 1 Uncommon of your choice"},
    {"$25", "3 Commons + 2 Uncommons + 1 of any choice"},
    {"$50", "All 9 reindeer"},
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

const BrandingText& TextFor(app::BrandingSeason season) {
    static constexpr BrandingText christmas{
        "Christmas Branding",
        "SEASONAL THEME  ·  DEC 1 - DEC 25  ·  REVERTS AUTOMATICALLY ON DEC 26",
        "Celebrate the holidays with festive RocketSwap & Rocket League visuals! Pick your preferred "
        "option below. You can toggle or change this anytime from the top banner or Settings -> Appearance "
        "(and it automatically reverts to standard branding on December 26).",
        "Switches the RocketSwap logo, taskbar/tray icon, snow background, and the Rocket League start "
        "screen to the Christmas versions. Your in-game lobby stays untouched.",
        "Includes everything in Intro branding only, plus sets your Rocket League main menu lobby to "
        "Utopia Coliseum (Snowy) with zero extra launch time (switch to Intro only or Off anytime to pick "
        "another lobby).",
        "Toggle seasonal Christmas logos, taskbar icon, Rocket League start-screen branding, and the "
        "Utopia Coliseum (Snowy) lobby. Auto-reverts on Dec 26 unless enabled here off-season.",
        "Christmas logos, snow & start screen",
        "Intro + Snowy lobby",
        "MMBG_UtopiaSnow",
        "Utopia Coliseum (Snowy)",
        "images/holiday-banner.png",
    };
    static constexpr BrandingText newYear{
        "New Year Branding",
        "SEASONAL THEME  ·  DEC 26 - JAN 2  ·  REVERTS AUTOMATICALLY ON JAN 3",
        "Ring in the New Year with festive RocketSwap & Rocket League visuals! You can change this "
        "anytime from the top banner or Settings -> Appearance.",
        "New Year RocketSwap logo, icon and Rocket League start screen. Your lobby stays untouched.",
        "Everything in Intro branding only, plus the Forbidden Temple main menu lobby. Pick your version:",
        "Toggle the New Year logos, taskbar icon, Rocket League start-screen branding, and the "
        "Forbidden Temple lobby. Auto-reverts on Jan 3.",
        "New Year logos & start screen",
        "Intro + Forbidden Temple",
        "MMBG_China",
        "Forbidden Temple",
        "images/new-year/branding.jpg",
    };
    return season == app::BrandingSeason::NewYear ? newYear : christmas;
}

namespace {
constexpr const char* kTempleLobbyNames[] = {"Day", "Night", "Real time"};
constexpr char kTempleLobbyNote[] =
    "Real time picks Day (7 AM to 5 PM) or Night from your clock when you start Rocket League.";
}  // namespace

std::string BrandingArena(app::BrandingSeason season) {
    const std::string arena = TextFor(season).arena;
    if (season != app::BrandingSeason::NewYear) return arena;
    return arena + " (" + kTempleLobbyNames[static_cast<int>(app::HolidayEvent::NewYearLobby())] + ")";
}

float TempleLobbyPickerHeight() {
    return std::round(64.0f * theme::Active().scale()) + theme::M().xs + type::LineHeight(type::Role::Caption);
}

bool DrawTempleLobbyPicker(const ImRect& bounds, PageContext& context) {
    const auto& c = theme::C();
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const platform::Texture day = context.Image("map-previews/chn_stadium_day_p.jpg");
    const platform::Texture night = context.Image("map-previews/chn_stadium_p.jpg");
    const auto current = app::HolidayEvent::NewYearLobby();
    const float tileW = (bounds.GetWidth() - m.sm * 2.0f) / 3.0f;
    const float tileH = std::round(64.0f * scale);
    const float bandH = std::round(24.0f * scale);
    bool changed = false;

    for (int i = 0; i < 3; ++i) {
        const auto lobby = static_cast<app::TempleLobby>(i);
        const float x = bounds.Min.x + static_cast<float>(i) * (tileW + m.sm);
        const ImRect tile = Snap(ImRect(x, bounds.Min.y, x + tileW, bounds.Min.y + tileH));
        const std::string id = std::string("##templeLobby") + std::to_string(i);
        const Interaction hit = Interactive(id.c_str(), tile);
        if (hit.hovered) SetCursor(Cursor::Hand);
        if (hit.pressed && current != lobby && app::HolidayEvent::SaveNewYearLobby(lobby)) {
            backend::NotifyLobbyAppearanceChanged();  // An open game switches right away.
            changed = true;
        }
        if (!hit.visible) continue;

        const bool selected = current == lobby;
        const int lum = static_cast<int>(170.0f + 85.0f * std::max(hit.hover, selected ? 1.0f : 0.0f));
        const ImU32 tint = IM_COL32(lum, lum, lum, 255);
        draw::Rect(dl, tile, c.surfaceInset, m.radiusMd);
        const auto picture = [&](const platform::Texture& tex) {
            if (tex.valid()) draw::ImageCover(dl, tex.id, tex.size, tile, m.radiusMd, tint);
        };
        picture(lobby == app::TempleLobby::Night ? night : day);
        if (lobby == app::TempleLobby::RealTime) {
            // Half day, half night.
            const float mid = std::round(tile.GetCenter().x);
            dl->PushClipRect(ImVec2(mid, tile.Min.y), tile.Max, true);
            picture(night);
            dl->PopClipRect();
            dl->AddLine(ImVec2(mid, tile.Min.y), ImVec2(mid, tile.Max.y), IM_COL32(255, 255, 255, 150), 1.0f);
        }

        const ImRect band(tile.Min.x, tile.Max.y - bandH, tile.Max.x, tile.Max.y);
        dl->AddRectFilled(band.Min, band.Max, IM_COL32(0, 0, 0, 175), m.radiusMd, ImDrawFlags_RoundCornersBottom);
        ImRect label = Inset(band, m.md, 0.0f);
        if (selected) {
            const ImRect check = TakeRight(label, m.iconSm);
            icons::DrawCentered(dl, icons::Icon::Check, check.GetCenter(), m.iconSm, HexCol(0x22C55Eu));
        }
        draw::TextIn(dl, type::Role::BodyStrong, label, IM_COL32(255, 255, 255, 240),
                     kTempleLobbyNames[i], draw::Align::Left);
        draw::RectOutline(dl, tile, selected ? HexCol(0x22C55Eu) : theme::Mix(c.border, c.borderStrong, hit.hover),
                          m.radiusMd, selected ? 2.0f * scale : 1.0f);
        draw::FocusRing(dl, tile, m.radiusMd, hit.focus);
    }
    draw::TextIn(dl, type::Role::Caption, ImRect(bounds.Min.x, bounds.Min.y + tileH + m.xs, bounds.Max.x, bounds.Max.y),
                 c.textTertiary, kTempleLobbyNote, draw::Align::Left);
    return changed;
}

void ApplyBrandingChoice(app::BrandingSeason season, app::BrandingMode mode, PageContext& context,
                         bool markPromptSeen) {
    app::HolidayEvent::SaveBranding(season, mode, markPromptSeen);
    backend::NotifyLobbyAppearanceChanged();
    // Snow comes with Christmas. New Year keeps the background the player picked.
    if (context.state != nullptr && season == app::BrandingSeason::Christmas) {
        auto& bg = context.state->preferences.animatedBackground;
        if (mode == app::BrandingMode::Off) {
            if (bg == kSnowBackground) bg = kOffBackground;
        } else {
            bg = kSnowBackground;
        }
    }
}

void DrawHolidayEventBanner(const ImRect& bounds, app::HolidayEvent& event,
                            app::BrandingPrompt& brandingPrompt, PageContext& context) {
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const bool eventActive = app::HolidayEvent::IsActive();
    const auto activeBranding = app::HolidayEvent::ActiveBranding(app::BrandingSeason::Christmas);
    const bool brandingOn = activeBranding != app::BrandingMode::Off;
    // The event outlasts Christmas, so its last days have no Christmas switch.
    const bool showBranding = brandingOn || app::HolidayEvent::IsChristmasSeason();

    ImRect inner = Inset(bounds, m.xl, m.sm);

    // Reserve right-side action pills before registering the main banner click target
    // so clicking "Christmas Branding" never triggers the Holiday '26 Event popup.
    const char* ctaText = "View event";
    const float ctaW = eventActive ? (type::Measure(type::Role::BodyStrong, ctaText).x + 28.0f * scale) : 0.0f;
    const float pillH = 28.0f * scale;
    ImRect ctaRect(0.0f, 0.0f, 0.0f, 0.0f);
    if (eventActive) {
        ImRect ctaSlot = TakeRight(inner, ctaW);
        ctaRect = ImRect(ctaSlot.Min.x, ctaSlot.GetCenter().y - pillH * 0.5f,
                         ctaSlot.Max.x, ctaSlot.GetCenter().y + pillH * 0.5f);
        inner.Max.x -= m.sm;
    }

    char brandingLabel[64];
    std::snprintf(brandingLabel, sizeof(brandingLabel), "Christmas: %s",
                  app::HolidayEvent::BrandingShortLabel(activeBranding));
    const float brandingIconSz = 16.0f * scale;
    const float brandingW = showBranding
        ? brandingIconSz + m.xs + type::Measure(type::Role::BodyStrong, brandingLabel).x + 22.0f * scale
        : 0.0f;
    ImRect brandingSlot = TakeRight(inner, brandingW);
    const ImRect brandingRect(brandingSlot.Min.x, brandingSlot.GetCenter().y - pillH * 0.5f,
                              brandingSlot.Max.x, brandingSlot.GetCenter().y + pillH * 0.5f);
    inner.Max.x -= m.md;

    // Register background banner FIRST with AllowOverlap, then the Christmas Branding pill on top
    // so clicking the Christmas Branding pill never triggers the Holiday '26 Event popup.
    ImGui::SetCursorScreenPos(bounds.Min);
    ImGui::SetNextItemAllowOverlap();
    const bool bannerClickedRaw = ImGui::InvisibleButton("##holidayEventBanner", bounds.GetSize());
    const bool bannerHoveredRaw = ImGui::IsItemHovered();

    bool brandingClicked = false;
    bool brandingHovered = false;
    if (showBranding) {
        ImGui::SetCursorScreenPos(brandingRect.Min);
        brandingClicked = ImGui::InvisibleButton("##christmasBrandingBannerBtn", brandingRect.GetSize());
        brandingHovered = ImGui::IsItemHovered();
    }
    const bool bannerHovered = bannerHoveredRaw && !brandingHovered;
    const bool bannerClicked = bannerClickedRaw && !brandingClicked && !brandingHovered;
    if (brandingHovered || bannerHovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    // Festive Christmas red -> pine green gradient background
    const ImU32 bgLeft  = bannerHovered ? HexCol(0x7A1822u) : HexCol(0x63131Bu);
    const ImU32 bgRight = bannerHovered ? HexCol(0x16522Eu) : HexCol(0x104023u);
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

    // Left icon + badge + headline
    const float iconSize = 24.0f * scale;
    ImRect iconSlot = TakeLeft(inner, iconSize);
    const ImRect iconBox(iconSlot.Min.x, iconSlot.GetCenter().y - iconSize * 0.5f,
                         iconSlot.Max.x, iconSlot.GetCenter().y + iconSize * 0.5f);
    DrawRoleIcon(dl, context,
                 eventActive ? "images/holiday-roles/rudolph.png" : "images/logo-christmas.png",
                 iconBox);
    inner.Min.x += m.sm;

    const char* badgeText = eventActive ? "HOLIDAY '26 EVENT" : "CHRISTMAS SEASON";
    const float badgeW = type::Measure(type::Role::Caption, badgeText).x + m.md * 2.0f;
    const float badgeH = 24.0f * scale;
    ImRect badgeSlot = TakeLeft(inner, badgeW);
    const ImRect badge(badgeSlot.Min.x, badgeSlot.GetCenter().y - badgeH * 0.5f,
                       badgeSlot.Max.x, badgeSlot.GetCenter().y + badgeH * 0.5f);
    draw::Rect(dl, badge, HexCol(0xDC2626u), m.radiusSm);
    draw::RectOutline(dl, badge, HexCol(0xFACC15u, 190), m.radiusSm);
    draw::TextIn(dl, type::Role::Caption, badge, HexCol(0xFFFDF5u), badgeText, draw::Align::Center);
    inner.Min.x += m.md;

    const char* headline = eventActive
        ? (inner.GetWidth() >= 480.0f * scale
            ? "Ongoing Event (Dec 18, 2026 - Jan 5, 2027)  |  Limited-time Roles, In-Game Titles & Reindeer"
            : "Ongoing Event: Dec 18 - Jan 5  |  Holiday '26 Roles & Reindeer")
        : "Dec 1 - Dec 25  |  Toggle festive RocketSwap logos, start screen & Utopia Coliseum (Snowy) lobby";
    draw::TextIn(dl, type::Role::BodyStrong, inner, HexCol(0xFFF9EEu), headline, draw::Align::Left);

    // Draw Christmas Branding pill button
    if (showBranding) {
        const ImU32 brandBg = brandingHovered
            ? (brandingOn ? HexCol(0x9A1C28u) : HexCol(0x3B1A22u))
            : (brandingOn ? HexCol(0x7F1D1Du) : HexCol(0x281319u, 225));
        const ImU32 brandBorder = brandingOn ? HexCol(0xFACC15u, 200) : HexCol(0xFCA5A5u, 130);
        draw::Rect(dl, brandingRect, brandBg, m.radiusMd);
        draw::RectOutline(dl, brandingRect, brandBorder, m.radiusMd);
        ImRect brandInner = Inset(brandingRect, 10.0f * scale, 0.0f);
        ImRect bIconSlot = TakeLeft(brandInner, brandingIconSz);
        const ImRect bIconBox(bIconSlot.Min.x, bIconSlot.GetCenter().y - brandingIconSz * 0.5f,
                              bIconSlot.Max.x, bIconSlot.GetCenter().y + brandingIconSz * 0.5f);
        DrawRoleIcon(dl, context, "images/logo-christmas.png", bIconBox);
        brandInner.Min.x += m.xs;
        draw::TextIn(dl, type::Role::BodyStrong, brandInner, HexCol(0xFFFDF5u), brandingLabel, draw::Align::Left);
    }

    // Draw "View event" CTA pill (Dec 18 - Jan 5)
    if (eventActive) {
        draw::Rect(dl, ctaRect, bannerHovered ? HexCol(0x22964Cu) : HexCol(0x16803Cu), m.radiusMd);
        draw::RectOutline(dl, ctaRect, HexCol(0x86EFACu, 140), m.radiusMd);
        draw::TextIn(dl, type::Role::BodyStrong, ctaRect, HexCol(0xFFFFFFu), ctaText, draw::Align::Center);
    }

    if (bannerClicked && eventActive) event.OpenManually();
    else if (brandingClicked || bannerClicked) brandingPrompt.OpenManually(app::BrandingSeason::Christmas);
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
    const ImVec2 viewSize = ImGui::GetMainViewport()->Size;
    // Short windows get a wider, tighter layout without the banner picture so nothing is cut off.
    const bool compact = viewSize.y < 780.0f * scale;
    const float width = std::min((compact ? 860.0f : 700.0f) * scale, viewSize.x - 40.0f * scale);
    const float innerW = width - m.xxl * 2.0f;

    const char* intro =
        "Donations during the Holiday '26 event earn all matching base supporter roles, stackable "
        "limited-time Holiday '26 roles, and Reindeer '26 roles you pick. Every unlocked role also grants a "
        "matching in-game Rocket Swap title visible to other Rocket Swap users!";
    const char* footerNote =
        "Donations add up during the event, and only your highest level counts. Choices are final. "
        "Voluntary community thank-you perk for cosmetic Discord roles & in-game titles only.";

    const platform::Texture bannerTex = context.Image("images/holiday-banner.png");
    const bool showBanner = bannerTex.valid() && !compact;
    const float bannerH = showBanner ? std::round(108.0f * scale) : (3.0f * scale);
    const float introH = draw::TextWrappedHeight(type::Role::Body, innerW, intro);
    const float rewardCardH = 28.0f * scale;
    const float subheadH = type::LineHeight(type::Role::Caption);
    const float tierCardH = (compact ? 48.0f : 56.0f) * scale;
    const float reindeerChipH = (compact ? 30.0f : 34.0f) * scale;
    const float gridGap = m.sm;
    const float rewardGridH = 2.0f * rewardCardH + gridGap;
    const float reindeerGridH = 3.0f * reindeerChipH + 2.0f * gridGap;
    const float noteH = draw::TextWrappedHeight(type::Role::Caption, innerW, footerNote);

    const bool locked = event.IsLocked();
    const float countdownCaptionH = type::LineHeight(type::Role::Caption);
    const float progressH = 6.0f * scale;
    const float countdownBlockH = locked ? (m.lg + countdownCaptionH + m.xs + progressH) : 0.0f;

    const float bodyHeight = bannerH + m.md + introH +
                             m.lg + subheadH + m.xs + rewardGridH +
                             m.lg + subheadH + m.xs + tierCardH +
                             m.lg + subheadH + m.xs + reindeerGridH +
                             m.md + noteH +
                             countdownBlockH;

    ModalOptions options;
    options.title = "Holiday '26 Roles & Reindeer Collection";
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

    // Festive seasonal header banner (falls back to red -> gold -> green accent strip)
    const ImRect bannerRect = TakeTop(body, bannerH);
    if (showBanner) {
        draw::ImageCover(dl, bannerTex.id, bannerTex.size, bannerRect, m.radiusMd);
        draw::RectOutline(dl, bannerRect, HexCol(0xFACC15u, 90), m.radiusMd);
    } else {
        const float midX = (bannerRect.Min.x + bannerRect.Max.x) * 0.5f;
        dl->AddRectFilledMultiColor(bannerRect.Min, ImVec2(midX, bannerRect.Max.y),
                                    HexCol(0xEF4444u), HexCol(0xFACC15u),
                                    HexCol(0xFACC15u), HexCol(0xEF4444u));
        dl->AddRectFilledMultiColor(ImVec2(midX, bannerRect.Min.y), bannerRect.Max,
                                    HexCol(0xFACC15u), HexCol(0x22C55Eu),
                                    HexCol(0x22C55Eu), HexCol(0xFACC15u));
    }
    SkipTop(body, m.md);

    // Event description
    draw::TextWrapped(dl, type::Role::Body, TakeTop(body, introH).Min, innerW, c.textPrimary, intro);

    // Reindeer '26 rewards per donation level (2x2 grid)
    SkipTop(body, m.lg);
    draw::TextIn(dl, type::Role::Caption, TakeTop(body, subheadH), c.textTertiary,
                 "REINDEER '26 REWARDS (YOUR EVENT TOTAL, IN CAD)", draw::Align::Left);
    SkipTop(body, m.xs);
    const ImRect rewardGrid = TakeTop(body, rewardGridH);
    const int rewardCols = 2;
    const float rewardW = (rewardGrid.GetWidth() - gridGap) / static_cast<float>(rewardCols);
    const float amountW = 32.0f * scale;
    for (int i = 0; i < static_cast<int>(std::size(kReindeerRewards)); ++i) {
        const float x = rewardGrid.Min.x + static_cast<float>(i % rewardCols) * (rewardW + gridGap);
        const float y = rewardGrid.Min.y + static_cast<float>(i / rewardCols) * (rewardCardH + gridGap);
        const ImRect card(x, y, x + rewardW, y + rewardCardH);
        Surface(card, SurfaceLevel::Inset, m.radiusSm);
        draw::RectOutline(dl, card, HexCol(0xFACC15u, 90), m.radiusSm);
        ImRect inner = Inset(card, m.md, 0.0f);
        draw::TextIn(dl, type::Role::BodyStrong, TakeLeft(inner, amountW), HexCol(0xFDE68Au),
                     kReindeerRewards[i].amount, draw::Align::Left);
        draw::TextIn(dl, type::Role::Caption, inner, c.textPrimary,
                     kReindeerRewards[i].detail, draw::Align::Left);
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
                 "REINDEER '26 COLLECTION (9 ROLES & IN-GAME TITLES)", draw::Align::Left);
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

    // Fine print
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

bool DrawBrandingModal(app::BrandingPrompt& prompt, PageContext& context, bool canPresent) {
    constexpr char id[] = "##brandingModal";
    const bool alreadyOpen = ImGui::IsPopupOpen(id);
    const bool otherPopup = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);

    if (!alreadyOpen) {
        if (prompt.ConsumeManualOpen()) {
            OpenModal(id);
        } else if (prompt.PollAutoShow(canPresent && !otherPopup)) {
            OpenModal(id);
        }
    }
    if (!ImGui::IsPopupOpen(id)) return false;

    const auto& c = theme::C();
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    const float width = std::min(680.0f * scale, ImGui::GetMainViewport()->Size.x - 40.0f * scale);
    const float innerW = width - m.xxl * 2.0f;

    const auto season = prompt.season();
    const BrandingText& text = TextFor(season);
    const std::string name = text.name;
    const std::string noThanksDescription =
        "Keeps the standard RocketSwap app logo, normal Rocket League start screen, and your current lobby. "
        "You can turn " + name + " on anytime later.";

    struct OptionInfo {
        app::BrandingMode mode;
        const char* title;
        const char* badge;
        const char* description;
        uint32_t accentRgb;
    };
    const OptionInfo kOptions[] = {
        {
            app::BrandingMode::Off,
            "No, thanks (Maybe later)",
            nullptr,
            noThanksDescription.c_str(),
            0x94A3B8u
        },
        {
            app::BrandingMode::IntroOnly,
            "Intro branding only",
            nullptr,
            text.introOnly,
            0x38BDF8u
        },
        {
            app::BrandingMode::IntroAndLobby,
            "Intro branding + Lobby",
            "RECOMMENDED",
            text.introAndLobby,
            0x22C55Eu
        },
    };

    const platform::Texture bannerTex = context.Image(text.picture);
    const float introH = draw::TextWrappedHeight(type::Role::Body, innerW, text.intro);
    const float titleLineH = type::LineHeight(type::Role::BodyStrong);
    const float cardPadX = m.lg;
    const float cardPadY = m.md;
    float cardsTotalH = 0.0f;
    float cardHeights[3]{};
    for (int i = 0; i < 3; ++i) {
        const float descH = draw::TextWrappedHeight(type::Role::Caption, innerW - cardPadX * 2.0f, kOptions[i].description);
        cardHeights[i] = cardPadY * 2.0f + titleLineH + m.xxs + descH;
        if (season == app::BrandingSeason::NewYear && kOptions[i].mode == app::BrandingMode::IntroAndLobby)
            cardHeights[i] += m.sm + TempleLobbyPickerHeight();
        cardsTotalH += cardHeights[i] + (i > 0 ? m.sm : 0.0f);
    }

    const bool locked = prompt.IsLocked();
    const float countdownCaptionH = type::LineHeight(type::Role::Caption);
    const float progressH = 6.0f * scale;
    const float countdownBlockH = locked ? (m.lg + countdownCaptionH + m.xs + progressH) : 0.0f;

    const float belowBannerH = m.md + introH + m.lg + cardsTotalH + countdownBlockH;
    // A small window gets a shorter picture, so the buttons always stay on screen.
    const float chromeH = 190.0f * scale;  // Title, buttons, spacing and a small margin.
    const float bannerH = bannerTex.valid()
        ? std::round(std::clamp(ImGui::GetMainViewport()->Size.y - chromeH - belowBannerH, 40.0f * scale, 112.0f * scale))
        : (3.0f * scale);
    const float bodyHeight = bannerH + belowBannerH;

    ModalOptions options;
    options.title = text.name;
    options.description = text.dates;
    options.icon = icons::Icon::Sparkle;
    options.width = width;
    options.showCloseButton = !locked;
    options.closeOnEscape = !locked;

    const ModalFrame frame = BeginModal(id, options, bodyHeight, ButtonHeight(ButtonSize::Large));
    if (!frame.open) return false;

    prompt.Presented();
    const int remaining = prompt.Remaining();
    const bool unlocked = prompt.CanClose();
    const auto currentMode = app::HolidayEvent::ActiveBranding(season);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImRect body = frame.body;

    // Header banner
    const ImRect bannerRect = TakeTop(body, bannerH);
    if (bannerTex.valid()) {
        draw::ImageCover(dl, bannerTex.id, bannerTex.size, bannerRect, m.radiusMd);
        draw::RectOutline(dl, bannerRect, HexCol(0xFACC15u, 90), m.radiusMd);
    } else {
        const float midX = (bannerRect.Min.x + bannerRect.Max.x) * 0.5f;
        dl->AddRectFilledMultiColor(bannerRect.Min, ImVec2(midX, bannerRect.Max.y),
                                    HexCol(0xEF4444u), HexCol(0xFACC15u),
                                    HexCol(0xFACC15u), HexCol(0xEF4444u));
        dl->AddRectFilledMultiColor(ImVec2(midX, bannerRect.Min.y), bannerRect.Max,
                                    HexCol(0xFACC15u), HexCol(0x22C55Eu),
                                    HexCol(0x22C55Eu), HexCol(0xFACC15u));
    }
    SkipTop(body, m.md);

    SkipTop(body, draw::TextWrapped(dl, type::Role::Body, body.Min, body.GetWidth(),
                                    c.textPrimary, text.intro));
    SkipTop(body, m.lg);

    // 3 explanatory option cards
    for (int i = 0; i < 3; ++i) {
        if (i > 0) SkipTop(body, m.sm);
        const ImRect card = TakeTop(body, cardHeights[i]);
        const bool isCurrent = !locked && currentMode == kOptions[i].mode;
        const ImU32 accent = HexCol(kOptions[i].accentRgb);
        draw::Rect(dl, card, isCurrent ? HexCol(kOptions[i].accentRgb, 32) : c.surfaceRaised, m.radiusMd);
        draw::RectOutline(dl, card, isCurrent ? accent : HexCol(kOptions[i].accentRgb, 90), m.radiusMd);

        ImRect inner = Inset(card, cardPadX, cardPadY);
        ImRect titleRow = TakeTop(inner, titleLineH);
        draw::TextIn(dl, type::Role::BodyStrong, titleRow,
                     isCurrent ? accent : c.textPrimary, kOptions[i].title, draw::Align::Left);
        const char* tagText = isCurrent ? "ACTIVE" : kOptions[i].badge;
        if (tagText != nullptr) {
            const float tagW = type::Measure(type::Role::Caption, tagText).x + m.md * 1.5f;
            const ImRect tagBox = TakeRight(titleRow, tagW);
            draw::Rect(dl, tagBox, HexCol(kOptions[i].accentRgb, 48), m.radiusSm);
            draw::RectOutline(dl, tagBox, HexCol(kOptions[i].accentRgb, 180), m.radiusSm);
            draw::TextIn(dl, type::Role::Caption, tagBox, accent, tagText, draw::Align::Center);
        }
        SkipTop(inner, m.xxs);
        draw::TextWrapped(dl, type::Role::Caption, inner.Min, inner.GetWidth(),
                          c.textSecondary, kOptions[i].description);
        if (season == app::BrandingSeason::NewYear && kOptions[i].mode == app::BrandingMode::IntroAndLobby) {
            const float pickerH = TempleLobbyPickerHeight();
            DrawTempleLobbyPicker(ImRect(inner.Min.x, inner.Max.y - pickerH, inner.Max.x, inner.Max.y), context);
        }
    }

    if (locked) {
        SkipTop(body, m.lg);
        char status[96];
        if (unlocked) {
            std::snprintf(status, sizeof(status), "Choose an option below to continue.");
        } else {
            std::snprintf(status, sizeof(status),
                          "Take a moment to review the options — buttons unlock in %ds...",
                          remaining);
        }
        draw::TextIn(dl, type::Role::Caption, TakeTop(body, countdownCaptionH),
                     c.textSecondary, status, draw::Align::Left);
        SkipTop(body, m.xs);
        const ImRect bar = TakeTop(body, progressH);
        draw::Rect(dl, bar, c.surfaceInset, bar.GetHeight() * 0.5f);
        const float fillW = std::round(bar.GetWidth() * std::clamp(prompt.Progress(), 0.0f, 1.0f));
        if (fillW > 1.0f) {
            draw::Rect(dl, ImRect(bar.Min.x, bar.Min.y, bar.Min.x + fillW, bar.Max.y),
                       unlocked ? HexCol(0x22C55Eu) : HexCol(0xEF4444u),
                       bar.GetHeight() * 0.5f);
        }
    }

    // Footer buttons: No thanks | Intro branding only | Intro branding + Lobby
    bool dismissed = false;
    const auto choose = [&](app::BrandingMode mode, const std::string& toastTitle, const std::string& toastBody) {
        ApplyBrandingChoice(season, mode, context, true);
        PushToast(ToastTone::Success, toastTitle, toastBody);
        prompt.Dismiss();
        CloseModal();
        dismissed = true;
    };

    ButtonOptions noThanks;
    noThanks.variant = ButtonVariant::Ghost;
    noThanks.size = ButtonSize::Large;
    noThanks.disabled = !unlocked;

    ButtonOptions introOnly;
    introOnly.variant = ButtonVariant::Secondary;
    introOnly.size = ButtonSize::Large;
    introOnly.disabled = !unlocked;

    ButtonOptions introAndLobby;
    introAndLobby.variant = ButtonVariant::Primary;
    introAndLobby.size = ButtonSize::Large;
    introAndLobby.disabled = !unlocked;

    const char* noThanksLabel = "No, thanks (Maybe later)";
    const char* introOnlyLabel = "Intro branding only";
    const char* introAndLobbyLabel = "Intro branding + Lobby";

    const float noThanksW = ButtonWidth(noThanksLabel, noThanks);
    const float introOnlyW = ButtonWidth(introOnlyLabel, introOnly);
    const float introAndLobbyW = ButtonWidth(introAndLobbyLabel, introAndLobby);

    const ImRect noThanksRect(frame.footer.Min.x, frame.footer.Min.y,
                              frame.footer.Min.x + noThanksW, frame.footer.Max.y);
    const ImRect bothRect(frame.footer.Max.x - introAndLobbyW, frame.footer.Min.y,
                          frame.footer.Max.x, frame.footer.Max.y);
    const ImRect introRect(bothRect.Min.x - m.sm - introOnlyW, frame.footer.Min.y,
                           bothRect.Min.x - m.sm, frame.footer.Max.y);

    if (Button("##brandingNoThanks", noThanksRect, noThanksLabel, noThanks) && unlocked) {
        choose(app::BrandingMode::Off, name + " off",
               "Standard RocketSwap branding kept. You can enable it anytime from the top bar or Settings -> Appearance.");
    }
    if (Button("##brandingIntroOnly", introRect, introOnlyLabel, introOnly) && unlocked) {
        choose(app::BrandingMode::IntroOnly, name + " enabled",
               std::string(text.introTile) + " enabled.");
    }
    if (Button("##brandingIntroAndLobby", bothRect, introAndLobbyLabel, introAndLobby) && unlocked) {
        choose(app::BrandingMode::IntroAndLobby, name + " + lobby enabled",
               "Festive logos, start screen & " + BrandingArena(season) + " lobby enabled.");
    }

    EndModal(frame);
    return dismissed;
}

}  // namespace rs::ui
