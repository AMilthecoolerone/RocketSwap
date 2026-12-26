#include "ui/pages/EquipItemsPage.h"
#include "app/Localization.h"
#include "ui/ConsoleLog.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "ui/components/Button.h"
#include "ui/components/Dropdown.h"
#include "ui/components/EmptyState.h"
#include "ui/components/IconButton.h"
#include "ui/components/ItemCard.h"
#include "ui/components/Modal.h"
#include "ui/components/PageHeader.h"
#include "ui/components/Pagination.h"
#include "ui/components/Panel.h"
#include "ui/components/SearchField.h"
#include "ui/components/SegmentedControl.h"
#include "ui/components/StatusBadge.h"
#include "ui/components/Tabs.h"
#include "ui/components/Toast.h"
#include "ui/components/Tooltip.h"
#include "ui/components/TitleSwapList.h"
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

ImU32 HexColor(const std::string& value, ImU32 fallback) {
    if (value.size() != 7 || value[0] != '#') return fallback;
    unsigned int rgb = 0;
    return sscanf_s(value.c_str() + 1, "%x", &rgb) == 1 ? theme::Hex(rgb) : fallback;
}

void TitlePreview(ImDrawList* dl, const ImRect& box,
                  const backend::PreparedTitleSwap& swap) {
    const auto& c = theme::C(); const auto& m = theme::M();
    draw::Rect(dl, box, c.surfaceInset, m.radiusMd);
    draw::RectOutline(dl, box, theme::WithAlpha(HexColor(swap.visualColor, c.accent), 0.42f), m.radiusMd);
    const ImU32 glow = HexColor(swap.visualGlow, c.accent);
    const ImU32 color = HexColor(swap.visualColor, c.textPrimary);
    const ImVec2 size = draw::TextSize(type::Role::BodyStrong, swap.visualText.c_str());
    const ImVec2 pos(std::round(box.GetCenter().x - size.x * 0.5f),
                     std::round(box.GetCenter().y - size.y * 0.5f));
    static constexpr ImVec2 offsets[] = {{-2,0},{2,0},{0,-2},{0,2},{-1,-1},{1,1}};
    for (const ImVec2& offset : offsets)
        draw::Text(dl, type::Role::BodyStrong, ImVec2(pos.x + offset.x, pos.y + offset.y),
                   theme::WithAlpha(glow, 0.28f), swap.visualText.c_str());
    draw::Text(dl, type::Role::BodyStrong, pos, color, swap.visualText.c_str());
}

icons::Icon SlotIcon(backend::ItemCategory category) {
    switch (category) {
        case backend::ItemCategory::Body: return icons::Icon::Cube;
        case backend::ItemCategory::Wheels: return icons::Icon::Refresh;
        case backend::ItemCategory::Boost: return icons::Icon::Bolt;
        case backend::ItemCategory::Decal: return icons::Icon::Palette;
        case backend::ItemCategory::Topper: return icons::Icon::Star;
        case backend::ItemCategory::Antenna: return icons::Icon::Sparkle;
        case backend::ItemCategory::Trail: return icons::Icon::ArrowRight;
        case backend::ItemCategory::Explosion: return icons::Icon::Sparkle;
        case backend::ItemCategory::Banner: return icons::Icon::Window;
        default: return icons::Icon::Cube;
    }
}

// One loadout slot. Empty slots read as a deliberate placeholder rather than
// as a broken card.
bool SlotCard(const char* id, const ImRect& bounds, PageContext& context,
              const backend::EquippedSlot& slot, bool focused) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();

    const Interaction state = Interactive(id, Snap(bounds));
    if (!state.visible) {
        return false;
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float rounding = m.radiusLg;
    const float on = anim::Value(state.id, 19, focused ? 1.0f : 0.0f,
                                 theme::Active().motion().selection);

    draw::Rect(dl, state.bounds,
               theme::Mix(theme::Mix(c.surface, c.surfaceHover, state.hover), c.accentSubtle,
                          on * 0.9f),
               rounding);
    draw::RectOutline(dl, state.bounds,
                      theme::Mix(theme::Mix(c.border, c.borderStrong, state.hover), c.accent, on),
                      rounding, on > 0.5f ? std::max(1.0f, m.borderWidth * 1.6f) : m.borderWidth);
    draw::FocusRing(dl, state.bounds, rounding, state.focus);

    ImRect inner = Inset(state.bounds, m.lg + 2.0f, m.lg);

    const ImRect label = TakeTop(inner, type::LineHeight(type::Role::Overline));
    draw::TextIn(dl, type::Role::Overline, label, c.textTertiary,
                 backend::CategoryLabel(slot.category), draw::Align::Left);
    SkipTop(inner, m.lg);

    const float art = std::round(52.0f * scale);
    const ImRect artBox = LeftCenter(inner, ImVec2(art, art));

    const backend::Item* item =
        slot.itemId.empty() ? nullptr : context.services.items->Find(slot.itemId);
    const backend::Paint* paint =
        slot.paintId.empty() ? nullptr : context.services.items->FindPaint(slot.paintId);

    const platform::Texture texture =
        item != nullptr ? context.Image(item->iconPath) : platform::Texture{};
    if (texture.valid()) {
        // Edge-to-edge rounded art: the source icon is an opaque dark square, so
        // inset inside a well it reads as a black hole.
        draw::ImageCover(dl, texture.id, texture.size, artBox, m.radiusSm, IM_COL32_WHITE);
        draw::RectOutline(dl, artBox, c.borderSubtle, m.radiusSm);
    } else {
        draw::Rect(dl, artBox, c.surfaceInset, m.radiusSm);
        draw::RectOutline(dl, artBox, c.borderSubtle, m.radiusSm);
        icons::DrawCentered(dl, item != nullptr ? SlotIcon(slot.category) : icons::Icon::Plus,
                            artBox.GetCenter(), art * 0.34f,
                            item != nullptr ? c.textDisabled
                                            : theme::Mix(c.textDisabled, c.accent, state.hover));
    }

    ImRect text = inner;
    text.Min.x = artBox.Max.x + m.lg;

    const float nameHeight = type::LineHeight(type::Role::CardTitle);
    const float subHeight = type::LineHeight(type::Role::Caption);
    float y = std::round(artBox.GetCenter().y - (nameHeight + subHeight) * 0.5f);

    draw::TextIn(dl, type::Role::CardTitle, ImRect(text.Min.x, y, text.Max.x, y + nameHeight),
                 item != nullptr ? c.textPrimary : c.textTertiary,
                 item != nullptr ? item->name.c_str() : "Nothing equipped", draw::Align::Left,
                 false);
    y += nameHeight;

    ImRect subBox(text.Min.x, y, text.Max.x, y + subHeight);
    if (paint != nullptr && !paint->none) {
        const float dot = std::round(7.0f * scale);
        dl->AddCircleFilled(ImVec2(subBox.Min.x + dot * 0.5f, subBox.GetCenter().y), dot * 0.5f,
                            theme::Hex(paint->rgb), 14);
        subBox.Min.x += dot + m.sm;
        draw::TextIn(dl, type::Role::Caption, subBox, c.textSecondary, paint->name.c_str(),
                     draw::Align::Left);
    } else if (item != nullptr) {
        draw::TextIn(dl, type::Role::Caption, subBox, c.textTertiary, item->series.c_str(),
                     draw::Align::Left);
    }

    return state.pressed;
}

}  // namespace

void EquipItemsPage::StartRevert(backend::IItemSwapService* service,
                                 const backend::AppliedSwap* selected) {
    if (reverting_) return;
    reverting_ = true;
    revertingAll_ = selected == nullptr;
    restoringLabel_ = selected ? selected->targetName : "all active swaps";
    const bool all = revertingAll_;
    const backend::AppliedSwap swap = selected ? *selected : backend::AppliedSwap{};
    revertTask_ = std::async(std::launch::async, [service, all, swap]() {
        const bool ok = all ? service->RestoreAll() : service->Revert(swap);
        const std::string error = ok ? std::string{} : service->LastError();
        return std::make_pair(ok, error);
    });
}

void EquipItemsPage::DrawSlotGrid(const ImRect& bounds, PageContext& context,
                                  const backend::Loadout& loadout) {
    app::EquipState& s = context.state->equip;
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();

    ImGui::SetCursorScreenPos(bounds.Min);
    if (!BeginScrollArea("##slotScroll", bounds.GetSize())) {
        EndScrollArea();
        return;
    }
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float width = bounds.GetWidth() - m.xl;

    const GridSpec grid = ComputeGrid(width, std::round(300.0f * scale), m.lg, 1, 3);
    const float cellHeight = std::round(126.0f * scale);

    for (size_t i = 0; i < loadout.slots.size(); ++i) {
        const int column = static_cast<int>(i) % grid.columns;
        const int row = static_cast<int>(i) / grid.columns;
        const ImRect cell(origin.x + (grid.cellWidth + grid.gap) * column,
                          origin.y + (cellHeight + grid.gap) * row,
                          origin.x + (grid.cellWidth + grid.gap) * column + grid.cellWidth,
                          origin.y + (cellHeight + grid.gap) * row + cellHeight);

        char id[48];
        std::snprintf(id, sizeof(id), "##slot%zu", i);
        if (SlotCard(id, cell, context, loadout.slots[i],
                     s.focusedSlot == loadout.slots[i].category)) {
            s.focusedSlot = loadout.slots[i].category;
            s.search.clear();
        }
    }

    const int rows =
        (static_cast<int>(loadout.slots.size()) + grid.columns - 1) / grid.columns;
    ReserveSpace(ImVec2(width, (cellHeight + grid.gap) * rows + m.xl));
    EndScrollArea();
}

