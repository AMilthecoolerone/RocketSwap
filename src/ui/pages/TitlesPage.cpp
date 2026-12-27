#include "ui/pages/TitlesPage.h"
#include "app/SpecialTitles.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <unordered_set>
#include <vector>

#include "ui/components/Button.h"
#include "ui/components/ColorWheel.h"
#include "ui/components/CratesModal.h"
#include "ui/components/Dropdown.h"
#include "ui/components/EmptyState.h"
#include "ui/components/Modal.h"
#include "ui/components/PageHeader.h"
#include "ui/components/Panel.h"
#include "ui/components/SearchField.h"
#include "ui/components/StatusBadge.h"
#include "ui/components/Tabs.h"
#include "ui/components/Toast.h"
#include "ui/core/Anim.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

std::string Lower(const std::string& value) {
    std::string out = value;
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

std::string SourceLabel(std::string value) {
    if (value.empty() || value == "None") return "Player Title";
    for (char& ch : value) if (ch == '_') ch = ' ';
    return value;
}

const std::vector<std::string>& SourceFilters() {
    static const std::vector<std::string> options = {
        "All titles", "Player titles", "Tournament", "RLCS", "Champions",
        "Seasonal", "Community", "Special", "Custom"
    };
    return options;
}

bool MatchesSource(const backend::Title& title, int filter) {
    if (filter <= 0) return true;
    if (filter == 8) return title.custom || title.source == "Custom";
    if (title.custom) return false;
    const std::string source = Lower(title.source);
    switch (filter) {
        case 1: return source.empty() || source == "none" || source == "player title";
        case 2: return source.find("autotour") != std::string::npos ||
                       source.find("tournament") != std::string::npos;
        case 3: return source.find("rlcs") != std::string::npos;
        case 4: return source.find("champion") != std::string::npos &&
                       source.find("rlcs") == std::string::npos &&
                       source.find("autotour") == std::string::npos;
        case 5: return source.find("szn") != std::string::npos ||
                       source.find("season") != std::string::npos;
        case 6: return source.find("community") != std::string::npos;
        case 7: return true;
        default: return true;
    }
}

std::string TitleText(const backend::Title& title, const app::TitlesState& state) {
    if (title.custom && !state.customText.empty()) {
        return state.customText;
    }
    return title.text;
}

unsigned int HexRgb(std::string value, unsigned int fallback) {
    if (!value.empty() && value[0] == '#') value.erase(0, 1);
    if (value.size() != 6 || !std::all_of(value.begin(), value.end(),
            [](unsigned char ch) { return std::isxdigit(ch) != 0; })) return fallback;
    try { return static_cast<unsigned int>(std::stoul(value, nullptr, 16)); }
    catch (...) { return fallback; }
}

std::string HexFromRgb(const float color[3]) {
    char value[8];
    std::snprintf(value, sizeof(value), "#%02X%02X%02X",
                  std::clamp(static_cast<int>(color[0] * 255.0f + 0.5f), 0, 255),
                  std::clamp(static_cast<int>(color[1] * 255.0f + 0.5f), 0, 255),
                  std::clamp(static_cast<int>(color[2] * 255.0f + 0.5f), 0, 255));
    return value;
}

// Renders a title the way Rocket League does: coloured text with a soft glow
// underneath. The glow is a handful of offset draws rather than a blur.
void DrawGlowText(ImDrawList* dl, type::Role role, const ImVec2& pos, const char* text,
                  ImU32 color, ImU32 glow, float intensity) {
    if (intensity > 0.01f) {
        const float radius = 2.0f * theme::Active().scale();
        constexpr int kSteps = 8;
        for (int i = 0; i < kSteps; ++i) {
            const float angle = 6.2831853f * static_cast<float>(i) / kSteps;
            const ImVec2 offset(pos.x + std::cos(angle) * radius,
                                pos.y + std::sin(angle) * radius);
            draw::Text(dl, role, offset, theme::WithAlpha(glow, 0.14f * intensity), text);
        }
    }
    draw::Text(dl, role, pos, color, text);
}

}  // namespace

void TitlesPage::DrawList(const ImRect& bounds, PageContext& context) {
    app::TitlesState& s = context.state->titles;
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    (void)dl;

    ImRect area = bounds;

    // --- filters -----------------------------------------------------------
    {
        ImRect row = TakeTop(area, SearchFieldHeight());
        const float categoryWidth = std::round(190.0f * scale);
        ImRect category = TakeRight(row, categoryWidth);
        row.Max.x -= m.md;

        ButtonOptions owned;
        owned.variant = s.ownedOnly ? ButtonVariant::Primary : ButtonVariant::Secondary;
        owned.disabled = detectingOwned_;
        const std::string ownedLabel = detectingOwned_ ? "Reading inventory..." :
            s.ownedOnly ? "Owned only · " + std::to_string(s.ownedTitleIds.size()) : "Show owned only";
        const ImRect ownedBox = TakeRight(row, std::round(158.0f * scale));
        row.Max.x -= m.md;
        if (Button("##ownedTitlesOnly", ownedBox, ownedLabel.c_str(), owned)) {
            if (s.ownedOnly) s.ownedOnly = false;
            else if (!s.ownedTitleIds.empty()) s.ownedOnly = true;
            else if (!context.state->inventoryLaunchPromptSeen) OpenModal("##ownedTitlesPrompt");
            else StartOwnedScan(context);
        }

        SearchFieldOptions search;
        search.placeholder = "Search titles";
        SearchField("##titleSearch", row, s.search, search);
        Dropdown("##titleCategory", category, SourceFilters(), s.sourceFilter);
        SkipTop(area, m.xl);
    }

    const std::vector<backend::Title>& titles = context.services.titles->All();
    const std::string needle = Lower(s.search);
    const std::string equipped = context.services.titles->EquippedTitleId();
    const std::unordered_set<std::string> ownedTitles(s.ownedTitleIds.begin(), s.ownedTitleIds.end());

    std::vector<int> matches;
    for (int i = 0; i < static_cast<int>(titles.size()); ++i) {
        if (titles[i].custom) continue;
        if (s.ownedOnly && !ownedTitles.contains(titles[i].id)) continue;
        const std::string text = TitleText(titles[i], s);
        if (!MatchesSource(titles[i], s.sourceFilter)) continue;
        if (!needle.empty() && Lower(text).find(needle) == std::string::npos) {
            continue;
        }
        matches.push_back(i);
    }

    ImGui::SetCursorScreenPos(area.Min);
    ScrollAreaOptions scrollOptions;
    scrollOptions.showScrolledDivider = true;
    scrollOptions.fadeEdges = true;
    if (BeginScrollArea("##titleList", area.GetSize(), scrollOptions)) {
        // The scroll area is its own ImGui window; take its draw list, not the
        // page's, so rows are clipped to the scrolling viewport.
        dl = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float width = area.GetWidth() - m.xl;
        const GridSpec grid = ComputeGrid(width, std::round(205.0f * scale), m.md, 2, 4);
        const float cardHeight = std::round(86.0f * scale);

        if (matches.empty()) {
            EmptyStateOptions empty;
            empty.icon = icons::Icon::Titles;
            empty.title = "No titles match";
            empty.description = "Try another search term or reset the source filter.";
            empty.actionLabel = "Reset filters";
            const ImRect box(origin.x, origin.y, origin.x + width,
                             origin.y + std::max(area.GetHeight() - m.x4l, 260.0f * scale));
            if (EmptyState("##titlesEmpty", box, empty)) {
                s.search.clear();
                s.sourceFilter = 0;
                s.ownedOnly = false;
            }
            ReserveSpace(ImVec2(width, box.GetHeight()));
        } else {
            for (size_t i = 0; i < matches.size(); ++i) {
                const backend::Title& title = titles[matches[i]];
                const int column = static_cast<int>(i) % grid.columns;
                const int rowIndex = static_cast<int>(i) / grid.columns;
                const ImRect card(origin.x + column * (grid.cellWidth + grid.gap),
                                  origin.y + rowIndex * (cardHeight + grid.gap),
                                  origin.x + column * (grid.cellWidth + grid.gap) + grid.cellWidth,
                                  origin.y + rowIndex * (cardHeight + grid.gap) + cardHeight);
                if (!InView(card)) {
                    continue;
                }

                char id[48];
                std::snprintf(id, sizeof(id), "##title%zu", i);
                const Interaction state = Interactive(id, Snap(card));
                const bool selected = s.selectedTitleId == title.id;
                const bool isEquipped = s.targetTitleId == title.id;
                const backend::TitleColor* color =
                    context.services.titles->FindColor(title.colorId);
                const backend::TitleColor* glow =
                    context.services.titles->FindColor(title.glowColorId);
                const std::string text = TitleText(title, s);

                const unsigned int textRgb = title.custom
                    ? HexRgb(s.customColorHex, 0xFFFFFF) : color->rgb;
                const unsigned int glowRgb = title.custom
                    ? HexRgb(s.customGlowHex, 0x000000) : glow->rgb;
                const ImU32 borderTint = theme::WithAlpha(theme::Hex(textRgb),
                    selected ? 0.92f : isEquipped ? 0.66f : 0.30f + state.hover * 0.30f);
                draw::Rect(dl, state.bounds,
                           selected ? c.accentSubtle
                                    : theme::Mix(c.surface, c.surfaceHover, state.hover),
                           m.radiusLg);
                draw::RectOutline(dl, state.bounds, borderTint, m.radiusLg,
                                  selected ? std::round(2.0f * scale) : m.borderWidth);
                if (state.hover > 0.01f || selected) {
                    const ImRect innerGlow = Inset(state.bounds, 2.0f * scale, 2.0f * scale);
                    draw::RectOutline(dl, innerGlow,
                        theme::WithAlpha(theme::Hex(glowRgb), 0.16f + state.hover * 0.16f),
                        m.radiusMd);
                }
                draw::FocusRing(dl, state.bounds, m.radiusLg, state.focus);

                const ImVec2 textSize = draw::TextSize(type::Role::BodyStrong, text.c_str());
                const ImVec2 textPos(std::round(state.bounds.GetCenter().x - textSize.x * 0.5f),
                                     std::round(state.bounds.GetCenter().y - textSize.y * 0.5f));
                DrawGlowText(dl, type::Role::BodyStrong, textPos, text.c_str(),
                             theme::Hex(textRgb), theme::Hex(glowRgb),
                             0.65f + state.hover * 0.35f);
                if (isEquipped) {
                    draw::Text(dl, type::Role::Overline,
                               ImVec2(state.bounds.Min.x + m.md, state.bounds.Min.y + m.sm),
                               theme::Hex(textRgb), "ORIGINAL");
                } else if (selected) {
                    icons::DrawCentered(dl, icons::Icon::Check,
                        ImVec2(state.bounds.Max.x - m.lg, state.bounds.Min.y + m.lg),
                        m.iconSm, theme::Hex(textRgb));
                }

                if (state.pressed) {
                    if (!s.choosingVisual) {
                        s.targetTitleId = title.id;
                        s.selectedTitleId.clear();
                    } else {
                        s.selectedTitleId = title.id;
                        s.colorId = title.colorId;
                        s.glowColorId = title.glowColorId;
                    }
                }
            }
            const int rows = (static_cast<int>(matches.size()) + grid.columns - 1) / grid.columns;
            ReserveSpace(ImVec2(width, rows * (cardHeight + grid.gap) - grid.gap + m.xl));
        }
    }
    EndScrollArea();
    DrawOwnedPrompt(context);
}

