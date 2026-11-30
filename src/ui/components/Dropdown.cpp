#include "ui/components/Dropdown.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <unordered_map>

#include "ui/core/Anim.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/components/SearchField.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

std::unordered_map<ImGuiID, std::string> g_searchText;

bool ContainsInsensitive(const std::string& label, const std::string& query) {
    return std::search(label.begin(), label.end(), query.begin(), query.end(),
        [](unsigned char left, unsigned char right) {
            return std::tolower(left) == std::tolower(right);
        }) != label.end();
}

float RowHeight() {
    return std::round(32.0f * theme::Active().scale());
}

void PaintSwatch(ImDrawList* dl, const ImRect& box, unsigned int rgb) {
    const float radius = box.GetWidth() * 0.5f;
    dl->AddCircleFilled(box.GetCenter(), radius, theme::Hex(rgb), 20);
    dl->AddCircle(box.GetCenter(), radius, theme::WithAlpha(theme::Hex(0xFFFFFF), 0.16f), 20,
                  theme::M().borderWidth);
}

void PaintFlag(ImDrawList* dl, const ImRect& box, DropdownFlag flag) {
    if (flag == DropdownFlag::None) return;
    const ImU32 white = theme::Hex(0xFFFFFF);
    const ImU32 red = theme::Hex(flag == DropdownFlag::Spain ? 0xAA151B : 0xCF142B);
    if (flag == DropdownFlag::England) {
        draw::Rect(dl, box, white, 1.5f);
        const float vertical = std::max(2.0f, std::round(box.GetWidth() * 0.19f));
        const float horizontal = std::max(2.0f, std::round(box.GetHeight() * 0.27f));
        draw::Rect(dl, ImRect(box.GetCenter().x - vertical * 0.5f, box.Min.y,
                              box.GetCenter().x + vertical * 0.5f, box.Max.y), red);
        draw::Rect(dl, ImRect(box.Min.x, box.GetCenter().y - horizontal * 0.5f,
                              box.Max.x, box.GetCenter().y + horizontal * 0.5f), red);
    } else if (flag == DropdownFlag::Spain) {
        draw::Rect(dl, box, red, 1.5f);
        draw::Rect(dl, ImRect(box.Min.x, box.Min.y + box.GetHeight() * 0.25f,
                              box.Max.x, box.Max.y - box.GetHeight() * 0.25f),
                   theme::Hex(0xF1BF00));
    } else if (flag == DropdownFlag::Germany) {
        const float third = box.GetHeight() / 3.0f;
        draw::Rect(dl, ImRect(box.Min.x, box.Min.y, box.Max.x, box.Min.y + third), theme::Hex(0x171717), 1.5f, ImDrawFlags_RoundCornersTop);
        draw::Rect(dl, ImRect(box.Min.x, box.Min.y + third, box.Max.x, box.Max.y - third), theme::Hex(0xD32630));
        draw::Rect(dl, ImRect(box.Min.x, box.Max.y - third, box.Max.x, box.Max.y), theme::Hex(0xF2C541), 1.5f, ImDrawFlags_RoundCornersBottom);
    } else {
        const float third = box.GetWidth() / 3.0f;
        draw::Rect(dl, ImRect(box.Min.x, box.Min.y, box.Min.x + third, box.Max.y),
                   theme::Hex(0x0055A4), 1.5f, ImDrawFlags_RoundCornersLeft);
        draw::Rect(dl, ImRect(box.Min.x + third, box.Min.y, box.Max.x - third, box.Max.y), white);
        draw::Rect(dl, ImRect(box.Max.x - third, box.Min.y, box.Max.x, box.Max.y),
                   theme::Hex(0xEF4135), 1.5f, ImDrawFlags_RoundCornersRight);
    }
    draw::RectOutline(dl, box, theme::WithAlpha(theme::Hex(0xFFFFFF), 0.24f), 1.5f);
}

}  // namespace

float DropdownHeight() {
    return theme::M().controlMd;
}