void EquipItemsPage::DrawSlotDetail(const ImRect& bounds, PageContext& context,
                                    const backend::Loadout& loadout) {
    app::EquipState& s = context.state->equip;
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    Surface(bounds);

    const backend::EquippedSlot* slot = nullptr;
    for (const backend::EquippedSlot& candidate : loadout.slots) {
        if (candidate.category == s.focusedSlot) {
            slot = &candidate;
            break;
        }
    }
    if (slot == nullptr) {
        return;
    }

    ImRect area = Inset(bounds, m.xxl, m.xxl);

    // --- heading -----------------------------------------------------------
    {
        const ImRect heading = TakeTop(area, type::LineHeight(type::Role::Overline));
        draw::TextIn(dl, type::Role::Overline, heading, c.textTertiary, "Slot", draw::Align::Left);
        SkipTop(area, m.xs);

        const ImRect title = TakeTop(area, type::LineHeight(type::Role::SectionTitle));
        draw::TextIn(dl, type::Role::SectionTitle, title, c.textPrimary,
                     backend::CategoryLabel(slot->category), draw::Align::Left, false);

        ButtonOptions clear;
        clear.variant = ButtonVariant::Ghost;
        clear.size = ButtonSize::Small;
        clear.disabled = slot->itemId.empty();
        const float width = ButtonWidth("Clear", clear);
        ImRect buttons = title;
        const ImRect clearBox = TakeRight(buttons, width); buttons.Max.x -= m.sm;
        if (Button("##clearSlot",
                   ImRect(clearBox.Min.x, title.Min.y - 2.0f * scale, clearBox.Max.x,
                          title.Min.y - 2.0f * scale + ButtonHeight(clear.size)),
                   "Clear", clear)) {
            context.services.loadouts->Clear(loadout.id, slot->category);
        }
        ButtonOptions add; add.variant = ButtonVariant::Primary; add.size = ButtonSize::Small;
        const backend::Item* selectedItem = slot->itemId.empty() ? nullptr : context.services.items->Find(slot->itemId);
        add.disabled = selectedItem == nullptr || context.services.game->Status().running;
        const float addWidth = ButtonWidth("Add to inventory", add);
        const ImRect addBox = TakeRight(buttons, addWidth);
        if (Button("##spawnLocalItem",
                   ImRect(addBox.Min.x, title.Min.y - 2.0f * scale, addBox.Max.x,
                          title.Min.y - 2.0f * scale + ButtonHeight(add.size)),
                   "Add to inventory", add)) {
            const backend::Paint* selectedPaint = slot->paintId.empty() ? nullptr : context.services.items->FindPaint(slot->paintId);
            if (context.services.loadouts->SpawnLocal(*selectedItem, selectedPaint))
                PushToast(ToastTone::Success, "Added to local inventory",
                          "The verified save was updated. A recovery copy was created automatically.");
            else
                PushToast(ToastTone::Error, "Local item failed",
                          context.services.loadouts->LastError().c_str());
        }
        SkipTop(area, m.xl);
    }

    // --- search ------------------------------------------------------------
    {
        const ImRect searchBox = TakeTop(area, SearchFieldHeight());
        SearchFieldOptions options;
        options.placeholder = "Search this slot";
        SearchField("##slotSearch", searchBox, s.search, options);
        SkipTop(area, m.lg);
    }

    // --- paints ------------------------------------------------------------
    const std::vector<backend::Paint>& paints = context.services.items->Paints();
    const bool paintable = !slot->itemId.empty() &&
                           context.services.items->Find(slot->itemId) != nullptr &&
                           context.services.items->Find(slot->itemId)->paintable;

    ImRect paintArea = TakeBottom(area, 0.0f);
    {
        const float swatch = std::round(26.0f * scale);
        const GridSpec grid = ComputeGrid(area.GetWidth(), swatch, m.sm, 4, 8);
        const int rows = (static_cast<int>(paints.size()) + grid.columns - 1) / grid.columns;
        const float blockHeight = type::LineHeight(type::Role::Overline) + m.md +
                                  (swatch + grid.gap) * rows;
        paintArea = TakeBottom(area, blockHeight);
        SkipTop(area, 0.0f);

        ImRect cursor = paintArea;
        const ImRect heading = TakeTop(cursor, type::LineHeight(type::Role::Overline));
        draw::TextIn(dl, type::Role::Overline, heading,
                     paintable ? c.textTertiary : c.textDisabled, "Paint", draw::Align::Left);
        SkipTop(cursor, m.md);

        for (size_t i = 0; i < paints.size(); ++i) {
            const backend::Paint& paint = paints[i];
            const int column = static_cast<int>(i) % grid.columns;
            const int row = static_cast<int>(i) / grid.columns;
            const ImRect box(cursor.Min.x + (grid.cellWidth + grid.gap) * column,
                             cursor.Min.y + (swatch + grid.gap) * row,
                             cursor.Min.x + (grid.cellWidth + grid.gap) * column + grid.cellWidth,
                             cursor.Min.y + (swatch + grid.gap) * row + swatch);

            char id[48];
            std::snprintf(id, sizeof(id), "##slotPaint%zu", i);
            const Interaction state = Interactive(id, Snap(box), !paintable);
            const bool selected = slot->paintId == paint.id ||
                                  (slot->paintId.empty() && paint.none);

            const ImRect inner = Inset(Snap(box), 3.0f);
            if (paint.none) {
                draw::Rect(dl, inner, c.surfaceInset, m.radiusXs + 1.0f);
                draw::RectOutline(dl, inner, c.borderStrong, m.radiusXs + 1.0f);
                icons::DrawCentered(dl, icons::Icon::Close, inner.GetCenter(), m.iconSm - 2.0f,
                                    c.textTertiary);
            } else {
                draw::Rect(dl, inner,
                           paintable ? theme::Hex(paint.rgb)
                                     : theme::WithAlpha(theme::Hex(paint.rgb), 0.35f),
                           m.radiusXs + 1.0f);
                draw::RectOutline(dl, inner, theme::WithAlpha(theme::Hex(0xFFFFFF), 0.12f),
                                  m.radiusXs + 1.0f);
            }
            if (paintable && (selected || state.hover > 0.01f)) {
                draw::RectOutline(dl, Snap(box),
                                  theme::WithAlpha(c.accent,
                                                   selected ? 1.0f : state.hover * 0.6f),
                                  m.radiusSm + 1.0f, std::max(1.0f, 1.6f * scale));
            }
            if (paintable) {
                Tooltip(state, paint.name.c_str());
            }
            if (state.pressed) {
                context.services.loadouts->Equip(loadout.id, slot->category, slot->itemId,
                                                 paint.none ? "" : paint.id);
            }
        }
        draw::HDivider(dl, paintArea.Min.x, paintArea.Max.x, paintArea.Min.y - m.lg,
                       c.borderSubtle);
        area.Max.y = paintArea.Min.y - m.xl;
    }

    // --- item list ---------------------------------------------------------
    {
        const std::vector<backend::Item>& items = context.services.items->All();
        const std::string needle = Lower(s.search);

        std::vector<int> matches;
        for (int i = 0; i < static_cast<int>(items.size()); ++i) {
            if (items[i].category != slot->category) {
                continue;
            }
            if (!needle.empty() && Lower(items[i].name).find(needle) == std::string::npos) {
                continue;
            }
            matches.push_back(i);
        }

        ImGui::SetCursorScreenPos(area.Min);
        if (BeginScrollArea("##slotItems", area.GetSize())) {
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            const float rowHeight = std::round(48.0f * scale);
            const float width = area.GetWidth() - m.lg;

            if (matches.empty()) {
                EmptyStateOptions empty;
                empty.icon = icons::Icon::Search;
                empty.title = "No items found";
                empty.compact = true;
                EmptyState("##slotEmpty",
                           ImRect(origin.x, origin.y, origin.x + width,
                                  origin.y + area.GetHeight()),
                           empty);
                ReserveSpace(ImVec2(width, area.GetHeight()));
            } else {
                for (size_t i = 0; i < matches.size(); ++i) {
                    const ImRect row(origin.x, origin.y + (rowHeight + 2.0f) * i,
                                     origin.x + width,
                                     origin.y + (rowHeight + 2.0f) * i + rowHeight);
                    if (!InView(row)) {
                        continue;
                    }
                    const backend::Item& item = items[matches[i]];
                    ItemCardData data;
                    data.name = item.name.c_str();
                    data.subtitle = backend::RarityLabel(item.rarity);
                    data.accentRgb = backend::RarityColor(item.rarity);
                    data.selected = slot->itemId == item.id;
                    data.fallbackIcon = SlotIcon(item.category);
                    const platform::Texture texture = context.Image(item.iconPath);
                    data.icon = texture.id;
                    data.iconSize = texture.size;

                    char id[48];
                    std::snprintf(id, sizeof(id), "##slotItem%zu", i);
                    if (ItemRow(id, row, data).clicked) {
                        context.services.loadouts->Equip(loadout.id, slot->category, item.id,
                                                         item.paintable ? slot->paintId : "");
                    }
                }
                ReserveSpace(ImVec2(width, (rowHeight + 2.0f) * matches.size()));
            }
        }
        EndScrollArea();
    }
}