void TitlesPage::StartOwnedScan(PageContext& context) {
    context.services.game->Refresh();
    if (context.services.game->Status().running) {
        PushToast(ToastTone::Warning, "Close Rocket League first",
                  "Reach the main menu, close the game, then click Show owned only to scan your titles.");
        return;
    }
    detectingOwned_ = true;
    backend::ITitleCatalog* catalog = context.services.titles;
    ownedTask_ = std::async(std::launch::async, [catalog]() {
        std::string error;
        auto ids = catalog->DetectOwnedTitleIds(error);
        return std::make_pair(std::move(ids), std::move(error));
    });
}

void TitlesPage::DrawOwnedPrompt(PageContext& context) {
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    ModalOptions options;
    options.title = "Show your owned titles";
    options.description = "RocketSwap reads the inventory saved on this PC.";
    options.icon = icons::Icon::Titles;
    options.width = std::round(500.0f * scale);
    const ModalFrame frame = BeginModal("##ownedTitlesPrompt", options,
        std::round(92.0f * scale), ButtonHeight(ButtonSize::Medium));
    if (!frame.open) return;
    draw::TextWrapped(ImGui::GetWindowDrawList(), type::Role::Body, frame.body.Min,
        frame.body.GetWidth(), theme::C().textSecondary,
        "Launch Rocket League once, wait until the main menu appears, then close the game. Return here and scan your titles.");
    ImRect actions = frame.footer;
    ButtonOptions launch; launch.variant = ButtonVariant::Primary;
    ButtonOptions scan; scan.variant = ButtonVariant::Secondary;
    const ImRect launchBox = TakeRight(actions, ButtonWidth("Go to Launch", launch));
    actions.Max.x -= m.md;
    const ImRect scanBox = TakeRight(actions, ButtonWidth("Scan now", scan));
    if (Button("##ownedTitlesLaunch", launchBox, "Go to Launch", launch)) {
        context.state->inventoryLaunchPromptSeen = true;
        context.state->inventoryGameSeenRunning = false;
        scanAfterLaunch_ = true;
        CloseModal();
        context.state->Navigate(app::PageId::Launch);
    }
    if (Button("##ownedTitlesScan", scanBox, "Scan now", scan)) {
        context.state->inventoryLaunchPromptSeen = true;
        CloseModal();
        StartOwnedScan(context);
    }
    EndModal(frame);
}

void TitlesPage::DrawPreview(const ImRect& bounds, PageContext& context) {
    app::TitlesState& s = context.state->titles;
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    Surface(bounds);

    const std::vector<backend::Title>& titles = context.services.titles->All();
    const backend::Title* selected = nullptr;
    for (const backend::Title& title : titles) {
        if (title.id == s.selectedTitleId) {
            selected = &title;
            break;
        }
    }

    if (selected == nullptr) {
        EmptyStateOptions empty;
        empty.icon = icons::Icon::Titles;
        empty.title = "No title selected";
        empty.description = "Pick a title from the list to preview it and adjust its colours.";
        empty.compact = true;
        EmptyState("##titlePreviewEmpty", bounds, empty);
        return;
    }

    ImRect area = Inset(bounds, m.xxl, m.xxl);

    // --- in-game preview ---------------------------------------------------
    {
        const ImRect heading = TakeTop(area, type::LineHeight(type::Role::Overline));
        draw::TextIn(dl, type::Role::Overline, heading, c.textTertiary, "Preview",
                     draw::Align::Left);
        SkipTop(area, m.md);

        const ImRect card = TakeTop(area, std::round(104.0f * scale));
        draw::Rect(dl, card, c.canvasDeep, m.radiusLg);
        draw::RectOutline(dl, card, c.borderSubtle, m.radiusLg);

        const backend::TitleColor* color = context.services.titles->FindColor(s.colorId);
        const backend::TitleColor* glow = context.services.titles->FindColor(s.glowColorId);
        const unsigned int textRgb = selected->custom
            ? HexRgb(s.customColorHex, 0xFFFFFF) : color->rgb;
        const unsigned int glowRgb = selected->custom
            ? HexRgb(s.customGlowHex, 0x000000) : glow->rgb;
        const std::string text = TitleText(*selected, s);

        const float nameHeight = type::LineHeight(type::Role::BodyStrong);
        const float titleHeight = type::LineHeight(type::Role::SectionTitle);
        float y = std::round(card.GetCenter().y - (nameHeight + m.xs + titleHeight) * 0.5f);

        const ImRect nameBox(card.Min.x, y, card.Max.x, y + nameHeight);
        draw::TextIn(dl, type::Role::BodyStrong, nameBox, c.textSecondary, "YourNameHere",
                     draw::Align::Center, false);
        y += nameHeight + m.xs;

        const ImVec2 size = draw::TextSize(type::Role::SectionTitle, text.c_str());
        DrawGlowText(dl, type::Role::SectionTitle,
                     ImVec2(std::round(card.GetCenter().x - size.x * 0.5f), y), text.c_str(),
                     theme::Hex(textRgb), theme::Hex(glowRgb), 1.0f);
        SkipTop(area, m.xxl);
    }

    // --- colours -----------------------------------------------------------
    {
        const backend::TitleColor* originalColor = context.services.titles->FindColor(selected->colorId);
        const backend::TitleColor* originalGlow = context.services.titles->FindColor(selected->glowColorId);
        const std::string colorText = selected->custom ? s.customColorHex : originalColor->name;
        const std::string glowText = selected->custom ? s.customGlowHex : originalGlow->name;
        KeyValue(TakeTop(area, type::LineHeight(type::Role::Body) + m.sm), "Text colour",
                 colorText.c_str());
        KeyValue(TakeTop(area, type::LineHeight(type::Role::Body) + m.sm), "Glow",
                 glowText.c_str());
        if (selected->custom) {
            SkipTop(area, m.md);
            ButtonOptions edit; edit.variant = ButtonVariant::Secondary;
            if (Button("##editCustomTitle", TakeTop(area, ButtonHeight(edit.size)),
                       "Edit custom title", edit)) customModalRequested_ = true;
        }
        SkipTop(area, m.xl);
    }

    // --- metadata ----------------------------------------------------------
    {
        draw::HDivider(dl, area.Min.x, area.Max.x, area.Min.y, c.borderSubtle);
        SkipTop(area, m.xl);
        KeyValue(TakeTop(area, type::LineHeight(type::Role::Body) + m.sm), "Source",
                 SourceLabel(selected->source).c_str());
        KeyValue(TakeTop(area, type::LineHeight(type::Role::Body) + m.sm), "Editable",
                 selected->custom ? "Yes" : "No");
    }

    // --- action ------------------------------------------------------------
    {
        const ImRect actions =
            ImRect(area.Min.x, bounds.Max.y - m.xxl - ButtonHeight(ButtonSize::Medium),
                   area.Max.x, bounds.Max.y - m.xxl);
        ButtonOptions equip;
        equip.variant = ButtonVariant::Primary;
        if (Button("##equipTitle", actions,
                   s.choosingVisual ? "Prepare title swap" : "Choose replacement", equip)) {
            if (!s.choosingVisual) {
                s.targetTitleId = selected->id;
                s.choosingVisual = true;
                s.selectedTitleId.clear();
                PushToast(ToastTone::Info, "Title selected",
                          "Now choose the title you want to display instead.");
            } else {
                const backend::Title* target = nullptr;
                for (const backend::Title& candidate : titles)
                    if (candidate.id == s.targetTitleId) { target = &candidate; break; }
                const std::string visualText = TitleText(*selected, s);
                const std::string colorValue = selected->custom ? s.customColorHex : selected->colorId;
                const std::string glowValue = selected->custom ? s.customGlowHex : selected->glowColorId;
                if (target != nullptr && context.services.titles->PrepareSwap(
                        *target, *selected, visualText, colorValue, glowValue)) {
                    PushToast(ToastTone::Success, "Title swap ready",
                              "Use Launch. Windows will request permission for the local title proxy.");
                    s.choosingVisual = false;
                    s.targetTitleId.clear();
                    successUntil_ = ImGui::GetTime() + 1.35;
                } else {
                    PushToast(ToastTone::Error, "Title swap failed",
                              context.services.titles->LastError().c_str());
                }
            }
        }
    }
}