bool Dropdown(const char* id, const ImRect& bounds, const std::vector<std::string>& items,
              int& selected, const DropdownOptions& options) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    const ImRect box = Snap(bounds);
    const float rounding = m.radiusSm;

    ImGui::PushID(id);
    const ImGuiID popupId = ImGui::GetID("##menu");
    const bool open = ImGui::IsPopupOpen(popupId, ImGuiPopupFlags_None);

    const Interaction state = Interactive("##trigger", box, options.disabled);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float openT = anim::Value(state.id, 8, open ? 1.0f : 0.0f,
                                    theme::Active().motion().layer);

    const ImU32 fill = options.disabled
                           ? c.surface
                           : theme::Mix(c.surfaceInset, c.surfaceRaised,
                                        std::max(state.hover * 0.45f, openT * 0.65f));
    const ImU32 border = options.disabled
                             ? c.borderSubtle
                             : theme::Mix(theme::Mix(c.border, c.borderStrong, state.hover),
                                          c.accentBorder, openT * 0.65f);

    draw::Rect(dl, box, fill, rounding);
    draw::RectOutline(dl, box, border, rounding);
    draw::FocusRing(dl, box, rounding, state.focus);

    ImRect content = Inset(box, m.lg - 1.0f, 0.0f);

    // Trailing chevron rotates by swapping glyphs; a true rotation at this
    // size just blurs the strokes.
    const ImRect chevron = RightCenter(content, ImVec2(m.iconMd, m.iconMd));
    icons::DrawCentered(dl, openT > 0.5f ? icons::Icon::ChevronUp : icons::Icon::ChevronDown,
                        chevron.GetCenter(), m.iconMd,
                        options.disabled ? c.textDisabled : c.textTertiary);
    content.Max.x = chevron.Min.x - m.sm;

    if (options.leadingIcon != icons::Icon::None) {
        icons::DrawCentered(dl, options.leadingIcon,
                            ImVec2(content.Min.x + m.iconMd * 0.5f, box.GetCenter().y), m.iconMd,
                            c.textTertiary);
        content.Min.x += m.iconMd + m.md;
    }

    const bool hasSelection = selected >= 0 && selected < static_cast<int>(items.size());
    if (hasSelection && options.swatches != nullptr &&
        selected < static_cast<int>(options.swatches->size())) {
        const float dot = std::round(12.0f * scale);
        PaintSwatch(dl, LeftCenter(content, ImVec2(dot, dot)), (*options.swatches)[selected]);
        content.Min.x += dot + m.md;
    }
    if (hasSelection && options.flags != nullptr &&
        selected < static_cast<int>(options.flags->size())) {
        const ImVec2 flagSize(std::round(18.0f * scale), std::round(12.0f * scale));
        PaintFlag(dl, LeftCenter(content, flagSize), (*options.flags)[selected]);
        content.Min.x += flagSize.x + m.md;
    }

    draw::TextIn(dl, type::Role::Body, content,
                 options.disabled ? c.textDisabled
                                  : (hasSelection ? c.textPrimary : c.textTertiary),
                 hasSelection ? items[selected].c_str() : options.placeholder, draw::Align::Left);

    if (state.pressed && !options.disabled && !items.empty()) {
        if (options.searchable) g_searchText[popupId].clear();
        ImGui::OpenPopup(popupId);
    }

    // --- menu -------------------------------------------------------------
    bool changed = false;

    const float padding = m.xs + 1.0f;
    std::string& searchText = g_searchText[popupId];
    std::vector<int> visible;
    visible.reserve(items.size());
    for (int i = 0; i < static_cast<int>(items.size()); ++i)
        if (!options.searchable || searchText.empty() || ContainsInsensitive(items[i], searchText))
            visible.push_back(i);
    const float searchHeight = options.searchable ? SearchFieldHeight() + m.sm : 0.0f;
    const float requestedCap = options.maxMenuHeight > 0.0f ? options.maxMenuHeight
                                                            : std::round(300.0f * scale);
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float viewportTop = viewport->WorkPos.y + m.sm;
    const float viewportBottom = viewport->WorkPos.y + viewport->WorkSize.y - m.sm;
    const float availableBelow = std::max(0.0f, viewportBottom - (box.Max.y + m.xs));
    const float availableAbove = std::max(0.0f, (box.Min.y - m.xs) - viewportTop);
    const bool openAbove = availableBelow < requestedCap && availableAbove > availableBelow;
    const float available = openAbove ? availableAbove : availableBelow;
    const float cap = std::max(RowHeight() + searchHeight + padding * 2.0f,
                               std::min(requestedCap, available));
    const float contentHeight = RowHeight() * static_cast<float>(std::max<std::size_t>(1, visible.size())) +
                                searchHeight + padding * 2.0f;
    const float menuHeight = std::min(contentHeight, cap);
    const bool scrolls = contentHeight > cap + 0.5f;

    ImGui::SetNextWindowSize(ImVec2(box.GetWidth(), menuHeight));
    ImGui::SetNextWindowPos(ImVec2(box.Min.x,
                                  openAbove ? box.Min.y - menuHeight - m.xs
                                            : box.Max.y + m.xs));

    // Popups use PopupBg, not WindowBg. Suppress the built-in square
    // background so only our rounded surface is visible at the corners.
    ImGui::PushStyleColor(ImGuiCol_PopupBg, 0);
    ImGui::PushStyleColor(ImGuiCol_Border, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, m.radiusMd);

    if (ImGui::BeginPopup("##menu", ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                                        ImGuiWindowFlags_NoScrollWithMouse |
                                        ImGuiWindowFlags_NoSavedSettings)) {
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        ImDrawList* menuDl = window->DrawList;
        const ImRect menuRect(window->Pos, ImVec2(window->Pos.x + window->Size.x,
                                                  window->Pos.y + window->Size.y));

        // The shadow must escape the popup's own clip rectangle.
        menuDl->PushClipRectFullScreen();
        draw::Shadow(menuDl, menuRect, m.radiusMd, 14.0f * scale, 0.72f, ImVec2(0.0f, 5.0f));
        draw::Rect(menuDl, menuRect, c.surfaceRaised, m.radiusMd);
        draw::RectOutline(menuDl, menuRect, c.borderSubtle, m.radiusMd);
        menuDl->PopClipRect();

        ImRect inner = Inset(menuRect, padding);
        bool resetListScroll = state.pressed;
        if (options.searchable) {
            const ImRect searchBox(inner.Min.x, inner.Min.y, inner.Max.x,
                                   inner.Min.y + SearchFieldHeight());
            SearchFieldOptions searchOptions;
            searchOptions.placeholder = "Search";
            resetListScroll = SearchField("##dropdownSearch", searchBox, searchText, searchOptions) ||
                              resetListScroll;
            inner.Min.y = searchBox.Max.y + m.sm;
            if (resetListScroll) {
                visible.clear();
                for (int i = 0; i < static_cast<int>(items.size()); ++i)
                    if (searchText.empty() || ContainsInsensitive(items[i], searchText))
                        visible.push_back(i);
            }
        }
        ImGui::SetCursorScreenPos(inner.Min);

        const auto drawRow = [&](int index, const ImRect& row) {
            // Use the scroll child's draw list when present, so scrolled rows
            // cannot paint across the rounded menu boundary.
            ImDrawList* menuDl = ImGui::GetWindowDrawList();
            // Rows are positioned by explicit rectangle rather than by the
            // layout cursor, so the popup's content extent is reserved once,
            // below, instead of item by item.
            ImGui::PushID(index);
            const Interaction item = Interactive("##row", row);
            ImGui::PopID();

            const bool isSelected = index == selected;
            const ImU32 rowFill =
                isSelected ? c.accentSubtle
                           : theme::WithAlpha(c.surfaceHover, item.hover);
            draw::Rect(menuDl, row, rowFill, m.radiusXs + 1.0f);

            ImRect rowContent = Inset(row, m.md, 0.0f);
            const ImRect check = RightCenter(rowContent, ImVec2(m.iconSm, m.iconSm));
            if (isSelected) {
                icons::DrawCentered(menuDl, icons::Icon::Check, check.GetCenter(), m.iconSm,
                                    c.accent);
            }
            rowContent.Max.x = check.Min.x - m.sm;

            if (options.swatches != nullptr &&
                index < static_cast<int>(options.swatches->size())) {
                const float dot = std::round(12.0f * scale);
                PaintSwatch(menuDl, LeftCenter(rowContent, ImVec2(dot, dot)),
                            (*options.swatches)[index]);
                rowContent.Min.x += dot + m.md;
            }
            if (options.flags != nullptr && index < static_cast<int>(options.flags->size())) {
                const ImVec2 flagSize(std::round(18.0f * scale), std::round(12.0f * scale));
                PaintFlag(menuDl, LeftCenter(rowContent, flagSize), (*options.flags)[index]);
                rowContent.Min.x += flagSize.x + m.md;
            }

            draw::TextIn(menuDl, type::Role::Body, rowContent,
                         isSelected ? c.textPrimary
                                    : theme::Mix(c.textSecondary, c.textPrimary, item.hover),
                         items[index].c_str(), draw::Align::Left);

            if (item.pressed) {
                selected = index;
                changed = true;
                ImGui::CloseCurrentPopup();
            }
        };

        if (scrolls) {
            if (BeginScrollArea("##menuScroll", inner.GetSize())) {
                if (resetListScroll) ImGui::SetScrollY(0.0f);
                const ImVec2 origin = ImGui::GetCursorScreenPos();
                for (int i = 0; i < static_cast<int>(visible.size()); ++i) {
                    const ImRect row(origin.x, origin.y + RowHeight() * i,
                                     origin.x + inner.GetWidth() - 6.0f * scale,
                                     origin.y + RowHeight() * (i + 1));
                    drawRow(visible[i], Snap(Inset(row, 0.0f, 1.0f)));
                }
                ReserveSpace(ImVec2(inner.GetWidth(), RowHeight() * visible.size()));
            }
            EndScrollArea();
        } else {
            // Reserve the full content extent first: ImGui requires an item to
            // back any cursor movement that reaches the window edges.
            ImGui::Dummy(inner.GetSize());
            for (int i = 0; i < static_cast<int>(visible.size()); ++i) {
                const ImRect row(inner.Min.x, inner.Min.y + RowHeight() * i, inner.Max.x,
                                 inner.Min.y + RowHeight() * (i + 1));
                drawRow(visible[i], Snap(Inset(row, 0.0f, 1.0f)));
            }
        }
        if (visible.empty())
            draw::TextIn(menuDl, type::Role::Secondary,
                         ImRect(inner.Min.x + m.md, inner.Min.y, inner.Max.x,
                                inner.Min.y + RowHeight()), c.textSecondary,
                         "No matching decals", draw::Align::Left);
        ImGui::EndPopup();
    }

    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
    ImGui::PopID();
    return changed;
}

}  // namespace rs::ui