void EquipItemsPage::DrawLocalInventory(const ImRect& bounds, PageContext& context) {
    app::EquipState& s = context.state->equip;
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImRect area = bounds;

    const backend::Item* selected = s.inventoryItemId.empty()
        ? nullptr : context.services.items->Find(s.inventoryItemId);
    const char* description = selected
        ? "Preview the item and its paint, then add it to your local inventory."
        : "Choose an item from the catalogue to create a separate local inventory copy.";
    PageHeader(TakeTop(area, PageHeaderHeight(description, area.GetWidth())),
               selected ? "Review and spawn" : "Choose an item", description);
    SkipTop(area, m.xl);

    const std::vector<backend::Paint>& paints = context.services.items->Paints();
    const backend::Paint* selectedPaint = context.services.items->FindSpawnPaint(s.inventoryPaintId);
    if (!selectedPaint) selectedPaint = context.services.items->FindSpawnPaint("none");
    if (selected && selectedPaint && !backend::SupportsSpawnPaint(*selected, *selectedPaint)) {
        s.inventoryPaintId = "none";
        selectedPaint = context.services.items->FindSpawnPaint("none");
    }

    if (selected) {
        // Match Item Swapping's review step: a compact command bar followed by
        // a raised visual workspace instead of a narrow list/detail rail.
        ImRect command = TakeTop(area, std::round(64.0f * scale));
        Surface(command);
        ImRect commandInner = Inset(command, m.xl, m.md);
        draw::TextIn(dl, type::Role::BodyStrong, commandInner, c.textPrimary,
                     selected->name.c_str(), draw::Align::Left);

        ButtonOptions spawn; spawn.variant = ButtonVariant::Primary;
        spawn.leadingIcon = icons::Icon::Plus;
        spawn.disabled = spawning_;
        const float spawnWidth = std::round(156.0f * scale);
        const ImRect spawnBox = TakeRight(commandInner, spawnWidth);
        commandInner.Max.x -= m.md;
        ButtonOptions change; change.variant = ButtonVariant::Secondary;
        const ImRect changeBox = TakeRight(commandInner, std::round(104.0f * scale));
        if (Button("##changeSpawnItem", changeBox, "Change", change)) {
            s.inventoryItemId.clear();
            s.inventoryPage = 0;
            return;
        }
        const char* spawnLabel = spawning_ ? "Spawning..." : "Spawn item";
        if (Button("##spawnInventoryItem", spawnBox, spawnLabel, spawn)) {
            const backend::Paint* paint = selected->paintable ? selectedPaint
                                                               : context.services.items->FindSpawnPaint("none");
            if (!paint) {
                PushToast(ToastTone::Error, "Spawn failed", "The selected paint is unavailable.");
            } else {
                const backend::Item itemCopy = *selected;
                const backend::Paint paintCopy = *paint;
                auto* loadouts = context.services.loadouts;
                spawning_ = true;
                spawningAll_ = false;
                PushToast(ToastTone::Info, "Spawning local item",
                          "Adding a separate item to the local inventory.");
                spawnTask_ = std::async(std::launch::async, [loadouts, itemCopy, paintCopy]() {
                    try {
                        if (!loadouts->SpawnLocal(itemCopy, &paintCopy))
                            return std::make_pair(false, loadouts->LastError());
                        return std::make_pair(true, std::string("Added ") + itemCopy.name +
                            " as a new local inventory item.");
                    } catch (const std::exception& error) {
                        return std::make_pair(false, std::string("Local item error: ") + error.what());
                    } catch (...) {
                        return std::make_pair(false, std::string("The local item helper stopped unexpectedly."));
                    }
                });
            }
        }
        SkipTop(area, m.xl);

        const ImVec2 reviewViewport = area.GetSize();
        ImGui::SetCursorScreenPos(area.Min);
        if (!BeginScrollArea("##spawnReviewScroll", reviewViewport)) {
            EndScrollArea();
            return;
        }
        dl = ImGui::GetWindowDrawList();
        const ImVec2 reviewOrigin = ImGui::GetCursorScreenPos();
        area = ImRect(reviewOrigin,
            ImVec2(reviewOrigin.x + reviewViewport.x - m.lg, reviewOrigin.y + 10000.0f));
        const float reviewHeight = std::round(420.0f * scale);
        ImRect review = TakeTop(area, reviewHeight);
        Surface(review, SurfaceLevel::Raised, m.radiusLg);
        ImRect inner = Inset(review, m.xl, m.xl);
        const float previewSize = std::min(inner.GetHeight(), std::round(300.0f * scale));
        ImRect preview(inner.Min, ImVec2(inner.Min.x + previewSize, inner.Min.y + previewSize));

        const bool painted = selected->paintable && selectedPaint && !selectedPaint->none;
        const ImU32 paintColor = painted ? theme::Hex(selectedPaint->rgb) : c.borderSubtle;
        draw::Rect(dl, preview, painted ? theme::WithAlpha(paintColor, 0.18f) : c.canvasDeep,
                   m.radiusLg);
        const platform::Texture previewTexture = context.Image(selected->iconPath);
        if (previewTexture.valid())
            draw::ImageCover(dl, previewTexture.id, previewTexture.size,
                             Inset(preview, m.sm), m.radiusMd);
        else icons::DrawCentered(dl, SlotIcon(selected->category), preview.GetCenter(),
                                 previewSize * 0.27f, c.textDisabled);
        draw::RectOutline(dl, preview, painted ? paintColor : c.border, m.radiusLg,
                          painted ? 2.0f : 1.0f);
        if (painted) {
            const float chip = std::round(16.0f * scale);
            dl->AddCircleFilled(ImVec2(preview.Max.x - m.xl, preview.Max.y - m.xl), chip,
                                paintColor, 24);
            dl->AddCircle(ImVec2(preview.Max.x - m.xl, preview.Max.y - m.xl), chip,
                          c.textPrimary, 24, 2.0f);
        }

        ImRect options(ImVec2(preview.Max.x + m.x3l, inner.Min.y), inner.Max);
        draw::Text(dl, type::Role::SectionTitle, options.Min, c.textPrimary,
                   selected->name.c_str());
        draw::Text(dl, type::Role::Caption,
                   ImVec2(options.Min.x, options.Min.y + type::LineHeight(type::Role::SectionTitle) + m.xs),
                   c.textTertiary, backend::CategoryLabel(selected->category));
        options.Min.y += type::LineHeight(type::Role::SectionTitle) +
                         type::LineHeight(type::Role::Caption) + m.xl;

        if (selected->paintable) {
            draw::Text(dl, type::Role::BodyStrong, options.Min, c.textPrimary, "Paint appearance");
            options.Min.y += type::LineHeight(type::Role::BodyStrong) + m.md;
            const int columns = options.GetWidth() >= 620.0f * scale ? 4 : 3;
            const float gap = m.sm;
            const float chipHeight = std::round(42.0f * scale);
            const float chipWidth = (options.GetWidth() - gap * (columns - 1)) / columns;
            for (size_t i = 0; i < paints.size(); ++i) {
                const int column = static_cast<int>(i) % columns;
                const int row = static_cast<int>(i) / columns;
                const backend::Paint& option = paints[i];
                ImRect chip(ImVec2(options.Min.x + column * (chipWidth + gap),
                                   options.Min.y + row * (chipHeight + gap)),
                            ImVec2(options.Min.x + column * (chipWidth + gap) + chipWidth,
                                   options.Min.y + row * (chipHeight + gap) + chipHeight));
                const Interaction hit = Interactive(("##spawnPaint" + std::to_string(i)).c_str(), chip);
                if (hit.pressed) {
                    s.inventoryPaintId = option.id;
                    selectedPaint = &option;
                }
                const bool isSelected = s.inventoryPaintId == option.id;
                draw::Rect(dl, chip, isSelected ? c.accentSubtle : hit.hovered ? c.surfaceHover : c.surfaceInset,
                           m.radiusMd);
                draw::RectOutline(dl, chip, isSelected ? c.accent : c.border, m.radiusMd,
                                  isSelected ? 2.0f : 1.0f);
                const ImVec2 dot(chip.Min.x + m.lg + std::round(8.0f * scale), chip.GetCenter().y);
                dl->AddCircleFilled(dot, std::round(7.0f * scale),
                                    theme::Hex(option.none ? 0x59616C : option.rgb), 20);
                draw::TextIn(dl, type::Role::Caption,
                             ImRect(ImVec2(dot.x + m.xl, chip.Min.y), chip.Max),
                             isSelected ? c.textPrimary : c.textSecondary,
                             option.name.c_str(), draw::Align::Left);
            }
        } else {
            s.inventoryPaintId = "none";
            draw::Text(dl, type::Role::Secondary, options.Min, c.textDisabled,
                       "This item does not support painted variants.");
        }
        if (selected->paintable) {
            const auto& spawnPaints = context.services.items->SpawnPaints();
            if (spawnPaints.size() > paints.size()) {
                SkipTop(area, m.lg);
                const int columns = area.GetWidth() >= 920.0f * scale ? 5 : 4;
                const int count = static_cast<int>(spawnPaints.size() - paints.size());
                const int rows = (count + columns - 1) / columns;
                const float chipH = std::round(42.0f * scale);
                const float gap = m.sm;
                const float headingH = type::LineHeight(type::Role::BodyStrong);
                const float captionH = type::LineHeight(type::Role::Caption);
                const float panelH = m.xl * 2.0f + headingH + captionH + m.lg +
                    rows * chipH + std::max(0, rows - 1) * gap;
                ImRect betaPanel = TakeTop(area, panelH);
                Surface(betaPanel, SurfaceLevel::Raised, m.radiusLg);
                ImRect betaArea = Inset(betaPanel, m.xl, m.xl);
                draw::Text(dl, type::Role::BodyStrong, betaArea.Min, c.textPrimary,
                           "Testing paints");
                betaArea.Min.y += headingH;
                draw::Text(dl, type::Role::Caption, betaArea.Min, c.textTertiary,
                           "These metallic paints are available only for supported items.");
                betaArea.Min.y += captionH + m.lg;
                const float chipW = (betaArea.GetWidth() - gap * (columns - 1)) / columns;
                for (int index = 0; index < count; ++index) {
                    const auto& option = spawnPaints[paints.size() + index];
                    const bool supported = backend::SupportsSpawnPaint(*selected, option);
                    const int col = index % columns, row = index / columns;
                    const ImRect chip(
                        ImVec2(betaArea.Min.x + col * (chipW + gap),
                               betaArea.Min.y + row * (chipH + gap)),
                        ImVec2(betaArea.Min.x + col * (chipW + gap) + chipW,
                               betaArea.Min.y + row * (chipH + gap) + chipH));
                    const Interaction hit = Interactive(
                        ("##spawnTestingPaint" + std::to_string(index)).c_str(), chip, !supported);
                    if (supported && hit.pressed) {
                        s.inventoryPaintId = option.id;
                        selectedPaint = &option;
                    }
                    const bool isSelected = s.inventoryPaintId == option.id;
                    draw::Rect(dl, chip, isSelected ? c.accentSubtle :
                               supported && hit.hovered ? c.surfaceHover : c.surfaceInset, m.radiusMd);
                    draw::RectOutline(dl, chip, isSelected ? c.accent : c.border, m.radiusMd,
                                      isSelected ? 2.0f : 1.0f);
                    const ImVec2 dot(chip.Min.x + m.lg + std::round(8.0f * scale), chip.GetCenter().y);
                    dl->AddCircleFilled(dot, std::round(7.0f * scale),
                                        supported ? theme::Hex(option.rgb) :
                                            theme::WithAlpha(theme::Hex(option.rgb), 0.35f), 20);
                    draw::TextIn(dl, type::Role::Caption,
                                 ImRect(ImVec2(dot.x + m.xl, chip.Min.y), chip.Max),
                                 supported ? c.textSecondary : c.textDisabled,
                                 option.name.c_str(), draw::Align::Left);
                }
            }
        }
        ReserveTo(area.Min.y + m.xl);
        EndScrollArea();
        return;
    }

    // Catalogue mode deliberately mirrors Item Swapping: responsive filters,
    // square artwork cards, pagination and the same rarity treatment.
    std::vector<std::string> categories{"All items"};
    for (int i = 0; i < static_cast<int>(backend::ItemCategory::COUNT_); ++i)
        categories.emplace_back(backend::CategoryLabel(static_cast<backend::ItemCategory>(i)));
    static const std::vector<std::string> rarityLabels = {
        "Any rarity", "Common", "Uncommon", "Rare", "Very Rare", "Import",
        "Exotic", "Black Market", "Limited"};
    s.inventoryCategory = std::clamp(s.inventoryCategory, 0, static_cast<int>(categories.size()) - 1);
    s.inventoryRarity = std::clamp(s.inventoryRarity, 0, static_cast<int>(rarityLabels.size()) - 1);

    ImRect toolbar = TakeTop(area, SearchFieldHeight());
    ImRect categoryBox = TakeRight(toolbar, std::round(205.0f * scale));
    toolbar.Max.x -= m.md;
    ImRect rarityBox = TakeRight(toolbar, std::round(150.0f * scale));
    toolbar.Max.x -= m.md;
    SearchFieldOptions searchOptions; searchOptions.placeholder = "Search items and series";
    SearchField("##inventorySearch", toolbar, s.inventorySearch, searchOptions);
    DropdownOptions rarityOptions;
    if (Dropdown("##inventoryRarity", rarityBox, rarityLabels, s.inventoryRarity, rarityOptions))
        s.inventoryPage = 0;
    DropdownOptions categoryOptions;
    if (Dropdown("##inventoryCategory", categoryBox, categories, s.inventoryCategory, categoryOptions))
        s.inventoryPage = 0;
    SkipTop(area, m.xl);

    const std::string needle = Lower(s.inventorySearch);
    std::vector<const backend::Item*> visible;
    for (const backend::Item& item : context.services.items->All()) {
        const bool categoryMatch = s.inventoryCategory == 0 ||
            static_cast<int>(item.category) == s.inventoryCategory - 1;
        const bool rarityMatch = s.inventoryRarity == 0 ||
            static_cast<int>(item.rarity) == s.inventoryRarity - 1;
        const bool searchMatch = needle.empty() || Lower(item.name).find(needle) != std::string::npos ||
            Lower(item.series).find(needle) != std::string::npos;
        if (item.productId > 0 && categoryMatch && rarityMatch && searchMatch)
            visible.push_back(&item);
    }
    std::stable_sort(visible.begin(), visible.end(), [](const auto* left, const auto* right) {
        if (left->category != right->category)
            return static_cast<int>(left->category) < static_cast<int>(right->category);
        return Lower(left->name) < Lower(right->name);
    });

    constexpr int pageSize = 48;
    const int total = static_cast<int>(visible.size());
    const int pageCount = std::max(1, (total + pageSize - 1) / pageSize);
    s.inventoryPage = std::clamp(s.inventoryPage, 0, pageCount - 1);
    ImRect footer = TakeBottom(area, PaginationHeight() + m.xl);
    ImGui::SetCursorScreenPos(area.Min);
    ScrollAreaOptions scrollOptions; scrollOptions.showScrolledDivider = true; scrollOptions.fadeEdges = true;
    if (BeginScrollArea("##inventoryItems", area.GetSize(), scrollOptions)) {
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float width = area.GetWidth() - m.xl;
        if (visible.empty()) {
            EmptyStateOptions empty; empty.icon = icons::Icon::Search;
            empty.title = "No items match those filters";
            empty.description = "Try another search, category, or rarity.";
            empty.actionLabel = "Clear filters";
            const ImRect box(origin, ImVec2(origin.x + width,
                origin.y + std::max(area.GetHeight() - m.x4l, 240.0f * scale)));
            if (EmptyState("##inventoryEmpty", box, empty)) {
                s.inventorySearch.clear(); s.inventoryCategory = 0; s.inventoryRarity = 0;
            }
            ReserveSpace(ImVec2(width, box.GetHeight()));
        } else {
            const GridSpec grid = ComputeGrid(width, std::round(148.0f * scale), m.lg, 2, 12);
            const float cellHeight = ItemCardHeight(grid.cellWidth);
            const int first = s.inventoryPage * pageSize;
            const int last = std::min(total, first + pageSize);
            const int count = last - first;
            const int rows = (count + grid.columns - 1) / grid.columns;
            for (int i = 0; i < count; ++i) {
                const int column = i % grid.columns;
                const int row = i / grid.columns;
                const ImRect cell(origin.x + (grid.cellWidth + grid.gap) * column,
                                  origin.y + (cellHeight + grid.gap) * row,
                                  origin.x + (grid.cellWidth + grid.gap) * column + grid.cellWidth,
                                  origin.y + (cellHeight + grid.gap) * row + cellHeight);
                if (!InView(cell)) continue;
                const backend::Item& item = *visible[first + i];
                const std::string subtitle = std::string(backend::CategoryLabel(item.category)) +
                                             "  |  " + backend::RarityLabel(item.rarity);
                ItemCardData data; data.name = item.name.c_str(); data.subtitle = subtitle.c_str();
                data.accentRgb = backend::RarityColor(item.rarity);
                data.fallbackIcon = SlotIcon(item.category);
                const platform::Texture texture = context.Image(item.iconPath);
                data.icon = texture.id; data.iconSize = texture.size;
                char id[48]; std::snprintf(id, sizeof(id), "##spawnCard%d", first + i);
                if (ItemCard(id, cell, data).clicked) {
                    s.inventoryItemId = item.id;
                    s.inventoryPaintId = "none";
                }
            }
            ReserveSpace(ImVec2(width, (cellHeight + grid.gap) * rows));
        }
        ReserveSpace(ImVec2(area.GetWidth(), m.xl));
    }
    EndScrollArea();
    draw::Rect(dl, footer, c.canvas);
    draw::HDivider(dl, footer.Min.x, footer.Max.x, footer.Min.y, c.borderSubtle);
    Pagination("##inventoryPages", ImRect(footer.Min.x, footer.Min.y + m.xl, footer.Max.x, footer.Max.y),
               s.inventoryPage, pageSize, total, "items");

    ModalOptions confirm;
    confirm.title = "Spawn every item and supported paint?";
    confirm.description = "Add catalogue items, including decals and goal explosions. Titles have their own Spawn all action.";
    confirm.icon = icons::Icon::Package;
    confirm.width = std::round(510.0f * scale);
    const ModalFrame frame = BeginModal("##confirmSpawnEveryItem", confirm,
                                        std::round(142.0f * scale),
                                        ButtonHeight(ButtonSize::Medium));
    if (frame.open) {
        std::unordered_set<unsigned long long> variants;
        std::unordered_set<int> products;
        std::unordered_set<int> decals, explosions;
        for (const backend::Item& item : context.services.items->All()) {
            if (item.productId <= 0 || item.category == backend::ItemCategory::PlayerTitle) continue;
            products.insert(item.productId);
            if (item.category == backend::ItemCategory::Decal) decals.insert(item.productId);
            if (item.category == backend::ItemCategory::Explosion) explosions.insert(item.productId);
            variants.insert(static_cast<unsigned long long>(static_cast<unsigned int>(item.productId)) << 8);
            if (item.paintable) {
                for (const auto& paint : context.services.items->SpawnPaints()) {
                    if (paint.none || !backend::SupportsSpawnPaint(item, paint)) continue;
                    variants.insert((static_cast<unsigned long long>(static_cast<unsigned int>(item.productId)) << 8) |
                                    static_cast<unsigned int>(paint.gameId));
                }
            }
        }
        char message[512];
        std::snprintf(message, sizeof(message),
                      "%zu variants across %zu items, including %zu decals and %zu goal explosions, will be added. Existing variants are reused. While Rocket League is open, items are delivered through the live connection. With the game closed, items are queued for your next launch through RocketSwap.\n\nWarning: this may crash Rocket League or lower performance throughout Rocket League menus.",
                      variants.size(), products.size(), decals.size(), explosions.size());
        draw::TextWrapped(ImGui::GetWindowDrawList(), type::Role::Body, frame.body.Min,
                          frame.body.GetWidth(), c.textSecondary, message);
        ImRect actions = frame.footer;
        ButtonOptions cancel; cancel.variant = ButtonVariant::Secondary;
        const float cancelWidth = std::max(ButtonWidth("Cancel", cancel), std::round(92.0f * scale));
        ImRect confirmBox = TakeRight(actions, std::round(174.0f * scale)); actions.Max.x -= m.md;
        ImRect cancelBox = TakeRight(actions, cancelWidth);
        if (Button("##cancelSpawnEveryItem", cancelBox, "Cancel", cancel)) CloseModal();
        ButtonOptions apply; apply.variant = ButtonVariant::Primary;
        if (Button("##confirmSpawnEveryItemAction", confirmBox, "Spawn everything", apply)) {
            CloseModal();
            const std::vector<backend::Item> itemCopies = context.services.items->All();
            const std::vector<backend::Paint> paintCopies = context.services.items->SpawnPaints();
            auto* loadouts = context.services.loadouts;
            spawning_ = true;
            spawningAll_ = true;
            PushToast(ToastTone::Info, "Spawning every item",
                      "Writing and verifying all item and paint variants in one transaction.");
            spawnTask_ = std::async(std::launch::async,
                [loadouts, itemCopies, paintCopies]() {
                    try {
                        std::size_t added = 0, skipped = 0;
                        if (!loadouts->SpawnAllLocal(itemCopies, paintCopies, added, skipped))
                            return std::make_pair(false, loadouts->LastError());
                        return std::make_pair(true,
                            "Added " + std::to_string(added) + " variants; skipped " +
                            std::to_string(skipped) + " already present. A recovery backup was created.");
                    } catch (const std::exception& error) {
                        return std::make_pair(false, std::string("Bulk inventory error: ") + error.what());
                    } catch (...) {
                        return std::make_pair(false, std::string("The bulk inventory helper stopped unexpectedly."));
                    }
                });
        }
    }
    EndModal(frame);
}