void TitlesPage::DrawCustomTitleModal(PageContext& context) {
    app::TitlesState& s = context.state->titles;
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();

    if (customModalRequested_) {
        OpenModal("Custom title");
        customModalRequested_ = false;
    }

    ModalOptions options;
    options.title = "Custom title";
    options.description = "Set the text used by the custom entry in the title list.";
    options.icon = icons::Icon::Titles;
    options.width = std::round(460.0f * scale);

    const float bodyHeight =
        type::LineHeight(type::Role::Label) + m.sm + SearchFieldHeight() + m.md +
        type::LineHeight(type::Role::Caption) + m.xl +
        (type::LineHeight(type::Role::Label) + m.sm + DropdownHeight() + m.lg) * 2.0f;
    const ModalFrame frame =
        BeginModal("Custom title", options, bodyHeight, ButtonHeight(ButtonSize::Medium));
    if (frame.open) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImRect body = frame.body;

        const ImRect label = TakeTop(body, type::LineHeight(type::Role::Label));
        draw::TextIn(dl, type::Role::Label, label, theme::C().textSecondary, "Title text",
                     draw::Align::Left);
        SkipTop(body, m.sm);

        TextFieldOptions field;
        field.placeholder = "RocketSwap";
        field.maxLength = 32;
        TextField("##customTitle", TakeTop(body, SearchFieldHeight()), s.customText, field);
        SkipTop(body, m.md);

        char counter[64];
        std::snprintf(counter, sizeof(counter), "%d of 32 characters",
                      static_cast<int>(s.customText.size()));
        draw::TextIn(dl, type::Role::Caption, TakeTop(body, type::LineHeight(type::Role::Caption)),
                     theme::C().textTertiary, counter, draw::Align::Left);
        SkipTop(body, m.xl);

        auto colorEditor = [&](const char* id, const char* label, std::string& hex) {
            const unsigned int rgb = HexRgb(hex, 0xFFFFFF);
            float value[3] = {((rgb >> 16) & 0xFF) / 255.0f,
                              ((rgb >> 8) & 0xFF) / 255.0f,
                              (rgb & 0xFF) / 255.0f};
            draw::TextIn(dl, type::Role::Label,
                         TakeTop(body, type::LineHeight(type::Role::Label)),
                         theme::C().textSecondary, label, draw::Align::Left);
            SkipTop(body, m.sm);
            ImGui::SetCursorScreenPos(body.Min);
            ImGui::SetNextItemWidth(body.GetWidth());
            if (ImGui::ColorEdit3(id, value,
                    ImGuiColorEditFlags_PickerHueWheel | ImGuiColorEditFlags_DisplayHex))
                hex = HexFromRgb(value);
            SkipTop(body, ImGui::GetFrameHeight() + m.lg);
        };
        colorEditor("##customTextColor", "Text colour", s.customColorHex);
        colorEditor("##customGlowColor", "Glow colour", s.customGlowHex);

        ImRect footer = frame.footer;
        ButtonOptions done;
        done.variant = ButtonVariant::Primary;
        const float doneWidth = ButtonWidth("Done", done);
        if (Button("##customDone", TakeRight(footer, doneWidth), "Done", done)) {
            s.selectedTitleId = "custom-1";
            if (!s.targetTitleId.empty()) s.choosingVisual = true;
            PushToast(ToastTone::Info, "Custom replacement selected",
                      s.targetTitleId.empty() ? "Choose the original title from the list." : "Review the pair and apply it.");
            CloseModal();
        }
    }
    EndModal(frame);
}

#if 0
void TitlesPage::Draw(const ImRect& content, PageContext& context) {
    app::TitlesState& s = context.state->titles;
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();

    ImRect area = PageContentRect(content, theme::M().pageWideMaxWidth);
    const float width = area.GetWidth();

    {
        const std::vector<PageAction> actions =
            std::vector<PageAction>{{"##customTitleAction", "Custom title", icons::Icon::Sparkle,
                                       ButtonVariant::Secondary, false, nullptr}};
        const ImRect header =
            TakeTop(area, PageHeaderHeight(app::PageDescription(app::PageId::Titles), width));
        if (PageHeader(header, "Titles",
                       "Choose your original title, then choose the title that replaces it.", actions) == 0)
            customModalRequested_ = true;
    }

    const std::vector<backend::Title>& titles = context.services.titles->All();
    auto findTitle = [&](const std::string& id) -> const backend::Title* {
        for (const backend::Title& title : titles) if (title.id == id) return &title;
        return nullptr;
    };
    const backend::Title* original = findTitle(s.targetTitleId);
    const backend::Title* replacement = findTitle(s.selectedTitleId);
    {
        const float h = std::round(100.0f * scale);
        ImRect tray = TakeTop(area, h); Surface(tray);
        ImRect inner = Inset(tray, m.xl, m.md);
        const float actionW = std::round(150.0f * scale);
        ImRect action = TakeRight(inner, actionW); inner.Max.x -= m.xl;
        const float gap = m.x4l;
        const float slotW = (inner.GetWidth() - gap) * 0.5f;
        ImRect left(inner.Min, ImVec2(inner.Min.x + slotW, inner.Max.y));
        ImRect right(ImVec2(left.Max.x + gap, inner.Min.y), inner.Max);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        auto slot = [&](const char* id, const ImRect& box, const backend::Title* title,
                        const char* label, bool replacementSlot) {
            const Interaction hit = Interactive(id, box);
            const bool active = s.choosingVisual == replacementSlot;
            draw::Rect(dl, box, hit.hover > 0.01f ? c.surfaceHover : c.surfaceInset, m.radiusMd);
            draw::RectOutline(dl, box, active ? c.accent : title ? c.accentBorder : c.border,
                              m.radiusMd, active ? 1.5f : 1.0f);
            icons::DrawCentered(dl, icons::Icon::Titles,
                                ImVec2(box.Min.x + m.xl + m.iconLg * 0.5f, box.GetCenter().y),
                                m.iconLg, title ? c.accent : c.textDisabled);
            const float x = box.Min.x + m.xl + m.iconLg + m.lg;
            draw::Text(dl, type::Role::Overline, ImVec2(x, box.Min.y + m.lg), c.textTertiary, label);
            const std::string value = title ? TitleText(*title, s) : "Choose below";
            draw::Text(dl, type::Role::BodyStrong,
                       ImVec2(x, box.Min.y + m.lg + type::LineHeight(type::Role::Overline) + m.xs),
                       title ? c.textPrimary : c.textDisabled, value.c_str());
            if (hit.pressed && (!replacementSlot || original != nullptr)) {
                s.choosingVisual = replacementSlot; s.search.clear();
            }
        };
        slot("##originalTitleSlot", left, original, "Original", false);
        slot("##replacementTitleSlot", right, replacement, "Replacement", true);
        icons::DrawCentered(dl, icons::Icon::ArrowRight,
                            ImVec2(left.Max.x + gap * 0.5f, inner.GetCenter().y), m.iconMd, c.accent);
        ButtonOptions apply; apply.variant = ButtonVariant::Primary;
        apply.disabled = original == nullptr || replacement == nullptr;
        ImRect applyBox = TakeBottom(action, ButtonHeight(apply.size));
        if (Button("##applyTitlePair", applyBox,
                   "Apply title", apply)) {
            const std::string visualText = TitleText(*replacement, s);
            if (context.services.titles->PrepareSwap(*original, *replacement, visualText,
                                                     s.colorId, s.glowColorId)) {
                PushToast(ToastTone::Success, "Title swap ready", "The replacement is ready for Launch.");
                s.choosingVisual = false;
            } else PushToast(ToastTone::Error, "Title swap failed", context.services.titles->LastError().c_str());
        }
        action.Max.y = applyBox.Min.y - m.sm;
        ButtonOptions clear; clear.variant = ButtonVariant::Ghost;
        if (Button("##clearTitlePair", TakeBottom(action, ButtonHeight(clear.size)), "Clear selection", clear)) {
            s.targetTitleId.clear(); s.selectedTitleId.clear(); s.choosingVisual = false; s.search.clear();
        }
        SkipTop(area, m.xl);
    }

    area.Max.y = content.Max.y - m.pagePadY;
    DrawList(area, context);

    DrawCustomTitleModal(context);

}
#endif

#if 0
void TitlesPage::Draw(const ImRect& content, PageContext& context) {
    app::TitlesState& s = context.state->titles;
    if (detectingOwned_ && ownedTask_.valid() &&
        ownedTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto result = ownedTask_.get(); detectingOwned_ = false;
        if (!result.first.empty()) {
            s.ownedTitleIds = std::move(result.first); s.ownedOnly = true;
            const std::string detail = std::to_string(s.ownedTitleIds.size()) +
                                       " owned titles were found in the local save.";
            PushToast(ToastTone::Success, "Owned titles loaded", detail.c_str());
        } else {
            s.ownedOnly = false; s.ownedTitleIds.clear();
            PushToast(ToastTone::Warning, "Owned titles unavailable",
                      result.second.empty() ? "No owned titles were found." : result.second.c_str());
        }
    }
    const auto& c = theme::C(); const auto& m = theme::M(); const float scale = theme::Active().scale();
    ImRect area = PageContentRect(content, theme::M().pageWideMaxWidth); const float width = area.GetWidth();
    PageHeader(TakeTop(area, PageHeaderHeight(app::PageDescription(app::PageId::Titles), width)),
               "Title Studio", "Replace an owned title or design a custom local title.");
    const std::vector<backend::Title>& titles = context.services.titles->All();
    auto findTitle = [&](const std::string& id) -> const backend::Title* { for (const auto& title : titles) if (title.id == id) return &title; return nullptr; };
    const backend::Title* original = findTitle(s.targetTitleId); const backend::Title* replacement = findTitle(s.selectedTitleId);
    const backend::TitleColor* textColor = context.services.titles->FindColor(s.colorId);
    const backend::TitleColor* glowColor = context.services.titles->FindColor(s.glowColorId);

    ImRect studio = TakeTop(area, std::round(190.0f * scale)); Surface(studio);
    ImRect canvas = Inset(studio, m.x3l, m.xl); ImRect controls = TakeBottom(canvas, std::round(52.0f * scale)); canvas.Max.y -= m.xl;
    const float bridge = std::round(76.0f * scale); const float cardW = (canvas.GetWidth() - bridge) * 0.5f;
    ImRect source(canvas.Min, ImVec2(canvas.Min.x + cardW, canvas.Max.y));
    ImRect target(ImVec2(source.Max.x + bridge, canvas.Min.y), canvas.Max);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    auto titleCard = [&](const char* id, const ImRect& box, const backend::Title* title,
                         const char* eyebrow, bool visual) {
        const Interaction hit = Interactive(id, box); const bool active = s.choosingVisual == visual;
        draw::Rect(dl, box, active ? c.accentSubtle : hit.hover > 0.01f ? c.surfaceHover : c.surfaceInset, m.radiusLg);
        draw::RectOutline(dl, box, active ? c.accent : c.border, m.radiusLg, active ? 2.0f : 1.0f);
        draw::Text(dl, type::Role::Overline, ImVec2(box.Min.x + m.xl, box.Min.y + m.xl), active ? c.accent : c.textTertiary, eyebrow);
        const std::string value = title ? TitleText(*title, s) : "Select a title below";
        const ImVec2 size = draw::TextSize(type::Role::SectionTitle, value.c_str());
        const ImVec2 pos(std::round(box.GetCenter().x - size.x * 0.5f), std::round(box.GetCenter().y - size.y * 0.5f));
        if (title && visual) DrawGlowText(dl, type::Role::SectionTitle, pos, value.c_str(), theme::Hex(textColor->rgb), theme::Hex(glowColor->rgb), 1.0f);
        else draw::Text(dl, type::Role::SectionTitle, pos, title ? c.textPrimary : c.textDisabled, value.c_str());
        draw::TextIn(dl, type::Role::Caption,
                     ImRect(box.Min.x + m.xl, box.Max.y - m.xl - type::LineHeight(type::Role::Caption), box.Max.x - m.xl, box.Max.y - m.xl),
                     c.textTertiary, title ? SourceLabel(title->source).c_str() : (active ? "Picking this slot" : "Click to select"), draw::Align::Center);
        if (hit.pressed && (!visual || original)) { s.choosingVisual = visual; s.search.clear(); }
    };
    titleCard("##studioOriginal", source, original, "ORIGINAL TITLE", false);
    titleCard("##studioVisual", target, replacement, "REPLACEMENT TITLE", true);
    const ImVec2 arrow(source.Max.x + bridge * 0.5f, canvas.GetCenter().y);
    dl->AddCircleFilled(arrow, std::round(23.0f * scale), c.accentSubtle, 32);
    icons::DrawCentered(dl, icons::Icon::ArrowRight, arrow, m.iconLg, c.accent);

    const auto& colors = context.services.titles->Colors(); std::vector<std::string> labels; std::vector<unsigned int> swatches;
    int textIndex = 0, glowIndex = 0;
    for (size_t i = 0; i < colors.size(); ++i) { labels.push_back(colors[i].name); swatches.push_back(colors[i].rgb); if (colors[i].id == s.colorId) textIndex = static_cast<int>(i); if (colors[i].id == s.glowColorId) glowIndex = static_cast<int>(i); }
    DropdownOptions colorOptions; colorOptions.swatches = &swatches;
    ImRect textBox = TakeLeft(controls, std::round(190.0f * scale)); controls.Min.x += m.md;
    ImRect glowBox = TakeLeft(controls, std::round(190.0f * scale)); controls.Min.x += m.md;
    if (Dropdown("##studioTextColor", textBox, labels, textIndex, colorOptions)) s.colorId = colors[static_cast<size_t>(textIndex)].id;
    if (Dropdown("##studioGlowColor", glowBox, labels, glowIndex, colorOptions)) s.glowColorId = colors[static_cast<size_t>(glowIndex)].id;
    ImRect applyBox = TakeRight(controls, std::round(140.0f * scale)); controls.Max.x -= m.md;
    ImRect clearBox = TakeRight(controls, std::round(90.0f * scale)); controls.Max.x -= m.md;
    ImRect customBox = TakeRight(controls, std::round(130.0f * scale));
    ButtonOptions primary; primary.variant = ButtonVariant::Primary; primary.disabled = !original || !replacement;
    if (Button("##studioApply", applyBox, "Apply title", primary)) {
        const std::string visualText = TitleText(*replacement, s);
        if (context.services.titles->PrepareSwap(*original, *replacement, visualText, s.colorId, s.glowColorId)) PushToast(ToastTone::Success, "Title ready", "The local replacement is prepared.");
        else PushToast(ToastTone::Error, "Title failed", context.services.titles->LastError().c_str());
    }
    ButtonOptions secondary; secondary.variant = ButtonVariant::Secondary;
    if (Button("##studioClear", clearBox, "Clear", secondary)) { s.targetTitleId.clear(); s.selectedTitleId.clear(); s.choosingVisual = false; }
    ButtonOptions custom; custom.variant = ButtonVariant::Subtle; custom.leadingIcon = icons::Icon::Sparkle;
    if (Button("##studioCustom", customBox, "Custom", custom)) customModalRequested_ = true;
    SkipTop(area, m.x4l);
    SectionHeading(TakeTop(area, SectionHeadingHeight("Title catalogue", s.choosingVisual ? "Choose the replacement title." : "Choose the owned title to replace.", width) + m.lg),
                   "Title catalogue", s.choosingVisual ? "Choose the replacement title." : "Choose the owned title to replace.");
    area.Max.y = content.Max.y - m.pagePadY; DrawList(area, context); DrawCustomTitleModal(context);
}
#endif