void EquipItemsPage::DrawSpawnedItems(const ImRect& bounds, PageContext& context) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImRect area = bounds;

    struct SpawnedView {
        backend::SpawnedLocalItem product;
        const backend::Item* item = nullptr;
        const backend::Paint* paint = nullptr;
        std::string category;
        std::string paintName;
    };
    std::unordered_map<int, const backend::Item*> catalog;
    for (const backend::Item& item : context.services.items->All())
        if (item.productId > 0) catalog.try_emplace(item.productId, &item);
    const auto& paints = context.services.items->SpawnPaints();
    std::vector<SpawnedView> products;
    std::map<std::string, int> categoryCounts;
    std::map<int, int> paintCounts;
    for (const backend::SpawnedLocalItem& product : context.services.loadouts->SpawnedItems()) {
        if (product.productId == 3036) continue; // Titles have their own tab.
        SpawnedView view;
        view.product = product;
        if (const auto found = catalog.find(product.productId); found != catalog.end())
            view.item = found->second;
        if (product.paintId >= 0 && static_cast<size_t>(product.paintId) < paints.size())
            view.paint = &paints[static_cast<size_t>(product.paintId)];
        view.category = view.item ? backend::CategoryLabel(view.item->category) : "Unknown category";
        view.paintName = view.paint && !view.paint->none ? view.paint->name : "Unpainted";
        ++categoryCounts[view.category];
        ++paintCounts[product.paintId];
        products.push_back(std::move(view));
    }
    context.services.game->Refresh();
    const bool gameRunning = context.services.game->Status().running;
    const ImRect actions = TakeTop(area, ButtonHeight(ButtonSize::Medium));
    const std::string totalLabel = std::to_string(products.size()) +
        (products.size() == 1 ? " spawned item" : " spawned items");
    draw::TextIn(dl, type::Role::SectionTitle, actions, c.textPrimary,
                 totalLabel.c_str(), draw::Align::Left);
    ButtonOptions revertAll;
    revertAll.variant = ButtonVariant::Primary;
    revertAll.size = ButtonSize::Medium;
    revertAll.disabled = products.empty() || removingSpawned_ || gameRunning;
    const char* revertAllLabel = gameRunning ? "Close game"
                               : removingAllSpawned_ ? "Reverting..." : "Revert all";
    const float revertAllWidth = std::max(ButtonWidth(revertAllLabel, revertAll),
                                          std::round(122.0f * scale));
    if (Button("##revertAllSpawned", RightCenter(actions,
               ImVec2(revertAllWidth, ButtonHeight(revertAll.size))), revertAllLabel, revertAll))
        OpenModal("##confirmRevertAllSpawned");
    static std::string selectedCategory = "All categories";
    static int selectedPaint = -1;
    static std::string spawnedSearch;
    std::vector<std::string> categoryKeys{"All categories"};
    std::vector<std::string> categoryLabels{
        "All categories (" + std::to_string(products.size()) + ")"};
    for (const auto& [name, count] : categoryCounts) {
        categoryKeys.push_back(name);
        categoryLabels.push_back(name + " (" + std::to_string(count) + ")");
    }
    int categoryIndex = 0;
    for (int i = 1; i < static_cast<int>(categoryKeys.size()); ++i)
        if (categoryKeys[i] == selectedCategory) categoryIndex = i;
    if (categoryIndex == 0) selectedCategory = "All categories";
    std::vector<int> paintIds{-1};
    std::vector<std::string> paintLabels{"All paints (" + std::to_string(products.size()) + ")"};
    for (const auto& [id, count] : paintCounts) {
        paintIds.push_back(id);
        const std::string name = id >= 0 && static_cast<size_t>(id) < paints.size() &&
                                 !paints[static_cast<size_t>(id)].none
            ? paints[static_cast<size_t>(id)].name : "Unpainted";
        paintLabels.push_back(name + " (" + std::to_string(count) + ")");
    }
    int paintIndex = 0;
    for (int i = 1; i < static_cast<int>(paintIds.size()); ++i)
        if (paintIds[i] == selectedPaint) paintIndex = i;
    if (paintIndex == 0) selectedPaint = -1;
    static int spawnedPage = 0;
    ImRect filterSpace = actions;
    TakeRight(filterSpace, revertAllWidth);
    filterSpace.Max.x -= m.md;
    const float filterWidth = std::round(190.0f * scale);
    const ImRect paintBox = TakeRight(filterSpace, filterWidth);
    filterSpace.Max.x -= m.md;
    const ImRect categoryBox = TakeRight(filterSpace, filterWidth);
    if (Dropdown("##spawnedCategory", categoryBox, categoryLabels, categoryIndex)) {
        selectedCategory = categoryKeys[categoryIndex];
        spawnedPage = 0;
    }
    if (Dropdown("##spawnedPaint", paintBox, paintLabels, paintIndex)) {
        selectedPaint = paintIds[paintIndex];
        spawnedPage = 0;
    }
    SearchFieldOptions searchOptions; searchOptions.placeholder = "Search spawned items";
    SkipTop(area, m.xl);
    if (SearchField("##spawnedItemSearch", TakeTop(area, SearchFieldHeight()),
                    spawnedSearch, searchOptions))
        spawnedPage = 0;
    SkipTop(area, m.xl);
    if (products.empty()) {
        Surface(area);
        EmptyStateOptions empty; empty.icon = icons::Icon::Package;
        empty.title = "No spawned items";
        empty.description = "Items you create from Spawning will appear here.";
        empty.actionLabel = "Open Items";
        if (EmptyState("##noSpawnedItems", area, empty))
            context.state->Navigate(app::PageId::ItemSwapping);
        return;
    }
    const std::string needle = Lower(spawnedSearch);
    std::vector<const SpawnedView*> visible;
    for (const SpawnedView& view : products) {
        if (selectedCategory != "All categories" && view.category != selectedCategory) continue;
        if (selectedPaint >= 0 && view.product.paintId != selectedPaint) continue;
        if (!needle.empty()) {
            const std::string name = view.item ? view.item->name : std::to_string(view.product.productId);
            if (Lower(name + " " + view.category + " " + view.paintName).find(needle) == std::string::npos)
                continue;
        }
        visible.push_back(&view);
    }
    std::sort(visible.begin(), visible.end(), [](const SpawnedView* a, const SpawnedView* b) {
        if (a->category != b->category) return a->category < b->category;
        const std::string aName = a->item ? a->item->name : "";
        const std::string bName = b->item ? b->item->name : "";
        if (aName != bName) return aName < bName;
        return a->product.paintId < b->product.paintId;
    });
    constexpr int pageSize = 50;
    const int total = static_cast<int>(visible.size());
    const int pageCount = std::max(1, (total + pageSize - 1) / pageSize);
    spawnedPage = std::clamp(spawnedPage, 0, pageCount - 1);
    ImRect footer = TakeBottom(area, PaginationHeight() + m.xl);
    ImGui::SetCursorScreenPos(area.Min);
    if (BeginScrollArea("##spawnedItemsList", area.GetSize())) {
        dl = ImGui::GetWindowDrawList();
        ImRect cursor(ImGui::GetCursorScreenPos(),
                      ImVec2(ImGui::GetCursorScreenPos().x + area.GetWidth() - m.lg,
                             ImGui::GetCursorScreenPos().y + 1.0e5f));
        const float rowHeight = std::round(82.0f * scale);
        const size_t first = static_cast<size_t>(spawnedPage * pageSize);
        const size_t last = std::min(visible.size(), first + pageSize);
        if (visible.empty())
            draw::TextIn(dl, type::Role::Body, TakeTop(cursor, m.rowHeight),
                         c.textSecondary, "No spawned items match these filters.", draw::Align::Left);
        for (size_t i = first; i < last; ++i) {
            const SpawnedView& view = *visible[i];
            const backend::SpawnedLocalItem& product = view.product;
            const backend::Item* item = view.item;
            const backend::Paint* paint = view.paint;
            const ImRect row = TakeTop(cursor, rowHeight); SkipTop(cursor, m.md);
            draw::Panel(dl, row, c.surface, c.border, m.radiusLg);
            ImRect inner = Inset(row, m.lg, m.md);
            const float art = std::round(54.0f * scale);
            const ImRect artBox = LeftCenter(inner, ImVec2(art, art));
            const platform::Texture texture = item ? context.Image(item->iconPath) : platform::Texture{};
            if (texture.valid()) draw::ImageCover(dl, texture.id, texture.size, artBox, m.radiusSm);
            else {
                draw::Rect(dl, artBox, c.surfaceInset, m.radiusSm);
                icons::DrawCentered(dl, icons::Icon::Package, artBox.GetCenter(), m.iconMd, c.textTertiary);
            }
            draw::RectOutline(dl, artBox, c.borderSubtle, m.radiusSm);

            const float textX = artBox.Max.x + m.lg;
            const char* name = item ? item->name.c_str() : "Unknown local item";
            const float nameHeight = type::LineHeight(type::Role::CardTitle);
            const float detailHeight = type::LineHeight(type::Role::Secondary);
            const float textY = inner.GetCenter().y - (nameHeight + m.xs + detailHeight) * 0.5f;
            const float detailY = textY + nameHeight + m.xs;
            const float textRight = inner.Max.x - std::round(104.0f * scale) - m.lg;
            draw::TextIn(dl, type::Role::CardTitle,
                         ImRect(textX, textY, textRight, textY + nameHeight),
                         c.textPrimary, name);
            float detailX = textX;
            if (paint && !paint->none) {
                const float dot = std::round(10.0f * scale);
                dl->AddCircleFilled(ImVec2(detailX + dot * 0.5f, detailY + dot * 0.8f),
                                    dot * 0.5f, theme::Hex(paint->rgb), 14);
                detailX += dot + m.xs;
            }
            const std::string detail = view.paintName +
                "  |  Product " + std::to_string(product.productId);
            draw::TextIn(dl, type::Role::Secondary,
                         ImRect(detailX, detailY, textRight, detailY + detailHeight),
                         c.textSecondary, detail.c_str());

            ButtonOptions remove; remove.variant = ButtonVariant::Secondary;
            remove.size = ButtonSize::Medium;
            remove.disabled = removingSpawned_ || gameRunning;
            const ImRect button = RightCenter(inner, ImVec2(std::round(104.0f * scale),
                                                            ButtonHeight(remove.size)));
            char id[48]; std::snprintf(id, sizeof(id), "##removeSpawned%zu", i);
            const char* removeLabel = gameRunning ? "Close game"
                                    : removingSpawned_ ? "Removing..." : "Remove";
            if (Button(id, button, removeLabel, remove)) {
                const backend::SpawnedLocalItem selected = product;
                auto* loadouts = context.services.loadouts;
                removingSpawned_ = true;
                PushToast(ToastTone::Info, "Removing spawned item",
                          "Rewriting and verifying the local inventory. Large inventories can take several minutes.");
                removeSpawnedTask_ = std::async(std::launch::async, [loadouts, selected]() {
                    try {
                        if (!loadouts->RemoveSpawned(selected))
                            return std::make_pair(false, loadouts->LastError());
                        return std::make_pair(true, std::string("The local item was removed."));
                    } catch (const std::exception& error) {
                        return std::make_pair(false, std::string("Local item error: ") + error.what());
                    }
                });
                break;
            }
        }
        ReserveTo(cursor.Min.y + m.xl);
    }
    EndScrollArea();
    draw::Rect(dl, footer, c.canvas);
    draw::HDivider(dl, footer.Min.x, footer.Max.x, footer.Min.y, c.borderSubtle);
    Pagination("##spawnedItemPages",
               ImRect(footer.Min.x, footer.Min.y + m.xl, footer.Max.x, footer.Max.y),
               spawnedPage, pageSize, total, "items");

    ModalOptions confirm;
    confirm.title = "Revert all spawned items?";
    confirm.description = "RocketSwap will remove every local item it spawned and create one recovery backup first.";
    confirm.icon = icons::Icon::Refresh;
    confirm.width = std::round(490.0f * scale);
    const std::string message = std::to_string(products.size()) + app::Tr(
        " spawned items will be removed in one operation. Keep Rocket League closed until it finishes.");
    const float messageHeight = draw::TextWrappedHeight(type::Role::Body, confirm.width - m.xxl * 2.0f, message.c_str());
    const ModalFrame frame = BeginModal("##confirmRevertAllSpawned", confirm,
                                        messageHeight, ButtonHeight(ButtonSize::Medium));
    if (frame.open) {
        draw::TextWrapped(ImGui::GetWindowDrawList(), type::Role::Body, frame.body.Min,
                          frame.body.GetWidth(), c.textSecondary, message.c_str());
        ImRect modalActions = frame.footer;
        ButtonOptions cancel; cancel.variant = ButtonVariant::Secondary;
        const float cancelWidth = std::max(ButtonWidth("Cancel", cancel), std::round(92.0f * scale));
        ImRect confirmBox = TakeRight(modalActions, std::round(148.0f * scale));
        modalActions.Max.x -= m.md;
        ImRect cancelBox = TakeRight(modalActions, cancelWidth);
        if (Button("##cancelRevertAllSpawned", cancelBox, "Cancel", cancel)) CloseModal();
        ButtonOptions remove; remove.variant = ButtonVariant::Danger;
        if (Button("##confirmRevertAllSpawnedAction", confirmBox, "Revert all", remove)) {
            CloseModal();
            auto* loadouts = context.services.loadouts;
            removingSpawned_ = true;
            removingAllSpawned_ = true;
            PushToast(ToastTone::Info, "Reverting spawned items",
                      "Removing all RocketSwap-created inventory items in one verified operation.");
            removeSpawnedTask_ = std::async(std::launch::async, [loadouts]() {
                try {
                    std::size_t removed = 0;
                    if (!loadouts->RemoveAllSpawned(removed))
                        return std::make_pair(false, loadouts->LastError());
                    return std::make_pair(true, "Removed " + std::to_string(removed) +
                        " spawned items. A recovery backup was created.");
                } catch (const std::exception& error) {
                    return std::make_pair(false, std::string("Bulk removal error: ") + error.what());
                } catch (...) {
                    return std::make_pair(false, std::string("Bulk removal stopped unexpectedly."));
                }
            });
        }
    }
    EndModal(frame);
}