void TitlesPage::Draw(const ImRect& content, PageContext& context) {
    app::TitlesState& s = context.state->titles;
    if (scanAfterLaunch_ && context.state->inventoryGameSeenRunning) {
        context.services.game->Refresh();
        if (!context.services.game->Status().running) {
            scanAfterLaunch_ = false;
            StartOwnedScan(context);
        }
    }
    if (detectingOwned_ && ownedTask_.valid() &&
        ownedTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto result = ownedTask_.get();
        detectingOwned_ = false;
        if (!result.first.empty()) {
            s.ownedTitleIds = std::move(result.first);
            s.ownedOnly = true;
            context.state->preferences.ownedInventorySynced = true;
            const std::string detail = std::to_string(s.ownedTitleIds.size()) +
                                       " owned titles were found in the local save.";
            PushToast(ToastTone::Success, "Owned titles loaded", detail.c_str());
        } else {
            s.ownedOnly = false;
            PushToast(ToastTone::Warning, "Owned titles unavailable",
                      result.second.empty() ? "No owned titles were found."
                                            : result.second.c_str());
        }
    }
    const auto& c = theme::C(); const auto& m = theme::M(); const float scale = theme::Active().scale();
    ImRect area = PageContentRect(content, theme::M().pageWideMaxWidth); const float width = area.GetWidth();
    if (spawnTask_.valid() && spawnTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const std::string error = spawnTask_.get();
        context.services.titles->RefreshCustomTitles();
        FinishProgressToast(spawnToast_);
        PushToast(error.empty() ? ToastTone::Success : ToastTone::Error,
                  error.empty() ? "Title delivered" : "Title delivery failed",
                  error.empty() ? "Launch through RocketSwap, then equip the title in Rocket League." : error);
    }
    const auto& titles = context.services.titles->All();
    auto findTitle = [&](const std::string& id) -> const backend::Title* { for (const auto& title : titles) if (title.id == id) return &title; return nullptr; };
    const backend::Title* original = findTitle(s.targetTitleId); const backend::Title* replacement = findTitle(s.selectedTitleId);
    const char* pageDescription = "Swap titles, create custom styled titles, or show a special or crates title that other RocketSwap users can see.";
    PageHeader(TakeTop(area, PageHeaderHeight(pageDescription, width)), "Titles", pageDescription);
    std::vector<TabItem> pageTabs = {{"Title catalogue", static_cast<int>(titles.size()) - 1},
                                     {"Custom titles", -1},
                                     {"Special titles", -1},
                                     {"Crates titles", -1}};
    if (context.requestedSection >= 0) s.activeTab = context.requestedSection;
    if (Tabs("##titleModes", TakeTop(area, TabsHeight()), pageTabs, s.activeTab) ||
        context.requestedSection >= 0) {
        s.search.clear(); s.sourceFilter = 0;
    }
    SkipTop(area, m.xl);

    if (s.activeTab == 2 || s.activeTab == app::TitlesState::kCratesTab) {
        // Both tabs share the Discord connection and the one title shown in-game.
        const bool crates = s.activeTab == app::TitlesState::kCratesTab;
        const char* tabName = crates ? "Crates titles" : "Special titles";
        ImGui::SetCursorScreenPos(area.Min);
        if (BeginScrollArea(crates ? "##cratesTitlesTab" : "##specialTitlesTab", area.GetSize())) {
            ImRect canvas = PageColumn(area.GetWidth(), 1040.0f * scale);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const auto st = app::SpecialTitles::Instance().Status();
            auto ownsRoleKey = [&](const char* key) -> bool {
                for (const auto& t : st.titles) if (t.key == key) return true;
                return false;
            };
            const app::SpecialTitleOption* activeOpt = nullptr;
            const app::SpecialTitleOption* activeInOtherTab = nullptr;
            for (const auto& t : st.titles) {
                if (t.key == st.selectedTitle) { (t.earned == crates ? activeOpt : activeInOtherTab) = &t; break; }
            }
            const auto ownedHere = std::count_if(st.titles.begin(), st.titles.end(),
                                                 [&](const auto& t) { return t.earned == crates; });

            // 1. Discord sign-in and title selector card
            const float buttonHeight = ButtonHeight(ButtonSize::Medium);
            const float syncInnerW = std::max(120.0f, canvas.GetWidth() - m.x3l * 2.0f);
            const std::string syncHeading = st.synced && !st.username.empty()
                ? ("Discord connected (" + st.username + ")")
                : (st.synced ? "Discord connected" : "Connect Discord");
            std::string syncDesc = st.synced
                ? (st.message.empty() ? "Choose which title to display in-game for other RocketSwap users." : st.message)
                : (st.syncing ? st.message
                   : crates ? "Sign in with the Discord account you open crates with to equip the titles you won. All other RocketSwap users will see them."
                            : "Sign in with Discord (optional) to show a special title you own to other RocketSwap users.");
            if (st.synced && !st.titles.empty() && ownedHere == 0) {
                syncDesc = crates ? "You don't have any crates titles yet." : "You don't have a special title yet.";
            } else if (st.synced && activeInOtherTab != nullptr) {
                syncDesc += " Right now that's " + activeInOtherTab->title + ", from " +
                            (crates ? "Special titles." : "Crates titles.");
            }
            const float syncDescH = draw::TextWrappedHeight(type::Role::Body, syncInnerW, syncDesc.c_str());
            const float bridgeWarnH = st.bridgeProblem.empty() ? 0.0f
                : (m.md + draw::TextWrappedHeight(type::Role::Caption, syncInnerW, st.bridgeProblem.c_str()));
            const float previewH = (st.synced && activeOpt != nullptr) ? (m.lg + 58.0f * scale) : 0.0f;
            const char* publicNote = "While a title is on, your game account ID and title are on a public list, so other RocketSwap users can see it.";
            const float publicNoteH = m.md + draw::TextWrappedHeight(type::Role::Caption, syncInnerW, publicNote);
            // A long list gets a search box, and the buttons move above it.
            const bool longList = ownedHere > 15;
            const std::string titleSearch = longList ? Lower(s.search) : std::string{};
            std::vector<const app::SpecialTitleOption*> shownTitles;
            for (const auto& title : st.titles) {
                if (title.earned != crates) continue;
                if (titleSearch.empty() || Lower(title.title).find(titleSearch) != std::string::npos) shownTitles.push_back(&title);
            }
            const int pillCount = static_cast<int>(shownTitles.size()) + 1;
            const float pillGap = m.sm;
            const float minPillW = 190.0f * scale;
            const int pillCols = std::max(1, static_cast<int>((syncInnerW + pillGap) / (minPillW + pillGap)));
            const int pillRows = (pillCount + pillCols - 1) / pillCols;
            const float selectorGridH = pillRows * buttonHeight + (pillRows - 1) * pillGap;
            const float selectorSearchH = longList ? SearchFieldHeight() + m.md : 0.0f;
            const float selectorH = (st.synced && ownedHere > 0) ? (m.lg + selectorSearchH + selectorGridH) : 0.0f;
            const float syncCardH = m.x3l * 2.0f + type::LineHeight(type::Role::SectionTitle) + m.sm +
                                    syncDescH + publicNoteH + bridgeWarnH + previewH + selectorH + m.lg + buttonHeight;
            ImRect syncCard = TakeTop(canvas, syncCardH);
            draw::Shadow(dl, syncCard, m.radiusXl, 10.0f * scale, 0.25f);
            Surface(syncCard, SurfaceLevel::Raised, m.radiusXl);
            draw::RectOutline(dl, syncCard, st.synced ? c.accentBorder : c.borderSubtle, m.radiusXl);
            ImRect si = Inset(syncCard, m.x3l);
            draw::TextIn(dl, type::Role::SectionTitle, TakeTop(si, type::LineHeight(type::Role::SectionTitle)),
                         c.textPrimary, syncHeading.c_str(), draw::Align::Left);
            SkipTop(si, m.sm);
            draw::TextWrapped(dl, type::Role::Body, TakeTop(si, syncDescH).Min, syncInnerW, c.textSecondary, syncDesc.c_str());
            SkipTop(si, m.md);
            draw::TextWrapped(dl, type::Role::Caption, TakeTop(si, publicNoteH - m.md).Min, syncInnerW, c.textTertiary, publicNote);
            if (!st.bridgeProblem.empty()) {
                SkipTop(si, m.md);
                draw::TextWrapped(dl, type::Role::Caption, TakeTop(si, bridgeWarnH - m.md).Min,
                                  syncInnerW, c.warning, st.bridgeProblem.c_str());
            }
            if (st.synced && activeOpt != nullptr) {
                SkipTop(si, m.lg);
                const ImRect stage = TakeTop(si, 58.0f * scale);
                draw::Rect(dl, stage, c.surfaceInset, m.radiusMd);
                draw::RectOutline(dl, stage, c.borderSubtle, m.radiusMd);
                const auto previewRole = type::Role::SectionTitle;
                const auto textSz = draw::TextSize(previewRole, activeOpt->title.c_str());
                dl->PushClipRect(stage.Min + ImVec2(m.md, 0), stage.Max - ImVec2(m.md, 0), true);
                DrawGlowText(dl, previewRole, stage.GetCenter() - textSz * 0.5f, activeOpt->title.c_str(),
                             theme::Hex(HexRgb(activeOpt->color, 0xFFFFFF)),
                             theme::Hex(HexRgb(activeOpt->glowColor, 0xFFFFFF)), 1.0f);
                dl->PopClipRect();
            }
            ImRect actions;
            if (longList) {
                SkipTop(si, m.lg);
                actions = TakeTop(si, buttonHeight);
            }
            if (st.synced && ownedHere > 0) {
                SkipTop(si, m.lg);
                if (longList) {
                    SearchFieldOptions searchOptions;
                    searchOptions.placeholder = "Search your titles";
                    SearchField("##specialTitleSearch", TakeTop(si, SearchFieldHeight()), s.search, searchOptions);
                    SkipTop(si, m.md);
                }
                ImRect pills = TakeTop(si, selectorGridH);
                const float pillW = (pillCount <= pillCols)
                    ? std::min(216.0f * scale, (pills.GetWidth() - pillGap * (pillCount - 1)) / static_cast<float>(pillCount))
                    : ((pills.GetWidth() - pillGap * (pillCols - 1)) / static_cast<float>(pillCols));
                auto drawChoice = [&](int idx, const std::string& key, const std::string& text) {
                    const int rIdx = idx / pillCols;
                    const int cIdx = idx % pillCols;
                    const float x = pills.Min.x + static_cast<float>(cIdx) * (pillW + pillGap);
                    const float y = pills.Min.y + static_cast<float>(rIdx) * (buttonHeight + pillGap);
                    ImRect r(x, y, x + pillW, y + buttonHeight);
                    if (longList && !InView(r)) return;
                    ButtonOptions opt;
                    opt.variant = (st.selectedTitle == key) ? ButtonVariant::Primary : ButtonVariant::Secondary;
                    if (Button(("##stChoice_" + key).c_str(), r, text.c_str(), opt)) {
                        app::SpecialTitles::Instance().SelectTitle(key);
                    }
                };
                drawChoice(0, "", "Off");
                for (size_t i = 0; i < shownTitles.size(); ++i) {
                    drawChoice(static_cast<int>(i + 1), shownTitles[i]->key, shownTitles[i]->title);
                }
            }
            if (!longList) {
                SkipTop(si, m.lg);
                actions = TakeTop(si, buttonHeight);
            }
            if (!st.synced && !st.syncing) {
                ButtonOptions syncBtn;
                syncBtn.variant = ButtonVariant::Primary;
                syncBtn.trailingIcon = icons::Icon::ExternalLink;
                if (Button("##syncDiscordRole", ImRect(actions.Min.x, actions.Min.y, actions.Min.x + 210.0f * scale, actions.Max.y),
                           "Connect Discord", syncBtn)) {
                    if (!app::SpecialTitles::Instance().BeginDiscordSync()) {
                        PushToast(ToastTone::Error, tabName, "Could not start the Discord sign-in.");
                    }
                }
            } else if (st.syncing) {
                ButtonOptions cancelBtn;
                cancelBtn.variant = ButtonVariant::Secondary;
                if (Button("##cancelDiscordSync", ImRect(actions.Min.x, actions.Min.y, actions.Min.x + 140.0f * scale, actions.Max.y),
                           "Cancel", cancelBtn)) {
                    app::SpecialTitles::Instance().CancelDiscordSync();
                }
            } else {
                ButtonOptions refreshBtn;
                refreshBtn.variant = ButtonVariant::Secondary;
                const float bw = 136.0f * scale;
                if (Button("##refreshDiscordRole", ImRect(actions.Min.x, actions.Min.y, actions.Min.x + bw, actions.Max.y),
                           "Refresh titles", refreshBtn)) {
                    app::SpecialTitles::Instance().RefreshRoles();
                    PushToast(ToastTone::Info, tabName, "Checking your titles...");
                }
                ButtonOptions disconnectBtn;
                disconnectBtn.variant = ButtonVariant::Secondary;
                if (Button("##disconnectDiscordRole",
                           ImRect(actions.Min.x + bw + m.sm, actions.Min.y, actions.Min.x + bw * 2 + m.sm, actions.Max.y),
                           "Disconnect", disconnectBtn)) {
                    app::SpecialTitles::Instance().Disconnect();
                    PushToast(ToastTone::Info, tabName, "Discord disconnected.");
                }
            }

            SkipTop(canvas, m.x3l);
            if (crates) {
                // 2. Where crates titles come from
                const char* winDesc = "Crates are free on our website, with new keys every day. Equip any title you win and all "
                                      "other RocketSwap users will see it. Won a new one? Press Refresh titles.";
                const float winDescH = draw::TextWrappedHeight(type::Role::Body, syncInnerW, winDesc);
                const ImRect winCard = TakeTop(canvas, m.x3l * 2.0f + type::LineHeight(type::Role::SectionTitle) + m.sm +
                                                           winDescH + m.lg + buttonHeight);
                draw::Shadow(dl, winCard, m.radiusXl, 10.0f * scale, 0.25f);
                Surface(winCard, SurfaceLevel::Raised, m.radiusXl);
                draw::RectOutline(dl, winCard, c.borderSubtle, m.radiusXl);
                ImRect wi = Inset(winCard, m.x3l);
                draw::TextIn(dl, type::Role::SectionTitle, TakeTop(wi, type::LineHeight(type::Role::SectionTitle)),
                             c.textPrimary, "Win more titles", draw::Align::Left);
                SkipTop(wi, m.sm);
                draw::TextWrapped(dl, type::Role::Body, TakeTop(wi, winDescH).Min, syncInnerW, c.textSecondary, winDesc);
                SkipTop(wi, m.lg);
                ButtonOptions openCrates;
                openCrates.variant = st.synced ? ButtonVariant::Primary : ButtonVariant::Secondary;
                openCrates.trailingIcon = icons::Icon::ExternalLink;
                if (Button("##openCratesFromTitles", TakeLeft(wi, 210.0f * scale), "Open crates", openCrates)) OpenCratesWebsite();
                SkipTop(canvas, PageBottomPadding());
                ReserveTo(canvas.Min.y);
                EndScrollArea();
                return;
            }

            // 2. All Special Titles Showcase Card
            struct SpecialRoleDisplay {
                const char* key;
                const char* title;
                const char* iconPath;
                uint32_t color;
                uint32_t glow;
            };
            static constexpr SpecialRoleDisplay kStaffRoles[] = {
                {"developer",         "RS DEVELOPER",         nullptr, 0xFF00BEu, 0xFF0070u},
                {"admin",             "RS DISCORD ADMIN",     nullptr, 0xE74C3Cu, 0xE74C3Cu},
                {"community_manager", "RS COMMUNITY MANAGER", nullptr, 0x44002Du, 0xFF86D5u},
                {"core_contributor",  "RS CORE CONTRIBUTOR",  nullptr, 0x4CB81Eu, 0x00996Bu},
                {"qa",                "RS QA TESTER",         nullptr, 0x9B59B6u, 0x6D3E7Fu},
                {"senior_support",    "RS SENIOR SUPPORT",    nullptr, 0x3498DBu, 0x246A99u},
                {"tier2_support",     "RS TIER 2 SUPPORT",    nullptr, 0x3498DBu, 0x246A99u},
                {"tier1_support",     "RS TIER 1 SUPPORT",    nullptr, 0x3498DBu, 0x246A99u},
            };
            static constexpr SpecialRoleDisplay kSupporterRoles[] = {
                {"vip_supporter",   "RS VIP SUPPORTER",   nullptr, 0xF1C40Fu, 0xA9890Au},
                {"elite_supporter", "RS ELITE SUPPORTER", nullptr, 0xE67E22u, 0xA15818u},
                {"supporter",       "RS SUPPORTER",       nullptr, 0x2ECC71u, 0x208F4Fu},
            };
            static constexpr SpecialRoleDisplay kHolidayRoles[] = {
                {"holiday26_santas_helper", "RS SANTA'S HELPER '26", "images/holiday-roles/santas-helper.png", 0xFFE066u, 0xFF0000u},
                {"holiday26_head_toymaker", "RS HEAD TOYMAKER '26",  "images/holiday-roles/head-toymaker.png", 0x3F79F4u, 0xFACC15u},
                {"holiday26_holiday_hero",  "RS HOLIDAY HERO '26",   "images/holiday-roles/holiday-hero.png",  0xFF0000u, 0x008A03u},
                {"holiday26_dasher",        "RS DASHER '26",         "images/holiday-roles/dasher.png",        0x38BDF8u, 0xBAE6FDu},
                {"holiday26_dancer",        "RS DANCER '26",         "images/holiday-roles/dancer.png",        0x955BC9u, 0xFDE047u},
                {"holiday26_prancer",       "RS PRANCER '26",        "images/holiday-roles/prancer.png",       0xF87171u, 0xF8FAFCu},
                {"holiday26_vixen",         "RS VIXEN '26",          "images/holiday-roles/vixen.png",         0x22C55Eu, 0xFB7185u},
                {"holiday26_donner",        "RS DONNER '26",         "images/holiday-roles/donner.png",        0x60A5FAu, 0x686868u},
                {"holiday26_cupid",         "RS CUPID '26",          "images/holiday-roles/cupid.png",         0xFF5DA2u, 0xFBCFE8u},
                {"holiday26_comet",         "RS COMET '26",          "images/holiday-roles/comet.png",         0x2268EEu, 0x000000u},
                {"holiday26_blitzen",       "RS BLITZEN '26",        "images/holiday-roles/blitzen.png",       0x5561F7u, 0xFACC15u},
                {"holiday26_rudolph",       "RS RUDOLPH '26",        "images/holiday-roles/rudolph.png",       0xFF1E38u, 0xFFD700u},
            };
            auto hexToCol = [](uint32_t rgb) -> ImU32 {
                return IM_COL32((rgb >> 16) & 0xFFu, (rgb >> 8) & 0xFFu, rgb & 0xFFu, 255u);
            };
            const float listInnerW = std::max(120.0f, canvas.GetWidth() - m.x3l * 2.0f);
            const char* listDesc = "These special Discord roles grant exclusive in-game titles visible to all RocketSwap users. Roles you own are highlighted once Discord is connected above.";
            const float listDescH = draw::TextWrappedHeight(type::Role::Body, listInnerW, listDesc);
            const float chipGap = m.sm;
            const float chipH = 44.0f * scale;
            const int chipCols = listInnerW >= 680.0f * scale ? 3 : (listInnerW >= 420.0f * scale ? 2 : 1);
            const float chipW = (listInnerW - chipGap * static_cast<float>(chipCols - 1)) / static_cast<float>(chipCols);
            const float subheadH = type::LineHeight(type::Role::Caption);
            auto gridHeight = [&](int count) -> float {
                const int rows = (count + chipCols - 1) / chipCols;
                return rows * chipH + std::max(0, rows - 1) * chipGap;
            };
            const float staffGridH = gridHeight(static_cast<int>(std::size(kStaffRoles)));
            const float suppGridH = gridHeight(static_cast<int>(std::size(kSupporterRoles)));
            const float holGridH = gridHeight(static_cast<int>(std::size(kHolidayRoles)));
            const float listCardH = m.x3l * 2.0f + type::LineHeight(type::Role::SectionTitle) + m.sm + listDescH +
                                    m.xl + subheadH + m.sm + staffGridH +
                                    m.xl + subheadH + m.sm + suppGridH +
                                    m.xl + subheadH + m.sm + holGridH;
            ImRect listCard = TakeTop(canvas, listCardH);
            draw::Shadow(dl, listCard, m.radiusXl, 10.0f * scale, 0.25f);
            Surface(listCard, SurfaceLevel::Raised, m.radiusXl);
            draw::RectOutline(dl, listCard, c.borderSubtle, m.radiusXl);
            ImRect li = Inset(listCard, m.x3l);
            draw::TextIn(dl, type::Role::SectionTitle, TakeTop(li, type::LineHeight(type::Role::SectionTitle)),
                         c.textPrimary, "Available Special Titles", draw::Align::Left);
            SkipTop(li, m.sm);
            draw::TextWrapped(dl, type::Role::Body, TakeTop(li, listDescH).Min, listInnerW, c.textSecondary, listDesc);

            auto drawRoleGrid = [&](const char* groupTitle, const SpecialRoleDisplay* roles, int count, float gridH) {
                SkipTop(li, m.xl);
                draw::TextIn(dl, type::Role::Caption, TakeTop(li, subheadH), c.textTertiary, groupTitle, draw::Align::Left);
                SkipTop(li, m.sm);
                ImRect grid = TakeTop(li, gridH);
                for (int i = 0; i < count; ++i) {
                    const int rIdx = i / chipCols;
                    const int cIdx = i % chipCols;
                    const float x = grid.Min.x + static_cast<float>(cIdx) * (chipW + chipGap);
                    const float y = grid.Min.y + static_cast<float>(rIdx) * (chipH + chipGap);
                    const ImRect chip(x, y, x + chipW, y + chipH);
                    const bool owned = st.synced && ownsRoleKey(roles[i].key);
                    const bool active = owned && st.selectedTitle == roles[i].key;
                    Surface(chip, SurfaceLevel::Inset, m.radiusMd);
                    draw::RectOutline(dl, chip, active ? theme::Hex(roles[i].color) : (owned ? c.accentBorder : c.borderSubtle), m.radiusMd);

                    float leftX = chip.Min.x + m.md;
                    if (roles[i].iconPath != nullptr) {
                        const float iconSz = 24.0f * scale;
                        const ImRect iconBox(chip.Min.x + m.sm, chip.GetCenter().y - iconSz * 0.5f,
                                             chip.Min.x + m.sm + iconSz, chip.GetCenter().y + iconSz * 0.5f);
                        const auto iconTex = context.Image(roles[i].iconPath);
                        if (iconTex.valid()) dl->AddImage(iconTex.id, iconBox.Min, iconBox.Max);
                        leftX = iconBox.Max.x + m.sm;
                    }
                    const float swW = 22.0f * scale;
                    const float swH = 10.0f * scale;
                    const ImRect swatch(chip.Max.x - m.md - swW, chip.GetCenter().y - swH * 0.5f,
                                        chip.Max.x - m.md, chip.GetCenter().y + swH * 0.5f);
                    const ImU32 colA = hexToCol(roles[i].color);
                    const ImU32 colB = hexToCol(roles[i].glow);
                    dl->AddRectFilledMultiColor(swatch.Min, swatch.Max, colA, colB, colB, colA);
                    draw::RectOutline(dl, swatch, c.borderSubtle, 2.0f * scale);

                    const ImRect labelRect(leftX, chip.Min.y, swatch.Min.x - m.sm, chip.Max.y);
                    draw::TextIn(dl, type::Role::BodyStrong, labelRect,
                                 owned ? c.textPrimary : c.textSecondary, roles[i].title, draw::Align::Left);
                }
            };
            drawRoleGrid("STAFF & CONTRIBUTORS", kStaffRoles, static_cast<int>(std::size(kStaffRoles)), staffGridH);
            drawRoleGrid("SUPPORTER ROLES", kSupporterRoles, static_cast<int>(std::size(kSupporterRoles)), suppGridH);
            drawRoleGrid("HOLIDAY '26 LIMITED-TIME ROLES", kHolidayRoles, static_cast<int>(std::size(kHolidayRoles)), holGridH);

            SkipTop(canvas, PageBottomPadding());
            ReserveTo(canvas.Min.y);
        }
        EndScrollArea();
        return;
    }

    if (s.activeTab == 1) {
        struct Preset { const char* color; const char* glow; };
        static constexpr Preset presets[] = {
            {"#FF2800", "#FF2800"}, {"#AEF7FF", "#43AFFF"}, {"#DBD2FF", "#8C50FF"},
            {"#FFEB5C", "#FFA300"}, {"#BF5FFF", "#BF5FFF"}, {"#FF8DDD", "#FF8DDD"},
            {"#00FFAA", "#00FFFF"}, {"#FFA900", "#0062FF"}, {"#9BFF00", "#52FF00"},
            {"#FFCF5C", "#FFA300"}, {"#FF3D57", "#FF001E"}, {"#F0FFF9", "#E8E8E8"},
        };
        ImGui::SetCursorScreenPos(area.Min);
        if (BeginScrollArea("##customTitleStudio", area.GetSize())) {
            ImRect canvas = PageColumn(area.GetWidth(), 1080.0f * scale);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const bool stacked = canvas.GetWidth() < 560.0f * scale;
            const float rightWidth = std::round(canvas.GetWidth() * 0.42f);
            ImRect editor = canvas, actions = canvas;
            if (!stacked) { actions = TakeRight(editor, rightWidth); editor.Max.x -= m.xl; }
            const GridSpec grid = ComputeGrid(editor.GetWidth() - m.xl * 2, 64.0f * scale, m.sm, 3, 6);
            const int rows = (static_cast<int>(std::size(presets)) + grid.columns - 1) / grid.columns;
            const float tileHeight = 54.0f * scale;
            const float editorHeight = 222.0f * scale + rows * (tileHeight + grid.gap);
            ImRect editorCard = TakeTop(editor, editorHeight); Surface(editorCard);
            ImRect body = Inset(editorCard, m.xl, m.xl);
            auto label = [&](ImRect& box, const char* text) {
                draw::Text(dl, type::Role::Label, box.Min, c.textSecondary, text);
                SkipTop(box, type::LineHeight(type::Role::Label) + m.sm);
            };
            label(body, "Title text");
            TextFieldOptions field; field.placeholder = "Enter your custom title";
            TextField("##inlineCustomTitle", TakeTop(body, SearchFieldHeight()), s.customText, field);
            int units = 0; size_t bytes = 0;
            while (bytes < s.customText.size()) {
                unsigned int codepoint = 0;
                const int consumed = ImTextCharFromUtf8(&codepoint, s.customText.data() + bytes,
                                                        s.customText.data() + s.customText.size());
                if (consumed <= 0 || units + (codepoint > 0xFFFF ? 2 : 1) > 32) break;
                units += codepoint > 0xFFFF ? 2 : 1; bytes += static_cast<size_t>(consumed);
            }
            if (bytes < s.customText.size()) s.customText.resize(bytes);
            SkipTop(body, m.sm);
            draw::Text(dl, type::Role::Caption, body.Min, c.textTertiary, "Up to 32 characters");
            SkipTop(body, type::LineHeight(type::Role::Caption) + m.xl);
            label(body, "Color style");
            const ImVec2 origin = body.Min;
            for (size_t i = 0; i < std::size(presets); ++i) {
                const int column = static_cast<int>(i) % grid.columns;
                const int rowIndex = static_cast<int>(i) / grid.columns;
                const ImRect tile(origin.x + column * (grid.cellWidth + grid.gap),
                                  origin.y + rowIndex * (tileHeight + grid.gap),
                                  origin.x + column * (grid.cellWidth + grid.gap) + grid.cellWidth,
                                  origin.y + rowIndex * (tileHeight + grid.gap) + tileHeight);
                char id[48]; std::snprintf(id, sizeof(id), "##customPreset%zu", i);
                const Interaction hit = Interactive(id, tile);
                const bool selected = s.customColorHex == presets[i].color && s.customGlowHex == presets[i].glow;
                draw::Rect(dl, tile, theme::Mix(c.canvasDeep, c.surfaceHover, hit.hover * 0.65f), m.radiusMd);
                draw::RectOutline(dl, tile, selected ? c.textSecondary : c.border, m.radiusMd,
                                  selected ? 1.5f * scale : m.borderWidth);
                const ImVec2 textSize = draw::TextSize(type::Role::PageTitle, "Aa");
                DrawGlowText(dl, type::Role::PageTitle, tile.GetCenter() - textSize * 0.5f, "Aa",
                             theme::Hex(HexRgb(presets[i].color, 0xFFFFFF)),
                             theme::Hex(HexRgb(presets[i].glow, 0)), 1.0f);
                if (hit.pressed) { s.customColorHex = presets[i].color; s.customGlowHex = presets[i].glow; }
            }
            SkipTop(body, rows * (tileHeight + grid.gap) + m.lg);
            ImRect colorLeft = body, colorRight = TakeRight(colorLeft, (body.GetWidth() - m.lg) * 0.5f);
            colorLeft.Max.x -= m.lg;
            auto colorEditor = [&](const char* id, const char* text, ImRect box, std::string& hex) {
                label(box, text);
                const auto rgb = HexRgb(hex, 0xFFFFFF);
                const ImRect trigger = TakeTop(box, ButtonHeight(ButtonSize::Medium));
                if (Button(id, trigger, hex.c_str())) ImGui::OpenPopup(id);
                const float chip = 16.0f * scale;
                draw::Rect(dl, ImRect(trigger.Min.x + m.md, trigger.GetCenter().y - chip * 0.5f,
                                     trigger.Min.x + m.md + chip, trigger.GetCenter().y + chip * 0.5f),
                           theme::Hex(rgb), m.radiusXs);
                const auto* viewport = ImGui::GetMainViewport();
                const ImVec2 popupSize(320.0f * scale, 326.0f * scale);
                const ImVec2 workMax = viewport->WorkPos + viewport->WorkSize;
                const float popupY = trigger.Max.y + m.xs + popupSize.y <= workMax.y - m.sm
                    ? trigger.Max.y + m.xs : trigger.Min.y - popupSize.y - m.xs;
                ImGui::SetNextWindowPos(ImVec2(
                    std::clamp(trigger.Min.x, viewport->WorkPos.x + m.sm, workMax.x - popupSize.x - m.sm),
                    std::clamp(popupY, viewport->WorkPos.y + m.sm, workMax.y - popupSize.y - m.sm)));
                ImGui::SetNextWindowSize(popupSize);
                ImGui::PushStyleColor(ImGuiCol_PopupBg, c.surface);
                ImGui::PushStyleColor(ImGuiCol_Border, c.border);
                ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, m.radiusLg);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(m.lg, m.lg));
                if (ImGui::BeginPopup(id, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar)) {
                ImDrawList* popupDraw = ImGui::GetWindowDrawList();
                ImRect picker(ImGui::GetCursorScreenPos(), ImGui::GetCursorScreenPos() + ImGui::GetContentRegionAvail());
                draw::Text(popupDraw, type::Role::BodyStrong, picker.Min, c.textPrimary, text);
                SkipTop(picker, type::LineHeight(type::Role::BodyStrong) + m.lg);
                float value[3] = {((rgb >> 16) & 255) / 255.0f, ((rgb >> 8) & 255) / 255.0f, (rgb & 255) / 255.0f};
                if (ColorWheel(id, TakeTop(picker, 230.0f * scale), value)) hex = HexFromRgb(value);
                SkipTop(picker, m.lg);
                ImRect hexRow = TakeTop(picker, SearchFieldHeight());
                ImRect hexLabel = TakeLeft(hexRow, 40.0f * scale);
                draw::TextIn(popupDraw, type::Role::Label, hexLabel, c.textSecondary, "HEX", draw::Align::Left);
                std::string edited = hex;
                if (!edited.empty() && edited.front() == '#') edited.erase(0, 1);
                TextFieldOptions options; options.placeholder = "RRGGBB"; options.maxLength = 6;
                if (TextField((std::string(id) + "Hex").c_str(), hexRow, edited, options)) {
                    for (char& ch : edited) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
                    hex = "#" + edited;
                }
                ImGui::EndPopup();
                }
                ImGui::PopStyleVar(2);
                ImGui::PopStyleColor(2);
            };
            colorEditor("##studioTextColor", "Text color", colorLeft, s.customColorHex);
            colorEditor("##studioGlowColor", "Glow color", colorRight, s.customGlowHex);
            auto validHex = [](const std::string& hex) {
                return hex.size() == 7 && hex.front() == '#' &&
                    std::all_of(hex.begin() + 1, hex.end(), [](unsigned char ch) { return std::isxdigit(ch) != 0; });
            };
            const bool validColors = validHex(s.customColorHex) && validHex(s.customGlowHex);
            if (stacked) actions.Min.y = editorCard.Max.y + m.xl;

            ImRect previewCard = TakeTop(actions, 148.0f * scale); Surface(previewCard);
            ImRect preview = Inset(previewCard, m.xl, m.lg);
            label(preview, "Preview");
            ImRect stage = preview; draw::Rect(dl, stage, c.canvasDeep, m.radiusMd);
            const std::string previewText = s.customText.empty() ? "Your title" : s.customText;
            const auto previewRole = draw::TextSize(type::Role::PageTitle, previewText.c_str()).x > stage.GetWidth() - m.xl ? type::Role::BodyStrong : type::Role::PageTitle;
            const auto size = draw::TextSize(previewRole, previewText.c_str());
            dl->PushClipRect(stage.Min + ImVec2(m.md, 0), stage.Max - ImVec2(m.md, 0), true);
            DrawGlowText(dl, previewRole, stage.GetCenter() - size * 0.5f, previewText.c_str(),
                         theme::Hex(HexRgb(s.customColorHex, 0xFFFFFF)), theme::Hex(HexRgb(s.customGlowHex, 0)), 1.0f);
            dl->PopClipRect();

            SkipTop(actions, m.lg);
            ImRect spawnCard = TakeTop(actions, 132.0f * scale); Surface(spawnCard);
            ImRect spawnBody = Inset(spawnCard, m.xl, m.lg);
            draw::Text(dl, type::Role::CardTitle, spawnBody.Min, c.textPrimary, "Add to your inventory");
            SkipTop(spawnBody, type::LineHeight(type::Role::CardTitle) + m.sm);
            draw::TextWrapped(dl, type::Role::Secondary, spawnBody.Min, spawnBody.GetWidth(), c.textSecondary,
                              "Close Rocket League, spawn your title, then launch through RocketSwap.");
            ButtonOptions spawn; spawn.variant = ButtonVariant::Primary;
            spawn.disabled = spawnTask_.valid() || s.customText.empty() || !validColors;
            ImRect spawnButton(spawnBody.Min.x, spawnBody.Max.y - ButtonHeight(ButtonSize::Medium), spawnBody.Max.x, spawnBody.Max.y);
            if (Button("##spawnCustomTitle", spawnButton, spawnTask_.valid() ? "Spawning..." : "Spawn custom title", spawn)) {
                auto* service = context.services.titles;
                const auto text = s.customText, color = s.customColorHex, glow = s.customGlowHex;
                spawnToast_ = PushProgressToast("Spawning custom title", "Adding your title to local inventory.");
                spawnTask_ = std::async(std::launch::async, [service, text, color, glow] {
                    try { return service->SpawnCustomTitle(text, color, glow); }
                    catch (...) { return std::string("Custom title delivery failed. Check your inventory before retrying."); }
                });
            }

            SkipTop(actions, m.lg);
            ImRect swapCard = TakeTop(actions, 172.0f * scale); Surface(swapCard);
            ImRect swapBody = Inset(swapCard, m.xl, m.lg);
            draw::Text(dl, type::Role::CardTitle, swapBody.Min, c.textPrimary, "Replace an existing title");
            SkipTop(swapBody, type::LineHeight(type::Role::CardTitle) + m.lg);
            label(swapBody, "Source title");
            std::vector<std::string> sourceLabels, sourceIds;
            int selectedSource = -1;
            for (const auto& title : titles) if (!title.custom) {
                if (title.id == s.targetTitleId) selectedSource = static_cast<int>(sourceIds.size());
                sourceIds.push_back(title.id); sourceLabels.push_back(title.text);
            }
            DropdownOptions source; source.placeholder = "Choose a title to replace"; source.searchable = true;
            if (Dropdown("##customSourceTitle", TakeTop(swapBody, DropdownHeight()), sourceLabels, selectedSource, source))
                s.targetTitleId = sourceIds[selectedSource];
            ButtonOptions swap; swap.variant = ButtonVariant::Primary; swap.primaryColor = theme::Hex(0x247A68);
            swap.disabled = spawnTask_.valid() || !findTitle(s.targetTitleId) || s.customText.empty() || !validColors;
            ImRect swapButton(swapBody.Min.x, swapBody.Max.y - ButtonHeight(ButtonSize::Medium), swapBody.Max.x, swapBody.Max.y);
            if (Button("##applyInlineCustomTitle", swapButton, "Swap custom title", swap)) {
                const auto* sourceTitle = findTitle(s.targetTitleId); const auto* custom = findTitle("custom-1");
                if (sourceTitle && custom && context.services.titles->PrepareSwap(*sourceTitle, *custom,
                        s.customText, s.customColorHex, s.customGlowHex))
                    PushToast(ToastTone::Success, "Custom title ready", "Your local custom title was added to Equipped Items.");
                else PushToast(ToastTone::Error, "Custom title failed", context.services.titles->LastError());
            }
            ReserveTo(std::max(editorCard.Max.y, swapCard.Max.y) + m.xl);
        }
        EndScrollArea();
        return;
    }

    const char* description = !original ? "Select a title, then choose Swap or Spawn."
                              : !s.choosingVisual ? "Spawn this title or choose a title to replace it."
                              : !replacement ? "Choose the title that should appear instead."
                                             : "Review your title swap and apply it.";
    SectionHeading(TakeTop(area, SectionHeadingHeight("Title catalogue", description, width) + m.md),
                   "Title catalogue", description);

    if (original) {
        ImRect bar = TakeTop(area, std::round(54.0f * scale));
        Surface(bar);
        ImRect row = Inset(bar, m.xl, m.md);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        std::string summary = TitleText(*original, s);
        if (replacement) summary += "  \xE2\x86\x92  " + TitleText(*replacement, s);
        auto actionBox = [&](float width) {
            ImRect box = TakeRight(row, std::round(width * scale));
            row.Max.x -= m.sm;
            return CenterIn(box, ImVec2(box.GetWidth(), ButtonHeight(ButtonSize::Small)));
        };
        ButtonOptions back; back.variant = ButtonVariant::Secondary; back.size = ButtonSize::Small;
        if (Button("##titleStepBack", actionBox(72), "Back", back)) {
            if (replacement) s.selectedTitleId.clear();
            else if (s.choosingVisual) s.choosingVisual = false;
            else s.targetTitleId.clear();
            s.search.clear();
        }
        if (!s.choosingVisual) {
            ButtonOptions spawn; spawn.variant = ButtonVariant::Primary; spawn.size = ButtonSize::Small;
            spawn.disabled = spawnTask_.valid() || original->custom;
            if (Button("##spawnCatalogueTitle", actionBox(108),
                       spawnTask_.valid() ? "Spawning..." : "Spawn title", spawn)) {
                auto* service = context.services.titles;
                const std::string id = original->id;
                spawnToast_ = PushProgressToast("Spawning title", "Adding the title to your local inventory.");
                spawnTask_ = std::async(std::launch::async, [service, id] {
                    try { return service->SpawnTitle(id); }
                    catch (...) { return std::string("Title delivery failed. Check your inventory before retrying."); }
                });
            }
            ButtonOptions swap; swap.variant = ButtonVariant::Primary; swap.size = ButtonSize::Small;
            swap.primaryColor = theme::Hex(0x247A68);
            if (Button("##chooseTitleSwap", actionBox(104), "Swap title", swap)) {
                s.choosingVisual = true;
                s.selectedTitleId.clear();
                s.search.clear(); s.sourceFilter = 0; s.ownedOnly = false;
            }
        } else if (replacement) {
            ButtonOptions apply; apply.variant = ButtonVariant::Primary; apply.size = ButtonSize::Small;
            apply.primaryColor = theme::Hex(0x247A68);
            if (Button("##titleStepApply", actionBox(108), "Apply swap", apply)) {
                const std::string visualText = TitleText(*replacement, s);
                if (context.services.titles->PrepareSwap(*original, *replacement, visualText,
                        replacement->colorId, replacement->glowColorId)) {
                    PushToast(ToastTone::Success, "Title added", "The replacement is in Equip Items.");
                    s.targetTitleId.clear(); s.selectedTitleId.clear();
                    s.choosingVisual = false; s.search.clear();
                } else PushToast(ToastTone::Error, "Title failed", context.services.titles->LastError().c_str());
            }
        }
        draw::TextIn(dl, type::Role::BodyStrong, row, c.textPrimary, summary.c_str(), draw::Align::Left);
        SkipTop(area, m.lg);
    }
    if (!replacement) { area.Max.y = content.Max.y - m.pagePadY; DrawList(area, context); }
    DrawCustomTitleModal(context);
}

}  // namespace rs::ui