void EquipItemsPage::DrawSpawnedTitles(const ImRect& bounds, PageContext& context) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImRect area = bounds;
    std::vector<backend::SpawnedLocalItem> products;
    for (const backend::SpawnedLocalItem& product : context.services.loadouts->SpawnedItems())
        if (product.productId == 3036) products.push_back(product);
    std::unordered_map<std::string, const backend::Title*> catalog;
    for (const backend::Title& title : context.services.titles->All())
        catalog.try_emplace(title.id, &title);

    context.services.game->Refresh();
    const bool gameRunning = context.services.game->Status().running;
    const ImRect actions = TakeTop(area, ButtonHeight(ButtonSize::Medium));
    const std::string count = std::to_string(products.size()) +
        (products.size() == 1 ? " spawned title" : " spawned titles");
    draw::TextIn(dl, type::Role::SectionTitle, actions, c.textPrimary,
                 count.c_str(), draw::Align::Left);
    ButtonOptions revertAll; revertAll.variant = ButtonVariant::Primary;
    revertAll.size = ButtonSize::Medium;
    revertAll.disabled = products.empty() || removingSpawned_ || gameRunning;
    const char* revertAllLabel = gameRunning ? "Close game"
                               : removingAllSpawned_ && removingSpawnedTitle_ ? "Reverting..." : "Revert all";
    const float revertAllWidth = std::max(ButtonWidth(revertAllLabel, revertAll),
                                          std::round(122.0f * scale));
    if (Button("##revertAllSpawnedTitles", RightCenter(actions,
               ImVec2(revertAllWidth, ButtonHeight(revertAll.size))), revertAllLabel, revertAll))
        OpenModal("##confirmRevertAllSpawnedTitles");
    SkipTop(area, m.xl);

    static std::string titleSearch;
    SearchFieldOptions searchOptions; searchOptions.placeholder = "Search spawned titles";
    SearchField("##spawnedTitleSearch", TakeTop(area, SearchFieldHeight()), titleSearch, searchOptions);
    SkipTop(area, m.xl);
    if (products.empty()) {
        Surface(area);
        EmptyStateOptions empty; empty.icon = icons::Icon::Star;
        empty.title = "No spawned titles";
        empty.description = "Titles you spawn from the Titles page will appear here.";
        empty.actionLabel = "Open Titles";
        if (EmptyState("##noSpawnedTitles", area, empty))
            context.state->Navigate(app::PageId::Titles);
        return;
    }
    const std::string needle = Lower(titleSearch);
    std::vector<const backend::SpawnedLocalItem*> visible;
    for (const auto& product : products) {
        const auto found = catalog.find(product.titleId);
        const std::string label = found == catalog.end() ? product.titleId : found->second->text;
        if (needle.empty() || Lower(label + " " + product.titleId).find(needle) != std::string::npos)
            visible.push_back(&product);
    }
    std::sort(visible.begin(), visible.end(), [&](const auto* a, const auto* b) {
        const auto aTitle = catalog.find(a->titleId), bTitle = catalog.find(b->titleId);
        const std::string aName = aTitle == catalog.end() ? a->titleId : aTitle->second->text;
        const std::string bName = bTitle == catalog.end() ? b->titleId : bTitle->second->text;
        return aName < bName;
    });
    ImGui::SetCursorScreenPos(area.Min);
    if (BeginScrollArea("##spawnedTitlesList", area.GetSize())) {
        dl = ImGui::GetWindowDrawList();
        ImRect cursor(ImGui::GetCursorScreenPos(),
                      ImVec2(ImGui::GetCursorScreenPos().x + area.GetWidth() - m.lg,
                             ImGui::GetCursorScreenPos().y + 1.0e5f));
        if (visible.empty())
            draw::TextIn(dl, type::Role::Body, TakeTop(cursor, m.rowHeight),
                         c.textSecondary, "No spawned titles match that search.", draw::Align::Left);
        for (size_t i = 0; i < visible.size(); ++i) {
            const backend::SpawnedLocalItem& product = *visible[i];
            const auto found = catalog.find(product.titleId);
            const backend::Title* title = found == catalog.end() ? nullptr : found->second;
            const ImRect row = TakeTop(cursor, std::round(82.0f * scale));
            SkipTop(cursor, m.md);
            draw::Panel(dl, row, c.surface, c.border, m.radiusLg);
            ImRect inner = Inset(row, m.lg, m.md);
            const std::string name = title ? title->text :
                (product.titleId.empty() ? "Unknown title" : product.titleId);
            const backend::TitleColor* titleColor =
                title ? context.services.titles->FindColor(title->colorId) : nullptr;
            const ImU32 nameColor = titleColor ? theme::Hex(titleColor->rgb)
                : title ? HexColor("#" + title->colorId, c.textPrimary) : c.textPrimary;
            const float nameHeight = type::LineHeight(type::Role::CardTitle);
            const float detailHeight = type::LineHeight(type::Role::Secondary);
            const float textY = inner.GetCenter().y - (nameHeight + m.xs + detailHeight) * 0.5f;
            const float textRight = inner.Max.x - std::round(104.0f * scale) - m.lg;
            draw::TextIn(dl, type::Role::CardTitle,
                         ImRect(inner.Min.x, textY, textRight, textY + nameHeight),
                         nameColor, name.c_str());
            const std::string detail = title && !title->source.empty() &&
                Lower(title->source) != Lower(name) ? title->source : "Added to local inventory";
            draw::TextIn(dl, type::Role::Secondary,
                         ImRect(inner.Min.x, textY + nameHeight + m.xs,
                                textRight, textY + nameHeight + m.xs + detailHeight),
                         c.textSecondary, detail.c_str());
            ButtonOptions revert; revert.variant = ButtonVariant::Secondary;
            revert.size = ButtonSize::Medium;
            revert.disabled = removingSpawned_ || gameRunning;
            const ImRect button = RightCenter(inner, ImVec2(std::round(104.0f * scale),
                                                            ButtonHeight(revert.size)));
            char id[48]; std::snprintf(id, sizeof(id), "##revertSpawnedTitle%zu", i);
            const char* label = gameRunning ? "Close game" : removingSpawned_ ? "Reverting..." : "Revert";
            if (Button(id, button, label, revert)) {
                const backend::SpawnedLocalItem selected = product;
                auto* loadouts = context.services.loadouts;
                removingSpawned_ = true;
                removingSpawnedTitle_ = true;
                PushToast(ToastTone::Info, "Reverting spawned title",
                          "Removing the local title from your inventory and verifying the save.");
                removeSpawnedTask_ = std::async(std::launch::async, [loadouts, selected]() {
                    try {
                        if (!loadouts->RemoveSpawned(selected))
                            return std::make_pair(false, loadouts->LastError());
                        return std::make_pair(true, std::string("The spawned title was removed."));
                    } catch (const std::exception& error) {
                        return std::make_pair(false, std::string("Title removal error: ") + error.what());
                    }
                });
                break;
            }
        }
        ReserveTo(cursor.Min.y + m.xl);
    }
    EndScrollArea();

    ModalOptions confirm;
    confirm.title = "Revert all spawned titles?";
    confirm.description = "RocketSwap will remove its locally spawned titles and create a recovery backup.";
    confirm.icon = icons::Icon::Refresh;
    confirm.width = std::round(490.0f * scale);
    const ModalFrame frame = BeginModal("##confirmRevertAllSpawnedTitles", confirm,
                                        std::round(84.0f * scale),
                                        ButtonHeight(ButtonSize::Medium));
    if (frame.open) {
        const std::string message = std::to_string(products.size()) +
            " spawned titles will be removed. Keep Rocket League closed until this finishes.";
        draw::TextWrapped(ImGui::GetWindowDrawList(), type::Role::Body, frame.body.Min,
                          frame.body.GetWidth(), c.textSecondary, message.c_str());
        ImRect modalActions = frame.footer;
        ButtonOptions cancel; cancel.variant = ButtonVariant::Secondary;
        const float cancelWidth = std::max(ButtonWidth("Cancel", cancel), std::round(92.0f * scale));
        ImRect confirmBox = TakeRight(modalActions, std::round(148.0f * scale));
        modalActions.Max.x -= m.md;
        ImRect cancelBox = TakeRight(modalActions, cancelWidth);
        if (Button("##cancelRevertAllSpawnedTitles", cancelBox, "Cancel", cancel)) CloseModal();
        ButtonOptions remove; remove.variant = ButtonVariant::Danger;
        if (Button("##confirmRevertAllSpawnedTitlesAction", confirmBox, "Revert all", remove)) {
            CloseModal();
            auto* loadouts = context.services.loadouts;
            removingSpawned_ = true;
            removingAllSpawned_ = true;
            removingSpawnedTitle_ = true;
            PushToast(ToastTone::Info, "Reverting spawned titles",
                      "Removing and verifying the local title inventory.");
            removeSpawnedTask_ = std::async(std::launch::async, [loadouts]() {
                try {
                    std::size_t removed = 0;
                    if (!loadouts->RemoveAllSpawnedTitles(removed))
                        return std::make_pair(false, loadouts->LastError());
                    return std::make_pair(true, "Removed " + std::to_string(removed) +
                        " spawned titles. A recovery backup was created.");
                } catch (const std::exception& error) {
                    return std::make_pair(false, std::string("Bulk title removal error: ") + error.what());
                } catch (...) {
                    return std::make_pair(false, std::string("Bulk title removal stopped unexpectedly."));
                }
            });
        }
    }
    EndModal(frame);
}

void EquipItemsPage::Draw(const ImRect& content, PageContext& context) {
    app::AppState& state = *context.state;
    const theme::Metrics& m = theme::M();
    const theme::Palette& c = theme::C();
    const float scale = theme::Active().scale();

    if (reverting_ && revertTask_.valid() &&
        revertTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const auto [succeeded, error] = revertTask_.get();
        reverting_ = false;
        if (succeeded) PushToast(ToastTone::Success,
            revertingAll_ ? "All swaps reverted" : "Swap reverted",
            revertingAll_ ? "Rocket League's original item files were restored."
                          : "The selected original item was restored.");
        else PushToast(ToastTone::Error, revertingAll_ ? "Revert all failed" : "Revert failed",
                       error.empty() ? "The swap engine rejected the restore operation."
                                     : error.c_str());
        revertingAll_ = false;
    }
    if (spawning_ && spawnTask_.valid() &&
        spawnTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const auto [succeeded, message] = spawnTask_.get();
        const bool spawnedAll = spawningAll_;
        if (!succeeded) LogError("Inventory", message);
        spawning_ = false;
        spawningAll_ = false;
        PushToast(succeeded ? ToastTone::Success : ToastTone::Error,
                  succeeded ? (spawnedAll ? "All items spawned" : "Item spawned")
                            : (spawnedAll ? "Spawn all failed" : "Spawn failed"),
                  message.c_str());
    }
    if (removingSpawned_ && removeSpawnedTask_.valid() &&
        removeSpawnedTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const auto [succeeded, message] = removeSpawnedTask_.get();
        const bool removedAll = removingAllSpawned_;
        const bool removedTitle = removingSpawnedTitle_;
        removingSpawned_ = false;
        removingAllSpawned_ = false;
        removingSpawnedTitle_ = false;
        PushToast(succeeded ? ToastTone::Success : ToastTone::Error,
                  succeeded ? (removedTitle ? (removedAll ? "Spawned titles reverted" : "Title reverted")
                                            : (removedAll ? "Spawned items reverted" : "Item removed"))
                            : (removedAll ? "Revert all failed" : "Remove failed"),
                  message.c_str());
    }

    if (state.page == app::PageId::Spawning) {
        ImRect spawningArea = PageContentRect(content, theme::M().pageMaxWidth);
        DrawLocalInventory(spawningArea, context);
        return;
    }

    // Local inventory spawns and prepared title swaps are separate actions.
    static int equippedCategory = 0;
    if (context.requestedSection >= 0) equippedCategory = context.requestedSection;
    ImRect categoryArea = PageContentRect(content, theme::M().pageMaxWidth);
    const auto& spawned = context.services.loadouts->SpawnedItems();
    const int spawnedTitleCount = static_cast<int>(std::count_if(spawned.begin(), spawned.end(),
        [](const backend::SpawnedLocalItem& item) { return item.productId == 3036; }));
    const int spawnedItemCount = static_cast<int>(spawned.size()) - spawnedTitleCount;
    const auto preparedTitles = context.services.titles->PreparedSwaps();
    std::vector<TabItem> equippedTabs = {{"Items", -1}, {"Spawned Items", spawnedItemCount},
                                         {"Spawned Titles", spawnedTitleCount},
                                         {"Title Swaps", static_cast<int>(preparedTitles.size())}};
    Tabs("##equippedCategories", TakeTop(categoryArea, TabsHeight()), equippedTabs, equippedCategory);
    SkipTop(categoryArea, m.xl);
    if (equippedCategory == 3) {
        ImRect area = categoryArea;
        area.Max.y = content.Max.y - m.pagePadY;
        const auto& prepared = preparedTitles;
        const ImRect header = TakeTop(area, ButtonHeight(ButtonSize::Medium));
        const std::string count = std::to_string(prepared.size()) +
            (prepared.size() == 1 ? " active title" : " active titles");
        draw::TextIn(ImGui::GetWindowDrawList(), type::Role::SectionTitle,
                     header, c.textPrimary, count.c_str(), draw::Align::Left);
        ButtonOptions revertAll; revertAll.variant = ButtonVariant::Primary;
        revertAll.size = ButtonSize::Medium;
        revertAll.disabled = prepared.empty();
        const float revertAllWidth = std::max(ButtonWidth("Revert all", revertAll),
                                              std::round(122.0f * scale));
        if (Button("##revertAllPreparedTitles", RightCenter(header,
                   ImVec2(revertAllWidth, ButtonHeight(revertAll.size))), "Revert all", revertAll)) {
            if (context.services.titles->RevertAllPreparedSwaps())
                PushToast(ToastTone::Success, "Title swaps restored", "All prepared title replacements were removed.");
            else PushToast(ToastTone::Error, "Restore failed", context.services.titles->LastError().c_str());
            return;
        }
        SkipTop(area, m.xl);
        static std::string titleSwapSearch;
        SearchFieldOptions searchOptions; searchOptions.placeholder = "Search title swaps";
        SearchField("##titleSwapSearch", TakeTop(area, SearchFieldHeight()),
                    titleSwapSearch, searchOptions);
        SkipTop(area, m.xl);
        if (prepared.empty()) {
            Surface(area); EmptyStateOptions empty; empty.icon = icons::Icon::None;
            empty.title = "No player titles prepared";
            empty.description = "Apply title replacements and they will appear here.";
            empty.actionLabel = "Open Titles";
            if (EmptyState("##noPreparedTitles", area, empty)) state.Navigate(app::PageId::Titles);
            return;
        }
        const std::string needle = Lower(titleSwapSearch);
        std::vector<backend::PreparedTitleSwap> visible;
        for (const auto& title : prepared)
            if (needle.empty() || Lower(title.visualText + " " + title.sourceText).find(needle) != std::string::npos)
                visible.push_back(title);
        if (visible.empty()) {
            Surface(area); EmptyStateOptions empty; empty.icon = icons::Icon::Search;
            empty.title = "No matching title swaps";
            empty.description = "Try another title name.";
            EmptyState("##noMatchingTitleSwaps", area, empty);
            return;
        }
        const auto sourceId = TitleSwapList(area, visible);
        if (!sourceId.empty()) {
            if (context.services.titles->RevertPreparedSwap(sourceId))
                PushToast(ToastTone::Success, "Title restored", "The prepared title replacement was removed.");
            else PushToast(ToastTone::Error, "Restore failed", context.services.titles->LastError().c_str());
        }
        return;
    }
    if (equippedCategory == 2) {
        DrawSpawnedTitles(categoryArea, context);
        return;
    }
    if (equippedCategory == 1) {
        DrawSpawnedItems(categoryArea, context);
        return;
    }

    // This page is the persisted redirect queue, not a second copy of the
    // entire game catalog. New swaps are created on Item Swapping and appear
    // here only after the verified engine commits them.
    if (equippedCategory == 0) {
        ImRect area = categoryArea;
        area.Max.y = content.Max.y - m.pagePadY;
        // Render an immutable frame snapshot. The restore worker is allowed to
        // refresh the service list without invalidating rows being drawn now.
        const std::vector<backend::AppliedSwap> swaps = context.services.swaps->Active();
        ImDrawList* dl = ImGui::GetWindowDrawList();

        std::vector<std::string> categories{"All categories"};
        for (const backend::AppliedSwap& swap : swaps)
            if (std::find(categories.begin() + 1, categories.end(), swap.slot) == categories.end())
                categories.push_back(swap.slot);
        state.equip.activeSwapCategory = std::clamp(
            state.equip.activeSwapCategory, 0, static_cast<int>(categories.size()) - 1);

        const ImRect controls = TakeTop(area, ButtonHeight(ButtonSize::Medium));
        char count[64];
        std::snprintf(count, sizeof(count), "%zu active swap%s", swaps.size(), swaps.size() == 1 ? "" : "s");
        draw::TextIn(dl, type::Role::SectionTitle, controls, c.textPrimary, count, draw::Align::Left);

        ButtonOptions revertAll; revertAll.variant = ButtonVariant::Primary;
        revertAll.size = ButtonSize::Medium;
        revertAll.disabled = swaps.empty() || reverting_;
        const char* revertAllLabel = revertingAll_ ? "Restoring..." : "Revert all";
        const float revertAllWidth = std::max(ButtonWidth(revertAllLabel, revertAll), std::round(122.0f * scale));
        ImRect right = controls;
        const ImRect revertAllBox = TakeRight(right, revertAllWidth); right.Max.x -= m.md;
        const float filterWidth = std::round(190.0f * scale);
        const ImRect filterBox = TakeRight(right, filterWidth);
        if (Dropdown("##activeSwapCategory", filterBox, categories, state.equip.activeSwapCategory)) {}
        if (Button("##restoreSwaps", revertAllBox, revertAllLabel, revertAll)) {
            OpenModal("##confirmRestoreAll");
        }
        SkipTop(area, m.xl);

        if (reverting_) {
            const ImRect progress = TakeTop(area, std::round(48.0f * scale));
            draw::Rect(dl, progress, c.surfaceRaised, m.radiusMd);
            ImRect progressText = Inset(progress, m.lg, 0.0f);
            icons::DrawCentered(dl, icons::Icon::Refresh,
                                ImVec2(progressText.Min.x + m.iconSm * 0.5f, progressText.GetCenter().y),
                                m.iconSm, c.textSecondary);
            progressText.Min.x += m.iconSm + m.md;
            draw::TextIn(dl, type::Role::BodyStrong, progressText, c.textSecondary,
                         ("Restoring " + restoringLabel_ + "...").c_str(),
                         draw::Align::Left);
            SkipTop(area, m.md);
        }

        SearchFieldOptions search; search.placeholder = "Search active swaps";
        SearchField("##activeSwapSearch", TakeTop(area, SearchFieldHeight()), state.equip.search, search);
        SkipTop(area, m.xl);

        const std::string needle = Lower(state.equip.search);
        std::vector<size_t> visible;
        for (size_t i = 0; i < swaps.size(); ++i) {
            const bool categoryMatch = state.equip.activeSwapCategory == 0 ||
                swaps[i].slot == categories[static_cast<size_t>(state.equip.activeSwapCategory)];
            const bool searchMatch = needle.empty() ||
                Lower(swaps[i].targetName).find(needle) != std::string::npos ||
                Lower(swaps[i].donorName).find(needle) != std::string::npos;
            if (categoryMatch && searchMatch) visible.push_back(i);
        }

        if (swaps.empty()) {
            Surface(area);
            EmptyStateOptions empty; empty.icon = icons::Icon::None;
            empty.title = "No active swaps";
            empty.description = "Apply an item swap and it will appear here.";
            empty.actionLabel = "Open Items";
            if (EmptyState("##noEquippedSwaps", area, empty)) state.Navigate(app::PageId::ItemSwapping);
        } else if (visible.empty()) {
            Surface(area);
            EmptyStateOptions empty; empty.icon = icons::Icon::Search;
            empty.title = "No matching swaps";
            empty.description = "Try another search or category.";
            EmptyState("##noMatchingSwaps", area, empty);
        } else {
            ImGui::SetCursorScreenPos(area.Min);
            if (BeginScrollArea("##equippedSwapList", area.GetSize())) {
                dl = ImGui::GetWindowDrawList();
                ImRect cursor(ImGui::GetCursorScreenPos(),
                              ImVec2(ImGui::GetCursorScreenPos().x + area.GetWidth() - m.lg,
                                     ImGui::GetCursorScreenPos().y + 1.0e5f));
                const float rowHeight = std::round(88.0f * scale);
                for (size_t visibleIndex : visible) {
                    const backend::AppliedSwap& swap = swaps[visibleIndex];
                    const ImRect row = TakeTop(cursor, rowHeight); SkipTop(cursor, m.md);
                    draw::Panel(dl, row, c.surface, c.border, m.radiusLg);
                    ImRect inner = Inset(row, m.lg, m.md);
                    const float art = std::round(54.0f * scale);
                    const ImRect donorBox(inner.Min.x, inner.GetCenter().y - art * 0.5f,
                                          inner.Min.x + art, inner.GetCenter().y + art * 0.5f);
                    const float targetArt = std::round(29.0f * scale);
                    const ImRect targetBox(donorBox.Max.x - targetArt * 0.55f,
                                           donorBox.Max.y - targetArt,
                                           donorBox.Max.x + targetArt * 0.45f, donorBox.Max.y);
                    const backend::Item* donor = nullptr; const backend::Item* target = nullptr;
                    for (const backend::Item& item : context.services.items->All()) {
                        if (!donor && item.name == swap.donorName) donor = &item;
                        if (!target && item.name == swap.targetName) target = &item;
                    }
                    const backend::Paint* appliedPaint = nullptr;
                    if (!swap.paint.empty()) {
                        for (const backend::Paint& paint : context.services.items->Paints()) {
                            if (paint.name == swap.paint || paint.id == swap.paint) {
                                appliedPaint = &paint;
                                break;
                            }
                        }
                    }
                    auto drawArt = [&](const ImRect& box, const backend::Item* item, bool compactArt) {
                        const platform::Texture texture = item ? context.Image(item->iconPath) : platform::Texture{};
                        if (texture.valid()) draw::ImageCover(dl, texture.id, texture.size, box, m.radiusSm);
                        else { draw::Rect(dl, box, c.surfaceInset, m.radiusSm);
                               icons::DrawCentered(dl, icons::Icon::Cube, box.GetCenter(),
                                                   compactArt ? m.iconSm : m.iconMd, c.textTertiary); }
                        draw::RectOutline(dl, box, compactArt ? c.accentBorder : c.borderSubtle, m.radiusSm);
                    };
                    drawArt(donorBox, donor, false); drawArt(targetBox, target, true);

                    const float textX = targetBox.Max.x + m.lg;
                    draw::Text(dl, type::Role::CardTitle, ImVec2(textX, inner.Min.y), c.textPrimary,
                               (swap.targetName + "  \xE2\x86\x92  " + swap.donorName).c_str());
                    std::string detail = swap.slot;
                    const float detailY = inner.Min.y + type::LineHeight(type::Role::CardTitle) + m.xs;
                    draw::Text(dl, type::Role::Secondary,
                               ImVec2(textX, detailY),
                               c.textSecondary, detail.c_str());
                    if (appliedPaint != nullptr && !appliedPaint->none) {
                        // A small rounded paint chip after the slot label reads as
                        // an intentional colour sample; a neutral hairline keeps even
                        // white/light finishes legible against the surface.
                        const float slotWidth = draw::TextSize(type::Role::Secondary, detail.c_str()).x;
                        const float chip = std::round(13.0f * scale);
                        const float midY = detailY + type::LineHeight(type::Role::Secondary) * 0.5f;
                        const ImRect swatch(textX + slotWidth + m.lg, std::round(midY - chip * 0.5f),
                                            textX + slotWidth + m.lg + chip, std::round(midY + chip * 0.5f));
                        draw::Rect(dl, swatch, theme::Hex(appliedPaint->rgb), m.radiusXs);
                        draw::RectOutline(dl, swatch, theme::WithAlpha(c.borderStrong, 0.9f), m.radiusXs);
                        draw::Text(dl, type::Role::Secondary, ImVec2(swatch.Max.x + m.sm, detailY),
                                   c.textSecondary, appliedPaint->name.c_str());
                    }

                    ButtonOptions revert; revert.variant = ButtonVariant::Secondary;
                    revert.size = ButtonSize::Medium;
                    revert.disabled = reverting_;
                    const float revertWidth = std::max(ButtonWidth("Revert", revert), std::round(104.0f * scale));
                    const ImRect revertBox = RightCenter(inner, ImVec2(revertWidth, ButtonHeight(revert.size)));
                    char id[48]; std::snprintf(id, sizeof(id), "##revertSwap%zu", visibleIndex);
                    if (Button(id, revertBox, "Revert", revert)) {
                        const backend::AppliedSwap selected = swap;
                        StartRevert(context.services.swaps, &selected);
                        return;
                    }
                }
                ReserveTo(cursor.Min.y + m.xl);
            }
            EndScrollArea();
        }

        ModalOptions confirm;
        confirm.title = "Restore every original?";
        confirm.description = "RocketSwap will restore its backups and remove every active local swap.";
        confirm.icon = icons::Icon::Refresh;
        confirm.width = std::round(470.0f * scale);
        const ModalFrame frame = BeginModal("##confirmRestoreAll", confirm,
                                            std::round(76.0f * scale),
                                            ButtonHeight(ButtonSize::Medium));
        if (frame.open) {
            char message[160];
            std::snprintf(message, sizeof(message),
                          "%zu active swap%s will be restored. Rocket League should remain closed until this finishes.",
                          swaps.size(), swaps.size() == 1 ? "" : "s");
            draw::TextWrapped(ImGui::GetWindowDrawList(), type::Role::Body, frame.body.Min,
                              frame.body.GetWidth(), c.textSecondary, message);
            ImRect footer = frame.footer;
            ButtonOptions cancel; cancel.variant = ButtonVariant::Secondary;
            const float cancelWidth = std::max(ButtonWidth("Cancel", cancel), std::round(92.0f * scale));
            ImRect confirmBox = TakeRight(footer, std::round(156.0f * scale)); footer.Max.x -= m.md;
            ImRect cancelBox = TakeRight(footer, cancelWidth);
            if (Button("##cancelRestoreAll", cancelBox, "Cancel", cancel)) CloseModal();
            ButtonOptions restore; restore.variant = ButtonVariant::Primary;
            if (Button("##confirmRestoreAllAction", confirmBox, "Restore originals", restore)) {
                CloseModal();
                StartRevert(context.services.swaps, nullptr);
            }
        }
        EndModal(frame);
        return;
    }

    const std::vector<backend::Loadout>& loadouts = context.services.loadouts->Loadouts();
    if (loadouts.empty()) {
        return;
    }

    // Keep the page's loadout id valid even if the backend list changes.
    const backend::Loadout* loadout = nullptr;
    for (const backend::Loadout& candidate : loadouts) {
        if (candidate.id == state.equip.loadoutId) {
            loadout = &candidate;
            break;
        }
    }
    if (loadout == nullptr) {
        loadout = &loadouts.front();
        state.equip.loadoutId = loadout->id;
    }

    ImRect area = PageContentRect(content, theme::M().pageWideMaxWidth);
    const float width = area.GetWidth();

    {
        std::vector<PageAction> actions = {
            {"##setActive", loadout->active ? "Active loadout" : "Set as active",
             loadout->active ? icons::Icon::CheckCircle : icons::Icon::Check,
             loadout->active ? ButtonVariant::Subtle : ButtonVariant::Secondary, loadout->active,
             nullptr},
        };
        const ImRect header =
            TakeTop(area, PageHeaderHeight(app::PageDescription(app::PageId::EquipItems), width));
        if (PageHeader(header, "Equip Items", app::PageDescription(app::PageId::EquipItems),
                       actions) == 0) {
            context.services.loadouts->SetActive(loadout->id);
        }
    }

    // --- loadout selector --------------------------------------------------
    {
        std::vector<std::string> labels;
        int selected = 0;
        for (size_t i = 0; i < loadouts.size(); ++i) {
            labels.push_back(loadouts[i].name);
            if (loadouts[i].id == state.equip.loadoutId) {
                selected = static_cast<int>(i);
            }
        }
        const ImRect row = TakeTop(area, SegmentedHeight());
        SegmentedOptions options;
        const float segmentedWidth =
            std::min(width, std::max(SegmentedWidth(labels, options), 240.0f * scale));
        if (SegmentedControl("##loadouts",
                             ImRect(row.Min.x, row.Min.y, row.Min.x + segmentedWidth, row.Max.y),
                             labels, selected, options)) {
            state.equip.loadoutId = loadouts[static_cast<size_t>(selected)].id;
        }

        BadgeOptions badge;
        badge.tone = loadout->active ? BadgeTone::Success : BadgeTone::Neutral;
        badge.dot = true;
        const char* text = loadout->active ? "Applied in game" : "Not applied";
        const float badgeWidth = BadgeWidth(text, badge);
        StatusBadgeIn(ImRect(row.Max.x - badgeWidth, row.GetCenter().y - BadgeHeight() * 0.5f,
                             row.Max.x, row.GetCenter().y + BadgeHeight() * 0.5f),
                      text, badge);
        SkipTop(area, m.xl);
    }

    // Keep the launch-scoped title beside the item loadout so users can review
    // every equipped cosmetic in one place.
    {
        const std::string equippedId = context.services.titles->EquippedTitleId();
        const backend::Title* equippedTitle = nullptr;
        for (const backend::Title& title : context.services.titles->All())
            if (title.id == equippedId) { equippedTitle = &title; break; }
        const ImRect titleRow = TakeTop(area, std::round(72.0f * scale));
        Surface(titleRow);
        ImRect inner = Inset(titleRow, m.xl, m.md);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImRect icon = TakeLeft(inner, std::round(40.0f * scale)); inner.Min.x += m.lg;
        draw::Rect(dl, icon, c.accentSubtle, m.radiusSm);
        icons::DrawCentered(dl, icons::Icon::Titles, icon.GetCenter(), m.iconLg, c.accent);
        draw::Text(dl, type::Role::CardTitle, inner.Min, c.textPrimary,
                   equippedTitle ? equippedTitle->text.c_str() : "No title prepared");
        draw::Text(dl, type::Role::Secondary,
                   ImVec2(inner.Min.x, inner.Min.y + type::LineHeight(type::Role::CardTitle) + m.xs),
                   c.textSecondary, equippedTitle ? "Player title · applied on RS launch"
                                                  : "Choose a player title before launching.");
        ButtonOptions edit; edit.variant = ButtonVariant::Secondary; edit.size = ButtonSize::Small;
        edit.leadingIcon = icons::Icon::Titles;
        const float editWidth = ButtonWidth(equippedTitle ? "Change" : "Choose title", edit);
        if (Button("##equipTitle", RightCenter(inner, ImVec2(editWidth, ButtonHeight(edit.size))),
                   equippedTitle ? "Change" : "Choose title", edit))
            state.Navigate(app::PageId::Titles);
        SkipTop(area, m.xl);
    }

    // --- slots + detail ----------------------------------------------------
    area.Max.y = content.Max.y - m.pagePadY;
    const bool wide = width > std::round(900.0f * scale);
    ImRect detail;
    if (wide) {
        detail = TakeRight(area, std::round(340.0f * scale));
        area.Max.x -= m.x3l;
    }
    DrawSlotGrid(area, context, *loadout);
    if (wide) {
        DrawSlotDetail(detail, context, *loadout);
    }
}

}  // namespace rs::ui
