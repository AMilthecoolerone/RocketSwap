#include "ui/pages/ItemSelection.h"
#include "backend/SelectedItemSpawn.h"
#include "backend/Appearance.h"
#include "ui/pages/ItemSwappingPage.h"
#include "app/Localization.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <chrono>
#include <exception>
#include <unordered_set>
#include <vector>
#include <windows.h>
#include <commdlg.h>

#include <imgui_stdlib.h>

#include "ui/components/Button.h"
#include "ui/components/ColorWheel.h"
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
#include "ui/ConsoleLog.h"
#include "ui/components/Tooltip.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

constexpr int kPageSize = 48;

const std::vector<std::string>& RarityFilters() {
    static const std::vector<std::string> options = {
        "Any rarity", "Common",   "Uncommon", "Rare",         "Very Rare",
        "Import",     "Exotic",   "Black Market", "Limited"};
    return options;
}

const std::vector<std::string>& SortOptions() {
    static const std::vector<std::string> options = {"Name A\xE2\x80\x93Z", "Name Z\xE2\x80\x93""A", "Rarity",
                                                     "Series"};
    return options;
}

std::string Lower(const std::string& value) {
    std::string out = value;
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

bool ParseHexColor(std::string value, float color[3]) {
    if (!value.empty() && value.front() == '#') value.erase(value.begin());
    if (value.size() != 6 || !std::all_of(value.begin(), value.end(), [](unsigned char ch) {
            return std::isxdigit(ch) != 0;
        })) return false;
    for (int i = 0; i < 3; ++i)
        color[i] = static_cast<float>(std::stoi(value.substr(static_cast<size_t>(i) * 2, 2), nullptr, 16)) / 255.0f;
    return true;
}

std::string HexFromColor(const float color[3]) {
    char value[8]{};
    std::snprintf(value, sizeof(value), "#%02X%02X%02X",
                  std::clamp(static_cast<int>(color[0] * 255.0f + 0.5f), 0, 255),
                  std::clamp(static_cast<int>(color[1] * 255.0f + 0.5f), 0, 255),
                  std::clamp(static_cast<int>(color[2] * 255.0f + 0.5f), 0, 255));
    return value;
}

bool IsGoldRush(const backend::Item* item) {
    return item != nullptr && item->category == backend::ItemCategory::Boost &&
           (item->productId == 32 || Lower(item->name).find("gold rush") != std::string::npos);
}

std::string CatalogSortKey(const std::string& value) {
    std::string key = Lower(value);
    const auto first = std::find_if(key.begin(), key.end(), [](unsigned char ch) {
        return std::isalnum(ch) != 0;
    });
    key.erase(key.begin(), first);
    return key;
}

int DefaultCategoryPriority(backend::ItemCategory category) {
    switch (category) {
        case backend::ItemCategory::Body: return 0;
        case backend::ItemCategory::Decal: return 1;
        case backend::ItemCategory::Wheels: return 2;
        case backend::ItemCategory::Boost: return 3;
        case backend::ItemCategory::Explosion: return 4;
        case backend::ItemCategory::Trail: return 5;
        case backend::ItemCategory::Topper: return 6;
        case backend::ItemCategory::Antenna: return 7;
        case backend::ItemCategory::Banner: return 8;
        case backend::ItemCategory::AvatarBorder: return 9;
        case backend::ItemCategory::PaintFinish: return 10;
        case backend::ItemCategory::EngineAudio: return 11;
        case backend::ItemCategory::BoostAudio: return 12;
        case backend::ItemCategory::PlayerAnthem: return 13;
        default: return 20 + static_cast<int>(category);
    }
}

int BodyPriority(const backend::Item& item) {
    if (item.category != backend::ItemCategory::Body) return 1000;
    static const std::array<const char*, 16> familiar = {
        "octane", "fennec", "dominus", "breakout", "merc", "takumi",
        "road hog", "venom", "x-devil", "hotshot", "gizmo", "paladin",
        "backfire", "scarab", "aftershock", "masamune"};
    const std::string name = CatalogSortKey(item.name);
    for (size_t index = 0; index < familiar.size(); ++index)
        if (name == familiar[index]) return static_cast<int>(index);
    // Keep regular Rocket League bodies above licensed crossover cars.
    return item.licensed ? 500 : 100;
}

bool Matches(const backend::Item& item, const std::string& needle) {
    if (needle.empty()) {
        return true;
    }
    return Lower(item.name).find(needle) != std::string::npos ||
           Lower(item.series).find(needle) != std::string::npos;
}

icons::Icon FallbackIconFor(backend::ItemCategory category) {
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

ItemCardData MakeCardData(const backend::Item& item, PageContext& context, bool selected,
                          const backend::Paint* paint) {
    ItemCardData data;
    data.name = item.name.c_str();
    data.subtitle = backend::RarityLabel(item.rarity);
    data.accentRgb = backend::RarityColor(item.rarity);
    data.selected = selected;
    data.fallbackIcon = FallbackIconFor(item.category);
    if (!item.iconPath.empty()) {
        const platform::Texture texture = context.Image(item.iconPath);
        data.icon = texture.id;
        data.iconSize = texture.size;
    }
    if (paint != nullptr && !paint->none) {
        data.painted = true;
        data.paintRgb = paint->rgb;
    }
    return data;
}

}  // namespace

// ---------------------------------------------------------------------------

void ItemSwappingPage::RebuildQuery(PageContext& context) {
    const app::ItemSwappingState& s = context.state->itemSwapping;

    // A cheap signature of the query; the result list is only rebuilt when the
    // user actually changes something.
    char key[256];
    std::snprintf(key, sizeof(key), "%s|%d|%d|%d|%d|%d|%d|%s|%d|%zu", s.search.c_str(),
                  s.categoryTab, s.rarityFilter, s.sortIndex, s.paintableOnly ? 1 : 0,
                  s.hideLicensed ? 1 : 0, s.choosingReplacement ? 1 : 0,
                  s.selectedItemId.c_str(), s.ownedOnly ? 1 : 0, s.ownedProductIds.size());
    if (queryKey_ == key) {
        return;
    }
    queryKey_ = key;

    const std::vector<backend::Item>& items = context.services.items->All();
    const std::string needle = Lower(s.search);
    const std::unordered_set<int> owned(s.ownedProductIds.begin(), s.ownedProductIds.end());

    results_.clear();
    results_.reserve(items.size());
    for (int i = 0; i < static_cast<int>(items.size()); ++i) {
        const backend::Item& item = items[i];
        if (item.category == backend::ItemCategory::Currency ||
            item.category == backend::ItemCategory::PlayerTitle) continue;
        if (s.ownedOnly && !owned.contains(item.productId)) {
            continue;
        }
        if (s.choosingReplacement) {
            const backend::Item* target = context.services.items->Find(s.selectedItemId);
            if (target == nullptr || item.category != target->category)
                continue;
            // A body can be its own donor to recolour it in place (Fennec ->
            // Fennec + a paint). Every other slot needs a genuinely different
            // visual, so the identical item is still hidden there.
            if (item.id == target->id && target->category != backend::ItemCategory::Body)
                continue;
        }
        // Once an original is selected, compatibility is defined by its
        // category above. Do not carry browsing filters into replacement mode:
        // a Common original must still be able to find an Exotic replacement,
        // and a stale category tab must not hide otherwise compatible items.
        if (!s.choosingReplacement && s.categoryTab > 0 &&
            static_cast<int>(item.category) != s.categoryTab - 1) {
            continue;
        }
        if (!s.choosingReplacement && s.rarityFilter > 0 &&
            static_cast<int>(item.rarity) != s.rarityFilter - 1) {
            continue;
        }
        if (!s.choosingReplacement && s.paintableOnly && !item.paintable) {
            continue;
        }
        if (!Matches(item, needle)) {
            continue;
        }
        results_.push_back(i);
    }

    std::stable_sort(results_.begin(), results_.end(), [&](int a, int b) {
        const backend::Item& left = items[a];
        const backend::Item& right = items[b];
        switch (s.sortIndex) {
            case 1: return CatalogSortKey(left.name) > CatalogSortKey(right.name);
            case 2:
                if (left.rarity != right.rarity) {
                    return static_cast<int>(left.rarity) > static_cast<int>(right.rarity);
                }
                return CatalogSortKey(left.name) < CatalogSortKey(right.name);
            case 3:
                if (left.series != right.series) {
                    return left.series < right.series;
                }
                return CatalogSortKey(left.name) < CatalogSortKey(right.name);
            case 0:
            default: {
                const int leftCategory = DefaultCategoryPriority(left.category);
                const int rightCategory = DefaultCategoryPriority(right.category);
                if (leftCategory != rightCategory) return leftCategory < rightCategory;
                const int leftBody = BodyPriority(left);
                const int rightBody = BodyPriority(right);
                if (leftBody != rightBody) return leftBody < rightBody;
                if (left.licensed != right.licensed) return !left.licensed;
                return CatalogSortKey(left.name) < CatalogSortKey(right.name);
            }
        }
    });

}

void ItemSwappingPage::DrawToolbar(const ImRect& bounds, PageContext& context,
                                   const std::vector<std::string>* categoryLabels) {
    app::ItemSwappingState& s = context.state->itemSwapping;
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();

    const bool compactToolbar = bounds.GetWidth() < 840.0f * scale;
    ImRect row(bounds.Min.x, bounds.Min.y, bounds.Max.x, bounds.Min.y + m.controlMd);

    // Category picker leads the row when it cannot be a tab strip; giving it
    // its own row leaves a wide empty band under the toolbar.
    if (categoryLabels != nullptr) {
        const ImRect categoryBox = TakeLeft(row, std::round(200.0f * scale));
        row.Min.x += m.md;
        DropdownOptions options;
        std::vector<int> categoryValues{0};
        for (int category = 0; category < static_cast<int>(backend::ItemCategory::COUNT_); ++category) {
            if (category == static_cast<int>(backend::ItemCategory::PlayerTitle)) continue;
            categoryValues.push_back(category + 1);
        }
        const auto selected = std::find(categoryValues.begin(), categoryValues.end(), s.categoryTab);
        int visibleCategory = selected == categoryValues.end() ? 0 : static_cast<int>(selected - categoryValues.begin());
        if (Dropdown("##categoryPicker", categoryBox, *categoryLabels, visibleCategory, options)) {
            s.categoryTab = categoryValues[visibleCategory];
            if (s.categoryTab == static_cast<int>(backend::ItemCategory::Currency) + 1) {
                s.selectedItemId.clear(); s.replacementItemId.clear();
                s.choosingSpawn = false; s.choosingReplacement = false;
            }
            s.page = 0;
        }
    }

    // Narrow windows give search its own line; every filter stays available.
    ImRect searchBox = row;
    if (compactToolbar)
        row = ImRect(bounds.Min.x, bounds.Min.y + m.controlMd + m.md, bounds.Max.x, bounds.Max.y);

    // Laid out right to left so the search field absorbs the remaining space.
    static const std::vector<std::string> viewLabels = {"Grid", "List"};
    SegmentedOptions view;
    view.icons = {icons::Icon::Grid, icons::Icon::List};
    view.iconOnly = true;
    view.compact = true;
    const ImRect viewBox = TakeRight(row, std::round(72.0f * scale));
    SegmentedControl("##view", viewBox, viewLabels, s.viewMode, view);
    row.Max.x -= m.md;

    const ImRect rarityBox = TakeRight(row, std::round(150.0f * scale));
    DropdownOptions rarityOptions;
    Dropdown("##rarity", rarityBox, RarityFilters(), s.rarityFilter, rarityOptions);
    row.Max.x -= m.md;

    const ImRect ownedBox = TakeRight(row, std::round(158.0f * scale));
    ButtonOptions ownedOptions;
    ownedOptions.variant = s.ownedOnly ? ButtonVariant::Primary : ButtonVariant::Secondary;
    ownedOptions.disabled = detectingOwned_;
    const std::string ownedLabel = detectingOwned_
        ? "Reading inventory..."
        : s.ownedOnly ? "Owned only · " + std::to_string(s.ownedProductIds.size())
                      : "Show owned only";
    if (Button("##ownedItemsOnly", ownedBox, ownedLabel.c_str(), ownedOptions)) {
        if (s.ownedOnly) {
            s.ownedOnly = false;
            s.page = 0;
            queryKey_.clear();
        } else if (!s.ownedProductIds.empty()) {
            s.ownedOnly = true;
            s.page = 0;
            queryKey_.clear();
        } else if (!context.state->inventoryLaunchPromptSeen) {
            OpenModal("##ownedItemsPrompt");
        } else {
            StartOwnedScan(context);
        }
    }
    row.Max.x -= m.md;

    context.services.game->Refresh();

    SearchFieldOptions search;
    search.placeholder = "Search items and series";
    SearchField("##itemSearch", compactToolbar ? searchBox : row, s.search, search);
}

void ItemSwappingPage::StartOwnedScan(PageContext& context) {
    context.services.game->Refresh();
    if (context.services.game->Status().running) {
        PushToast(ToastTone::Warning, "Close Rocket League first",
                  "Reach the main menu, close the game, then click Show owned only to scan your inventory.");
        return;
    }
    detectingOwned_ = true;
    backend::IItemCatalog* catalog = context.services.items;
    ownedTask_ = std::async(std::launch::async, [catalog]() {
        std::string error;
        std::vector<int> ids = catalog->DetectOwnedProductIds(error);
        return std::make_pair(std::move(ids), std::move(error));
    });
}

void ItemSwappingPage::DrawOwnedPrompt(PageContext& context) {
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    ModalOptions options;
    options.title = "Show your owned items";
    options.description = "RocketSwap reads the inventory saved on this PC.";
    options.icon = icons::Icon::Package;
    options.width = std::round(500.0f * scale);
    const char* message = app::Tr("Launch Rocket League once, wait until the main menu appears, then close the game. Return here and scan your items.");
    const float messageHeight = draw::TextWrappedHeight(type::Role::Body, options.width - m.xxl * 2.0f, message);
    const ModalFrame frame = BeginModal("##ownedItemsPrompt", options, messageHeight, ButtonHeight(ButtonSize::Medium));
    if (!frame.open) return;
    draw::TextWrapped(ImGui::GetWindowDrawList(), type::Role::Body, frame.body.Min,
                     frame.body.GetWidth(), theme::C().textSecondary, message);
    ImRect actions = frame.footer;
    ButtonOptions launch; launch.variant = ButtonVariant::Primary;
    ButtonOptions scan; scan.variant = ButtonVariant::Secondary;
    const ImRect launchBox = TakeRight(actions, ButtonWidth("Go to Launch", launch));
    actions.Max.x -= m.md;
    const ImRect scanBox = TakeRight(actions, ButtonWidth("Scan now", scan));
    if (Button("##ownedItemsLaunch", launchBox, "Go to Launch", launch)) {
        context.state->inventoryLaunchPromptSeen = true;
        context.state->inventoryGameSeenRunning = false;
        scanAfterLaunch_ = true;
        CloseModal();
        context.state->Navigate(app::PageId::Launch);
    }
    if (Button("##ownedItemsScan", scanBox, "Scan now", scan)) {
        context.state->inventoryLaunchPromptSeen = true;
        CloseModal();
        StartOwnedScan(context);
    }
    EndModal(frame);
}

void ItemSwappingPage::SelectCatalogItem(const backend::Item& item, PageContext& context) {
    auto& s = context.state->itemSwapping;
    if (spawning_) return;
    if (s.choosingReplacement) {
        selectedSpawnIds_.clear();
        s.replacementItemId = item.id;
        s.search.clear(); s.page = 0; queryKey_.clear();
        return;
    }
    SelectSpawnItem(selectedSpawnIds_, s.selectedItemId, item.id, ImGui::GetIO().KeyCtrl);
    s.replacementItemId.clear();
    s.paintId = "none";
    s.choosingReplacement = false;
    s.choosingSpawn = false;
}

void ItemSwappingPage::DrawGrid(const ImRect& bounds, PageContext& context) {
    app::ItemSwappingState& s = context.state->itemSwapping;
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    const std::vector<backend::Item>& items = context.services.items->All();

    const int total = static_cast<int>(results_.size());
    const int pageCount = std::max(1, (total + kPageSize - 1) / kPageSize);
    s.page = std::clamp(s.page, 0, pageCount - 1);

    ImRect area = bounds;
    if (!s.choosingReplacement) {
        ImRect selectionBar = TakeTop(area, ButtonHeight(ButtonSize::Medium));
        ButtonOptions clear; clear.variant = ButtonVariant::Secondary;
        clear.disabled = spawning_;
        ButtonOptions spawn; spawn.variant = ButtonVariant::Primary;
        spawn.disabled = spawning_;
        if (!selectedSpawnIds_.empty()) {
            const ImRect spawnBox = TakeRight(selectionBar, std::round(180.0f * scale));
            selectionBar.Max.x -= m.md;
            const ImRect clearBox = TakeRight(selectionBar, std::round(80.0f * scale));
            selectionBar.Max.x -= m.md;
            const std::string label = spawningSelection_ ? "Spawning..."
                : "Spawn selected (" + std::to_string(selectedSpawnIds_.size()) + ")";
            if (Button("##spawnSelectedItems", spawnBox, label.c_str(), spawn)) {
                std::vector<backend::Item> selected;
                for (const auto& item : items)
                    if (item.productId > 0 && selectedSpawnIds_.contains(item.id)) selected.push_back(item);
                if (selected.empty()) {
                    PushToast(ToastTone::Error, "Cannot spawn selection", "These items have no usable product IDs.");
                } else {
                    spawning_ = true; spawningSelection_ = true;
                    spawningEverything_ = false; spawningAllPaints_ = false;
                    auto* loadouts = context.services.loadouts;
                    spawnTask_ = std::async(std::launch::async, [loadouts, selected = std::move(selected)] {
                        try {
                            std::size_t added = 0, skipped = 0;
                            // A partial selection must not run full-catalogue checks.
                            if (!backend::SpawnSelectedItems(*loadouts, selected, added, skipped))
                                return std::make_pair(false, loadouts->LastError());
                            return std::make_pair(true, "Added " + std::to_string(added) +
                                " items; skipped " + std::to_string(skipped) + " already present.");
                        } catch (const std::exception& error) {
                            return std::make_pair(false, std::string(error.what()));
                        } catch (...) {
                            return std::make_pair(false, std::string("The selected items could not be spawned."));
                        }
                    });
                }
            }
            if (Button("##clearSpawnSelection", clearBox, "Clear", clear)) selectedSpawnIds_.clear();
        }
        draw::TextIn(ImGui::GetWindowDrawList(), type::Role::Caption, selectionBar,
                     theme::C().textSecondary, selectedSpawnIds_.empty()
                         ? "Ctrl + click to select multiple items."
                         : "Ctrl + click to adjust. Spawns unpainted.", draw::Align::Left);
        SkipTop(area, m.md);
    }

    const ImRect footer = TakeBottom(area, PaginationHeight() + m.xl);

    ImGui::SetCursorScreenPos(area.Min);
    ScrollAreaOptions scrollOptions;
    scrollOptions.showScrolledDivider = true;
    scrollOptions.fadeEdges = true;
    if (BeginScrollArea("##itemScroll", area.GetSize(), scrollOptions)) {
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float width = area.GetWidth() - m.xl;  // room for the scrollbar

        if (total == 0) {
            EmptyStateOptions empty;
            empty.icon = icons::Icon::Search;
            empty.title = "No items match those filters";
            empty.description =
                "Try a different search term, or clear the rarity filter to widen the results.";
            empty.actionLabel = "Clear filters";
            const ImRect box(origin.x, origin.y, origin.x + width,
                             origin.y + std::max(area.GetHeight() - m.x4l, 240.0f * scale));
            if (EmptyState("##itemsEmpty", box, empty)) {
                s.search.clear();
                s.rarityFilter = 0;
                s.paintableOnly = false;
                s.hideLicensed = false;
                s.ownedOnly = false;
                s.page = 0;
                queryKey_.clear();
            }
            ReserveSpace(ImVec2(width, box.GetHeight()));
        } else if (s.viewMode == 0) {
            const GridSpec grid =
                ComputeGrid(width, std::round(148.0f * scale), m.lg, 2, 12);
            const float cellHeight = ItemCardHeight(grid.cellWidth);

            const int first = s.page * kPageSize;
            const int last = std::min(total, first + kPageSize);
            const int visibleCount = last - first;
            const int rows = (visibleCount + grid.columns - 1) / grid.columns;

            for (int i = 0; i < visibleCount; ++i) {
                const int column = i % grid.columns;
                const int row = i / grid.columns;
                const ImRect cell(origin.x + (grid.cellWidth + grid.gap) * column,
                                  origin.y + (cellHeight + grid.gap) * row,
                                  origin.x + (grid.cellWidth + grid.gap) * column +
                                      grid.cellWidth,
                                  origin.y + (cellHeight + grid.gap) * row + cellHeight);
                // Off-screen rows cost nothing beyond this test.
                if (!InView(cell)) {
                    continue;
                }
                const backend::Item& item = items[results_[first + i]];
                const bool selected = s.selectedItemId == item.id || selectedSpawnIds_.contains(item.id);
                const backend::Paint* paint =
                    selected ? context.services.items->FindPaint(s.paintId) : nullptr;

                char id[64];
                std::snprintf(id, sizeof(id), "##card%d", first + i);
                const ItemCardResult result =
                    ItemCard(id, cell, MakeCardData(item, context, selected, paint));
                if (result.clicked) SelectCatalogItem(item, context);
                if (result.doubleClicked && !ImGui::GetIO().KeyCtrl && selectedSpawnIds_.empty()) {
                    pickerOpen_ = true;
                }
            }
            ReserveSpace(ImVec2(width, (cellHeight + grid.gap) * rows));
        } else {
            const float rowHeight = std::round(58.0f * scale);
            const int first = s.page * kPageSize;
            const int last = std::min(total, first + kPageSize);

            for (int i = first; i < last; ++i) {
                const ImRect row(origin.x, origin.y + (rowHeight + 2.0f) * (i - first),
                                 origin.x + width,
                                 origin.y + (rowHeight + 2.0f) * (i - first) + rowHeight);
                if (!InView(row)) {
                    continue;
                }
                const backend::Item& item = items[results_[i]];
                const bool selected = s.selectedItemId == item.id || selectedSpawnIds_.contains(item.id);
                const backend::Paint* paint =
                    selected ? context.services.items->FindPaint(s.paintId) : nullptr;

                char id[64];
                std::snprintf(id, sizeof(id), "##row%d", i);
                if (ItemRow(id, row, MakeCardData(item, context, selected, paint),
                            item.series.c_str())
                        .clicked) {
                    SelectCatalogItem(item, context);
                }
            }
            ReserveSpace(ImVec2(width, (rowHeight + 2.0f) * (last - first)));
        }
        ReserveSpace(ImVec2(width, m.xl));
    }
    EndScrollArea();

    // Opaque band so scrolled cards pass behind the pager rather than through it.
    ImDrawList* dl = ImGui::GetWindowDrawList();
    draw::Rect(dl, footer, theme::C().canvas);
    draw::HDivider(dl, footer.Min.x, footer.Max.x, footer.Min.y, theme::C().borderSubtle);
    Pagination("##itemPages", ImRect(footer.Min.x, footer.Min.y + m.xl, footer.Max.x, footer.Max.y),
               s.page, kPageSize, total, "items");
}

void ItemSwappingPage::DrawDetail(const ImRect& bounds, PageContext& context) {
    app::ItemSwappingState& s = context.state->itemSwapping;
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();

    Surface(bounds, SurfaceLevel::Raised, m.radiusSm);
    const backend::Item* item =
        s.selectedItemId.empty() ? nullptr : context.services.items->Find(s.selectedItemId);

    if (item == nullptr) {
        EmptyStateOptions empty;
        empty.icon = icons::Icon::Cube;
        empty.title = "No item selected";
        empty.description =
            "Choose an item from the catalogue to set what it is replaced with in game.";
        empty.compact = true;
        EmptyState("##detailEmpty", bounds, empty);
        return;
    }

    ImGui::SetCursorScreenPos(bounds.Min);
    if (!BeginScrollArea("##detailScroll", bounds.GetSize())) {
        EndScrollArea();
        return;
    }
    // Must be fetched inside the scroll region: a scroll area is its own ImGui
    // window with its own draw list and clip rectangle.
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImRect area(origin.x + m.xxl, origin.y + m.xxl, origin.x + bounds.GetWidth() - m.xxl,
                origin.y + 1.0e5f);

    // --- preview -----------------------------------------------------------
    {
        // Edge to edge, matching the grid tiles. The source art is an opaque
        // dark square, so a centred image inside a well reads as a black hole.
        const float size = area.GetWidth();
        const ImRect preview(area.Min.x, area.Min.y, area.Max.x, area.Min.y + size);

        const platform::Texture texture = context.Image(item->iconPath);
        if (texture.valid()) {
            draw::ImageCover(dl, texture.id, texture.size, preview, m.radiusMd);
        } else {
            draw::Rect(dl, preview, c.surfaceInset, m.radiusMd);
            icons::DrawCentered(dl, FallbackIconFor(item->category), preview.GetCenter(),
                                size * 0.26f, c.textDisabled);
        }
        draw::RectOutline(dl, preview, c.borderSubtle, m.radiusMd);
        SkipTop(area, size + m.xxl);
    }

    // --- identity ----------------------------------------------------------
    {
        const ImRect nameBox = TakeTop(area, type::LineHeight(type::Role::SectionTitle));
        draw::TextIn(dl, type::Role::SectionTitle, nameBox, c.textPrimary, item->name.c_str(),
                     draw::Align::Left, false);
        SkipTop(area, m.sm);

        const ImRect badges = TakeTop(area, BadgeHeight());
        BadgeOptions rarity;
        rarity.tone = BadgeTone::Custom;
        rarity.rgb = backend::RarityColor(item->rarity);
        rarity.dot = true;
        float x = badges.Min.x + StatusBadge(badges.Min, backend::RarityLabel(item->rarity),
                                             rarity) +
                  m.sm;
        if (item->licensed) {
            BadgeOptions licensed;
            licensed.tone = BadgeTone::Warning;
            StatusBadge(ImVec2(x, badges.Min.y), "Licensed", licensed);
        } else if (item->paintable) {
            BadgeOptions paintable;
            paintable.tone = BadgeTone::Neutral;
            StatusBadge(ImVec2(x, badges.Min.y), "Paintable", paintable);
        }
        SkipTop(area, m.xl);

        // The catalogue carries the source package name here, not a marketing
        // series, so the label says what the value actually is.
        const ImRect seriesRow = TakeTop(area, type::LineHeight(type::Role::Body) + m.sm);
        KeyValue(seriesRow, "Asset", item->series.c_str());
        const ImRect categoryRow = TakeTop(area, type::LineHeight(type::Role::Body) + m.sm);
        KeyValue(categoryRow, "Category", backend::CategoryLabel(item->category));
        SkipTop(area, m.xl);
    }

    draw::HDivider(dl, area.Min.x, area.Max.x, area.Min.y, c.borderSubtle);
    SkipTop(area, m.xl);

    // --- replacement -------------------------------------------------------
    {
        const ImRect heading = TakeTop(area, type::LineHeight(type::Role::Overline) + m.md);
        draw::Text(dl, type::Role::Overline, heading.Min, c.textTertiary, "Replace with");

        const backend::Item* replacement =
            s.replacementItemId.empty() ? nullptr
                                        : context.services.items->Find(s.replacementItemId);
        const ImRect slot = TakeTop(area, std::round(64.0f * scale));

        if (replacement == nullptr) {
            const Interaction pick = Interactive("##pickSlot", slot);
            draw::Rect(dl, slot, theme::WithAlpha(c.surfaceHover, pick.hover * 0.7f),
                       m.radiusMd);
            // Dashed-looking empty slot: a hairline well with a plus glyph.
            draw::RectOutline(dl, slot, theme::Mix(c.border, c.accentBorder, pick.hover),
                              m.radiusMd);
            ImRect inner = Inset(slot, m.lg, 0.0f);
            icons::DrawCentered(dl, icons::Icon::Plus,
                                ImVec2(inner.Min.x + m.iconMd * 0.5f, slot.GetCenter().y),
                                m.iconMd, theme::Mix(c.textTertiary, c.accent, pick.hover));
            inner.Min.x += m.iconMd + m.lg;
            draw::TextIn(dl, type::Role::Body, inner,
                         theme::Mix(c.textSecondary, c.textPrimary, pick.hover),
                         "Choose a replacement item", draw::Align::Left);
            if (pick.pressed) {
                pickerOpen_ = true;
            }
        } else {
            ItemCardData data = MakeCardData(*replacement, context, false, nullptr);
            const ItemCardResult result = ItemRow("##replacement", slot, data, "Change");
            draw::RectOutline(dl, slot, c.border, m.radiusMd);
            if (result.clicked) {
                pickerOpen_ = true;
            }
        }
        SkipTop(area, m.xl);
    }

    // --- paint -------------------------------------------------------------
    {
        const bool paintable = item->paintable;
        const ImRect heading = TakeTop(area, type::LineHeight(type::Role::Overline) + m.md);
        draw::Text(dl, type::Role::Overline, heading.Min,
                   paintable ? c.textTertiary : c.textDisabled, "Paint");

        if (!paintable) {
            const ImRect note = TakeTop(area, type::LineHeight(type::Role::Secondary));
            draw::TextIn(dl, type::Role::Secondary, note, c.textDisabled,
                         "This item cannot be painted.", draw::Align::Left);
            SkipTop(area, m.xl);
        } else {
            const std::vector<backend::Paint>& paints = context.services.items->Paints();
            const float swatch = std::round(30.0f * scale);
            const GridSpec grid = ComputeGrid(area.GetWidth(), swatch, m.sm, 4, 8);
            const int rows =
                (static_cast<int>(paints.size()) + grid.columns - 1) / grid.columns;

            for (size_t i = 0; i < paints.size(); ++i) {
                const backend::Paint& paint = paints[i];
                const int column = static_cast<int>(i) % grid.columns;
                const int row = static_cast<int>(i) / grid.columns;
                const ImRect box(area.Min.x + (grid.cellWidth + grid.gap) * column, area.Min.y +
                                     (swatch + grid.gap) * row,
                                 area.Min.x + (grid.cellWidth + grid.gap) * column +
                                     grid.cellWidth,
                                 area.Min.y + (swatch + grid.gap) * row + swatch);

                char id[48];
                std::snprintf(id, sizeof(id), "##paint%zu", i);
                const Interaction state = Interactive(id, Snap(box));
                const bool selected = s.paintId == paint.id;

                const ImRect inner = Inset(Snap(box), 3.0f);
                if (paint.none) {
                    draw::Rect(dl, inner, c.surfaceInset, m.radiusSm);
                    draw::RectOutline(dl, inner, c.borderStrong, m.radiusSm);
                    icons::DrawCentered(dl, icons::Icon::Close, inner.GetCenter(), m.iconSm,
                                        c.textTertiary);
                } else {
                    draw::Rect(dl, inner, theme::Hex(paint.rgb), m.radiusSm);
                    draw::RectOutline(dl, inner, theme::WithAlpha(theme::Hex(0xFFFFFF), 0.14f),
                                      m.radiusSm);
                }
                if (selected || state.hover > 0.01f) {
                    draw::RectOutline(
                        dl, Snap(box),
                        theme::WithAlpha(c.accent, selected ? 1.0f : state.hover * 0.6f),
                        m.radiusSm + 2.0f, std::max(1.0f, 1.6f * scale));
                }
                Tooltip(state, paint.name.c_str());
                if (state.pressed) {
                    s.paintId = paint.id;
                }
            }
            SkipTop(area, (swatch + grid.gap) * rows + m.lg);
        }
    }

    // --- actions -----------------------------------------------------------
    {
        draw::HDivider(dl, area.Min.x, area.Max.x, area.Min.y, c.borderSubtle);
        SkipTop(area, m.xl);

        const ImRect actions = TakeTop(area, ButtonHeight(ButtonSize::Medium));
        ImRect right = actions;
        const ImRect clearBox = TakeRight(right, std::round(84.0f * scale));
        right.Max.x -= m.md;

        ButtonOptions apply;
        apply.variant = ButtonVariant::Primary;
        apply.disabled = s.replacementItemId.empty();
        if (Button("##applySwap", right, "Apply swap", apply)) {
            const backend::Item* donor = context.services.items->Find(s.replacementItemId);
            const backend::Paint* paint = context.services.items->FindPaint(s.paintId);
            if (donor == nullptr || paint == nullptr) {
                LogError("Swapper", "The selected item or paint could not be found in the catalog.");
                PushToast(ToastTone::Error, "Swap failed", "The selected item or paint is unavailable.");
            } else if (context.services.swaps->Apply(*item, *donor, *paint)) {
                LogInfo("Swapper", "Applied " + donor->name + " over " + item->name + ".");
                PushToast(ToastTone::Success, "Swap applied",
                          "The verified redirect is active. Start Rocket League to see it locally.");
                successUntil_ = ImGui::GetTime() + 1.35;
            } else {
                LogError("Swapper", context.services.swaps->LastError());
                PushToast(ToastTone::Error, "Swap blocked",
                          context.services.swaps->LastError().c_str());
            }
        }

        ButtonOptions clear;
        clear.variant = ButtonVariant::Ghost;
        if (Button("##clearSwap", clearBox, "Reset", clear)) {
            s.replacementItemId.clear();
            s.paintId = "none";
        }
        SkipTop(area, m.xxl);
    }

    ReserveTo(area.Min.y);
    EndScrollArea();
}

void ItemSwappingPage::DrawReplacementPicker(PageContext& context) {
    app::ItemSwappingState& s = context.state->itemSwapping;
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();

    if (pickerOpen_) {
        OpenModal("Choose replacement");
        pickerOpen_ = false;
        pickerSearch_.clear();
    }

    ModalOptions options;
    options.title = "Choose a replacement";
    options.description =
        "The selected item will be rendered using the artwork of whichever item you pick here.";
    options.icon = icons::Icon::Swap;
    options.width = std::round(560.0f * scale);

    const float listHeight = std::round(320.0f * scale);
    const float bodyHeight = SearchFieldHeight() + m.lg + listHeight;
    const ModalFrame frame =
        BeginModal("Choose replacement", options, bodyHeight, ButtonHeight(ButtonSize::Medium));
    if (frame.open) {
        ImRect body = frame.body;
        const ImRect searchBox = TakeTop(body, SearchFieldHeight());
        SkipTop(body, m.lg);

        SearchFieldOptions search;
        search.placeholder = "Search all items";
        SearchField("##pickerSearch", searchBox, pickerSearch_, search);

        const std::vector<backend::Item>& items = context.services.items->All();
        const std::string needle = Lower(pickerSearch_);

        const backend::Item* selected = context.services.items->Find(s.selectedItemId);
        std::vector<int> matches;
        matches.reserve(items.size());
        for (int i = 0; i < static_cast<int>(items.size()); ++i) {
            // Only same-category items make sense as a replacement.
            if (selected != nullptr && items[i].category != selected->category) {
                continue;
            }
            if (Matches(items[i], needle)) {
                matches.push_back(i);
            }
        }

        ImGui::SetCursorScreenPos(body.Min);
        if (BeginScrollArea("##pickerList", ImVec2(body.GetWidth(), listHeight))) {
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            const float rowHeight = std::round(54.0f * scale);
            const float width = body.GetWidth() - m.xl;

            if (matches.empty()) {
                EmptyStateOptions empty;
                empty.icon = icons::Icon::Search;
                empty.title = "No matching items";
                empty.compact = true;
                EmptyState("##pickerEmpty",
                           ImRect(origin.x, origin.y, origin.x + width, origin.y + listHeight),
                           empty);
                ReserveSpace(ImVec2(width, listHeight));
            } else {
                for (size_t i = 0; i < matches.size(); ++i) {
                    const ImRect row(origin.x, origin.y + (rowHeight + 2.0f) * i,
                                     origin.x + width,
                                     origin.y + (rowHeight + 2.0f) * i + rowHeight);
                    if (!InView(row)) {
                        continue;
                    }
                    const backend::Item& item = items[matches[i]];
                    char id[64];
                    std::snprintf(id, sizeof(id), "##pick%zu", i);
                    ItemCardData data = MakeCardData(item, context, false, nullptr);
                    data.selected = s.replacementItemId == item.id;
                    if (ItemRow(id, row, data, item.series.c_str()).clicked) {
                        s.replacementItemId = item.id;
                        CloseModal();
                    }
                }
                ReserveSpace(ImVec2(width, (rowHeight + 2.0f) * matches.size()));
            }
        }
        EndScrollArea();

        ButtonOptions cancel;
        cancel.variant = ButtonVariant::Secondary;
        const float width = ButtonWidth("Cancel", cancel);
        if (Button("##pickerCancel",
                   ImRect(frame.footer.Max.x - width, frame.footer.Min.y, frame.footer.Max.x,
                          frame.footer.Max.y),
                   "Cancel", cancel)) {
            CloseModal();
        }
    }
    EndModal(frame);
}

// ---------------------------------------------------------------------------

#if 0
#if 0
void ItemSwappingPage::Draw(const ImRect& content, PageContext& context) {
    app::ItemSwappingState& s = context.state->itemSwapping;

    // Never retain a stale or imported pair whose inventory slots differ.
    // The catalogue filter and the swap engine enforce this too, but clearing
    // it here keeps the UI itself truthful before the user reaches Apply.
    const backend::Item* savedOriginal = context.services.items->Find(s.selectedItemId);
    const backend::Item* savedReplacement = context.services.items->Find(s.replacementItemId);
    if (savedOriginal && savedReplacement && savedOriginal->category != savedReplacement->category) {
        s.replacementItemId.clear();
        s.paintId = "none";
        s.choosingReplacement = true;
        s.search.clear();
        s.page = 0;
        queryKey_.clear();
        reviewedReplacementId_.clear();
        swapClickReady_ = false;
    }
    if (applying_ && applyTask_.valid() &&
        applyTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const auto result = applyTask_.get(); applying_ = false;
        if (result.first) {
            s.selectedItemId.clear(); s.replacementItemId.clear(); s.paintId = "none";
            s.choosingReplacement = false; s.search.clear(); s.page = 0; queryKey_.clear();
            successUntil_ = ImGui::GetTime() + 2.0;
            LogInfo("Swapper", "Painted item swap completed successfully.");
            PushToast(ToastTone::Success, "Swap completed", "The painted item swap was applied and added to Equip Items.");
        } else {
            LogError("Swapper", result.second);
            PushToast(ToastTone::Error, "Swap failed", result.second.c_str());
        }
    }
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();

    RebuildQuery(context);

    ImRect area = PageContentRect(content, theme::M().pageWideMaxWidth);
    const float width = area.GetWidth();

    // --- header -----------------------------------------------------------
    {
        const std::vector<PageAction> actions;
        const ImRect header =
            TakeTop(area, PageHeaderHeight(app::PageDescription(app::PageId::ItemSwapping), width));
        PageHeader(header, "Item Swapping",
                   "Choose an original item, then choose the image that replaces it.", actions);
    }

    // A stable two-slot chooser replaces the old second-page/detail-rail flow.
    {
        const backend::Item* original = context.services.items->Find(s.selectedItemId);
        const backend::Item* replacement = context.services.items->Find(s.replacementItemId);
        const float h = std::round(112.0f * scale);
        ImRect tray = TakeTop(area, h);
        Surface(tray);
        ImRect inner = Inset(tray, m.xl, m.md);
        const float actionW = std::round(150.0f * scale);
        ImRect action = TakeRight(inner, actionW);
        inner.Max.x -= m.xl;
        const float gap = m.x4l;
        const float slotW = (inner.GetWidth() - gap) * 0.5f;
        ImRect left(inner.Min, ImVec2(inner.Min.x + slotW, inner.Max.y));
        ImRect right(ImVec2(left.Max.x + gap, inner.Min.y), inner.Max);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        auto slot = [&](const char* id, const ImRect& box, const backend::Item* item,
                        const char* label, bool replacementSlot) {
            const Interaction hit = Interactive(id, box);
            const bool active = s.choosingReplacement == replacementSlot;
            draw::Rect(dl, box, hit.hover > 0.01f ? c.surfaceHover : c.surfaceInset, m.radiusMd);
            draw::RectOutline(dl, box, active ? c.accent : item ? c.accentBorder : c.border, m.radiusMd,
                              active ? 1.5f : 1.0f);
            ImRect art(box.Min.x + m.sm, box.Min.y + m.sm, box.Min.x + box.GetHeight() - m.sm,
                       box.Max.y - m.sm);
            if (item) {
                const auto tex = context.Image(item->iconPath);
                if (tex.valid()) draw::ImageCover(dl, tex.id, tex.size, art, m.radiusSm);
            } else icons::DrawCentered(dl, icons::Icon::Plus, art.GetCenter(), m.iconLg, c.textDisabled);
            ImRect text(box.Min.x + box.GetHeight() + m.sm, box.Min.y, box.Max.x - m.md, box.Max.y);
            draw::Text(dl, type::Role::Overline, ImVec2(text.Min.x, text.Min.y + m.lg), c.textTertiary, label);
            draw::Text(dl, type::Role::BodyStrong, ImVec2(text.Min.x, text.Min.y + m.lg + type::LineHeight(type::Role::Overline) + m.xs),
                       item ? c.textPrimary : c.textDisabled, item ? item->name.c_str() : "Choose below");
            if (hit.pressed) {
                if (!replacementSlot || original != nullptr) {
                    s.choosingReplacement = replacementSlot; s.search.clear(); s.page = 0; queryKey_.clear();
                }
            }
        };
        slot("##originalSlot", left, original, "Original", false);
        slot("##replacementSlot", right, replacement, "Replacement", true);
        icons::DrawCentered(dl, icons::Icon::ArrowRight,
                            ImVec2(left.Max.x + gap * 0.5f, inner.GetCenter().y), m.iconMd, c.accent);
        ButtonOptions apply; apply.variant = ButtonVariant::Primary;
        apply.disabled = original == nullptr || replacement == nullptr;
        ImRect applyBox = TakeBottom(action, ButtonHeight(apply.size));
        if (Button("##quickApplySwap", applyBox, "Apply swap", apply)) {
            const backend::Paint* paint = context.services.items->FindPaint(s.paintId);
            if (paint && context.services.swaps->Apply(*original, *replacement, *paint))
                PushToast(ToastTone::Success, "Swap applied", "The replacement is ready for Rocket League.");
            else PushToast(ToastTone::Error, "Swap failed", context.services.swaps->LastError().c_str());
        }
        action.Max.y = applyBox.Min.y - m.sm;
        ButtonOptions clear; clear.variant = ButtonVariant::Ghost;
        if (Button("##clearSwapPair", TakeBottom(action, ButtonHeight(clear.size)), "Clear selection", clear)) {
            s.selectedItemId.clear(); s.replacementItemId.clear(); s.paintId = "none";
            s.choosingReplacement = false; s.search.clear(); s.page = 0; queryKey_.clear();
        }
        SkipTop(area, m.xl);
    }

    // Paint remains part of the main flow instead of being hidden in a detail rail.
    {
        const backend::Item* original = context.services.items->Find(s.selectedItemId);
        const std::vector<backend::Paint>& paints = context.services.items->Paints();
        std::vector<std::string> labels; int selectedPaint = 0;
        for (size_t i = 0; i < paints.size(); ++i) {
            labels.push_back(paints[i].name);
            if (paints[i].id == s.paintId) selectedPaint = static_cast<int>(i);
        }
        ImRect paintRow = TakeTop(area, SearchFieldHeight());
        const float labelWidth = std::round(180.0f * scale);
        draw::TextIn(ImGui::GetWindowDrawList(), type::Role::BodyStrong,
                     TakeLeft(paintRow, labelWidth),
                     original && original->paintable ? c.textPrimary : c.textDisabled,
                     "Paint colour", draw::Align::Left);
        DropdownOptions options; options.leadingIcon = icons::Icon::Palette;
        if (original && original->paintable) {
            if (Dropdown("##mainPaint", TakeLeft(paintRow, std::round(240.0f * scale)),
                         labels, selectedPaint, options)) s.paintId = paints[static_cast<size_t>(selectedPaint)].id;
        } else {
            draw::TextIn(ImGui::GetWindowDrawList(), type::Role::Secondary, paintRow,
                         c.textDisabled, original ? "This item cannot be painted" : "Choose an original item first",
                         draw::Align::Left);
            s.paintId = "none";
        }
        SkipTop(area, m.xl);
    }

    // --- categories -------------------------------------------------------
    // Decided before the toolbar is drawn: a tab strip gets its own row, a
    // dropdown folds into the toolbar instead of stranding one control on a
    // line of its own.
    std::vector<TabItem> tabs;
    {
        tabs.push_back({"All", static_cast<int>(context.services.items->All().size())});
        std::array<int, static_cast<size_t>(backend::ItemCategory::COUNT_)> counts{};
        for (const backend::Item& item : context.services.items->All()) {
            ++counts[static_cast<size_t>(item.category)];
        }
        for (size_t i = 0; i < counts.size(); ++i) {
            tabs.push_back({backend::CategoryLabel(static_cast<backend::ItemCategory>(i)),
                            counts[i]});
        }
        if (TabsWidth(tabs) > width) {
            for (TabItem& tab : tabs) {
                tab.count = -1;  // counters first, then the whole strip
            }
        }
    }
    const bool useTabs = TabsWidth(tabs) <= width;

    std::vector<std::string> categoryLabels;
    if (!useTabs) {
        categoryLabels.reserve(tabs.size());
        for (const TabItem& tab : tabs) {
            categoryLabels.push_back(tab.label);
        }
    }

    // --- toolbar ----------------------------------------------------------
    {
        const float toolbarHeight = width < 840.0f * scale ? m.controlMd * 2.0f + m.md : SearchFieldHeight();
        const ImRect toolbar = TakeTop(area, toolbarHeight);
        DrawToolbar(toolbar, context, useTabs ? nullptr : &categoryLabels);
        SkipTop(area, m.xl);
    }

    if (useTabs) {
        const ImRect tabsRow = TakeTop(area, TabsHeight());
        if (Tabs("##categories", tabsRow, tabs, s.categoryTab)) {
            s.page = 0;
        }
        SkipTop(area, m.xl);
    }

    // --- catalogue + detail -----------------------------------------------
    {
        area.Max.y = content.Max.y - m.pagePadY;
        DrawGrid(area, context);
    }

    DrawReplacementPicker(context);

}
#endif

void ItemSwappingPage::Draw(const ImRect& content, PageContext& context) {
    app::ItemSwappingState& s = context.state->itemSwapping;

    // The swap engine runs off the render thread because rebuilding painted
    // body and decal packages can take a while.  Consume the result here in
    // the active UI implementation; the previous completion check lived in a
    // disabled legacy Draw block, leaving the button on "Applying..." even
    // after the helper had exited.
    if (applying_ && applyTask_.valid() &&
        applyTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const auto result = applyTask_.get();
        applying_ = false;
        if (result.first) {
            s.selectedItemId.clear();
            s.replacementItemId.clear();
            s.paintId = "none";
            s.choosingReplacement = false;
            s.choosingSpawn = false;
            s.search.clear();
            s.page = 0;
            queryKey_.clear();
            successUntil_ = ImGui::GetTime() + 2.0;
            LogInfo("Swapper", "Painted item swap completed successfully.");
            PushToast(ToastTone::Success, "Swap completed",
                      "The painted item swap was applied and added to Equip Items.");
        } else {
            LogError("Swapper", result.second);
            PushToast(ToastTone::Error, "Swap failed",
                      result.second.empty() ? "The swap engine rejected the operation."
                                            : result.second.c_str());
        }
    }

    if (spawning_ && spawnTask_.valid() &&
        spawnTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const auto result = spawnTask_.get();
        spawning_ = false;
        const bool spawnedAllPaints = spawningAllPaints_;
        spawningAllPaints_ = false;
        if (result.first) {
            s.selectedItemId.clear();
            s.replacementItemId.clear();
            s.paintId = "none";
            s.choosingReplacement = false;
            s.choosingSpawn = false;
            s.search.clear();
            s.page = 0;
            queryKey_.clear();
            PushToast(ToastTone::Success, spawnedAllPaints ? "All paints spawned" : "Item spawned",
                      result.second.empty()
                          ? "Item added to your local inventory."
                          : result.second.c_str());
        } else {
            PushToast(ToastTone::Error, "Spawn failed",
                      result.second.empty() ? "The local inventory helper rejected the item."
                                            : result.second.c_str());
        }
    }

    if (detectingOwned_ && ownedTask_.valid() &&
        ownedTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto result = ownedTask_.get();
        detectingOwned_ = false;
        if (!result.first.empty()) {
            s.ownedProductIds = std::move(result.first);
            s.ownedOnly = true;
            s.page = 0;
            queryKey_.clear();
            const std::string detail = std::to_string(s.ownedProductIds.size()) +
                                       " owned products were found in the local save.";
            PushToast(ToastTone::Success, "Owned items loaded", detail.c_str());
        } else {
            s.ownedOnly = false;
            s.ownedProductIds.clear();
            PushToast(ToastTone::Warning, "Owned items unavailable",
                      result.second.empty() ? "No owned catalogue items were found."
                                            : result.second.c_str());
        }
    }

    const auto& c = theme::C(); const auto& m = theme::M(); const float scale = theme::Active().scale();
    RebuildQuery(context);
    ImRect area = PageContentRect(content, theme::M().pageWideMaxWidth); const float width = area.GetWidth();
    PageHeader(TakeTop(area, PageHeaderHeight(app::PageDescription(app::PageId::ItemSwapping), width)),
               "Item Swapping", "Build a visual replacement, then browse the catalogue below.");

    const backend::Item* original = context.services.items->Find(s.selectedItemId);
    const backend::Item* replacement = context.services.items->Find(s.replacementItemId);
    const float workspaceH = std::round(196.0f * scale);
    ImRect workspace = TakeTop(area, workspaceH); Surface(workspace);
    ImRect canvas = Inset(workspace, m.x3l, m.xl);
    ImRect commandBar = TakeBottom(canvas, std::round(52.0f * scale));
    canvas.Max.y -= m.xl;
    const float centerW = std::round(72.0f * scale);
    const float cardW = (canvas.GetWidth() - centerW) * 0.5f;
    ImRect source(canvas.Min, ImVec2(canvas.Min.x + cardW, canvas.Max.y));
    ImRect target(ImVec2(source.Max.x + centerW, canvas.Min.y), canvas.Max);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    auto selectionCard = [&](const char* id, const ImRect& box, const backend::Item* item,
                             const char* eyebrow, bool replacementSlot) {
        const Interaction hit = Interactive(id, box);
        const bool active = s.choosingReplacement == replacementSlot;
        draw::Rect(dl, box, active ? c.accentSubtle : hit.hover > 0.01f ? c.surfaceHover : c.surfaceInset, m.radiusLg);
        draw::RectOutline(dl, box, active ? c.accent : c.border, m.radiusLg, active ? 2.0f : 1.0f);
        const float artSize = box.GetHeight() - m.xl * 2.0f;
        ImRect art(box.Min.x + m.xl, box.Min.y + m.xl, box.Min.x + m.xl + artSize, box.Max.y - m.xl);
        draw::Rect(dl, art, c.canvasDeep, m.radiusMd);
        if (item) { const auto texture = context.Image(item->iconPath); if (texture.valid()) draw::ImageCover(dl, texture.id, texture.size, art, m.radiusMd); }
        else icons::DrawCentered(dl, icons::Icon::Plus, art.GetCenter(), std::round(28.0f * scale), active ? c.accent : c.textDisabled);
        const float textX = art.Max.x + m.xl;
        draw::Text(dl, type::Role::Overline, ImVec2(textX, box.Min.y + m.x3l), active ? c.accent : c.textTertiary, eyebrow);
        draw::TextWrapped(dl, type::Role::SectionTitle,
                          ImVec2(textX, box.Min.y + m.x3l + type::LineHeight(type::Role::Overline) + m.lg),
                          box.Max.x - textX - m.xl, item ? c.textPrimary : c.textDisabled,
                          item ? item->name.c_str() : "Select from the catalogue");
        if (item) draw::Text(dl, type::Role::Caption,
                            ImVec2(textX, box.Max.y - m.x3l - type::LineHeight(type::Role::Caption)),
                            c.textTertiary, backend::CategoryLabel(item->category));
        if (hit.pressed && (!replacementSlot || original)) {
            s.choosingReplacement = replacementSlot; s.search.clear(); s.page = 0; queryKey_.clear();
        }
    };
    selectionCard("##newSource", source, original, "ORIGINAL ITEM", false);
    selectionCard("##newTarget", target, replacement, "REPLACEMENT VISUAL", true);
    const ImVec2 arrowCenter(source.Max.x + centerW * 0.5f, canvas.GetCenter().y);
    dl->AddCircleFilled(arrowCenter, std::round(22.0f * scale), c.accentSubtle, 32);
    icons::DrawCentered(dl, icons::Icon::ArrowRight, arrowCenter, m.iconLg, c.accent);

    const std::vector<backend::Paint>& paints = context.services.items->Paints();
    std::vector<std::string> paintLabels; int paintIndex = 0;
    for (size_t i = 0; i < paints.size(); ++i) { paintLabels.push_back(paints[i].name); if (paints[i].id == s.paintId) paintIndex = static_cast<int>(i); }
    ImRect paintBox = TakeLeft(commandBar, std::round(250.0f * scale));
    DropdownOptions paintOptions; paintOptions.leadingIcon = icons::Icon::Palette; paintOptions.disabled = !original || !original->paintable;
    if (!paintOptions.disabled && Dropdown("##workspacePaint", paintBox, paintLabels, paintIndex, paintOptions)) s.paintId = paints[static_cast<size_t>(paintIndex)].id;
    if (paintOptions.disabled) draw::TextIn(dl, type::Role::Secondary, paintBox, c.textDisabled,
                                            original ? "Original item is not paintable" : "Paint becomes available after selection", draw::Align::Left);
    ImRect applyBox = TakeRight(commandBar, std::round(150.0f * scale)); commandBar.Max.x -= m.md;
    ImRect clearBox = TakeRight(commandBar, std::round(120.0f * scale));
    ButtonOptions primary; primary.variant = ButtonVariant::Primary; primary.leadingIcon = icons::Icon::Check;
    primary.disabled = !original || !replacement;
    if (Button("##newApply", applyBox, "Apply swap", primary)) {
        const backend::Paint* paint = context.services.items->FindPaint(s.paintId);
        if (paint && context.services.swaps->Apply(*original, *replacement, *paint)) PushToast(ToastTone::Success, "Swap applied", "The local replacement is ready.");
        else PushToast(ToastTone::Error, "Swap failed", context.services.swaps->LastError().c_str());
    }
    ButtonOptions clear; clear.variant = ButtonVariant::Secondary;
    if (Button("##newClear", clearBox, "Clear", clear)) { s.selectedItemId.clear(); s.replacementItemId.clear(); s.paintId = "none"; s.choosingReplacement = false; queryKey_.clear(); }
    SkipTop(area, m.x4l);

    SectionHeading(TakeTop(area, SectionHeadingHeight("Item catalogue", s.choosingReplacement ? "Showing compatible replacement items." : "Choose the item you want to replace.", width) + m.lg),
                   "Item catalogue", s.choosingReplacement ? "Showing compatible replacement items." : "Choose the item you want to replace.");
    std::vector<TabItem> tabs; tabs.push_back({"All", static_cast<int>(context.services.items->All().size())});
    std::array<int, static_cast<size_t>(backend::ItemCategory::COUNT_)> counts{};
    for (const auto& item : context.services.items->All()) ++counts[static_cast<size_t>(item.category)];
    for (size_t i = 0; i < counts.size(); ++i) tabs.push_back({backend::CategoryLabel(static_cast<backend::ItemCategory>(i)), counts[i]});
    if (TabsWidth(tabs) > width) for (auto& tab : tabs) tab.count = -1;
    const bool useTabs = TabsWidth(tabs) <= width;
    std::vector<std::string> categories; if (!useTabs) for (const auto& tab : tabs) categories.push_back(tab.label);
    DrawToolbar(TakeTop(area, width < 840.0f * scale ? m.controlMd * 2.0f + m.md : SearchFieldHeight()), context, useTabs ? nullptr : &categories); SkipTop(area, m.lg);
    if (useTabs) { if (Tabs("##newCategories", TakeTop(area, TabsHeight()), tabs, s.categoryTab)) s.page = 0; SkipTop(area, m.lg); }
    area.Max.y = content.Max.y - m.pagePadY; DrawGrid(area, context);
}
#endif

void ItemSwappingPage::Draw(const ImRect& content, PageContext& context) {
    app::ItemSwappingState& s = context.state->itemSwapping;
    if (context.requestedSection >= 0) {
        s.categoryTab = context.requestedSection;
        s.selectedItemId.clear();
        s.replacementItemId.clear();
        s.choosingSpawn = s.choosingReplacement = false;
        s.search.clear();
        s.page = 0;
    }
    if (s.categoryTab == static_cast<int>(backend::ItemCategory::PlayerTitle) + 1)
        s.categoryTab = 0;


    if(updatingCredits_ && creditsTask_.valid() && creditsTask_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        const auto result=creditsTask_.get();updatingCredits_=false;
        PushToast(result.first?ToastTone::Success:ToastTone::Error,"Cosmetic credits",result.second.c_str());
    }
    if (scanAfterLaunch_ && context.state->inventoryGameSeenRunning) {
        context.services.game->Refresh();
        if (!context.services.game->Status().running) {
            scanAfterLaunch_ = false;
            StartOwnedScan(context);
        }
    }
    // Selecting a replacement must only move the user to the review state. It
    // must never let the selection click carry through into the Swap button.
    // Arm the button on a later frame, after the mouse has been fully released.
    if (s.replacementItemId != reviewedReplacementId_) {
        reviewedReplacementId_ = s.replacementItemId;
        swapClickReady_ = false;
    } else if (!s.replacementItemId.empty() && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        swapClickReady_ = true;
    }

    if (detectingOwned_ && ownedTask_.valid() &&
        ownedTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto result = ownedTask_.get();
        detectingOwned_ = false;
        if (!result.first.empty()) {
            s.ownedProductIds = std::move(result.first);
            s.ownedOnly = true;
            context.state->preferences.ownedInventorySynced = true;
            s.page = 0;
            queryKey_.clear();
            const std::string detail = std::to_string(s.ownedProductIds.size()) +
                                       " owned products were found in the local save.";
            PushToast(ToastTone::Success, "Owned items loaded", detail.c_str());
        } else {
            s.ownedOnly = false;
            s.ownedProductIds.clear();
            PushToast(ToastTone::Warning, "Owned items unavailable",
                      result.second.empty() ? "No owned catalogue items were found."
                                            : result.second.c_str());
        }
    }

    if (applying_ && applyTask_.valid() &&
        applyTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const auto result = applyTask_.get();
        applying_ = false;
        if (result.first) {
            s.selectedItemId.clear();
            s.replacementItemId.clear();
            s.paintId = "none";
            s.choosingReplacement = false;
            s.choosingSpawn = false;
            s.search.clear();
            s.page = 0;
            queryKey_.clear();
            reviewedReplacementId_.clear();
            swapClickReady_ = false;
            PushToast(ToastTone::Success, "Swap completed",
                      "The item swap was applied and added to Equip Items.");
        } else {
            PushToast(ToastTone::Error, "Swap failed",
                      result.second.empty() ? "The swap engine rejected the operation."
                                            : result.second.c_str());
        }
    }

    if (spawning_ && spawnTask_.valid() &&
        spawnTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const auto result = spawnTask_.get();
        const bool spawnedEverything = spawningEverything_;
        const bool spawnedSelection = spawningSelection_;
        spawningSelection_ = false;
        spawning_ = false;
        spawningAllPaints_ = false;
        spawningEverything_ = false;
        if (result.first) {
            selectedSpawnIds_.clear();
            // Finishing a spawn refreshes inventory, not the user's navigation.
            // Retain the item/paint review, typed query, filters and catalogue page.
            queryKey_.clear();
            PushToast(ToastTone::Success,
                      spawnedEverything ? "All items spawned" : spawnedSelection ? "Selected items spawned" : "Item spawned",
                      (spawnedEverything || spawnedSelection) ? result.second.c_str()
                                        : "Item added to your local inventory.");
        } else {
            PushToast(ToastTone::Error, spawnedEverything ? "Spawn all failed" : "Spawn failed",
                      result.second.empty() ? "The local inventory helper rejected the item."
                                            : result.second.c_str());
            LogError("Inventory", result.second.empty() ? "Item could not be added. [RS-I01]" : result.second);
        }
    }

    const auto& c = theme::C(); const auto& m = theme::M(); const float scale = theme::Active().scale();
    RebuildQuery(context);
    ImRect area = PageContentRect(content, theme::M().pageWideMaxWidth); const float width = area.GetWidth();
    const backend::Item* original = context.services.items->Find(s.selectedItemId);
    const backend::Item* replacement = context.services.items->Find(s.replacementItemId);
    if (original && s.choosingSpawn) {
        const auto* selectedPaint = context.services.items->FindSpawnPaint(s.paintId);
        if (!selectedPaint || !backend::SupportsSpawnPaint(*original, *selectedPaint))
            s.paintId = "none";
    }
    // Swap paint belongs to the replacement visuals. The original inventory
    // item may be unpaintable even when the replacement supports every color.
    const bool showPaintChoices = s.choosingSpawn
        ? original && original->paintable
        : replacement && replacement->paintable;
    if (replacement && !s.choosingSpawn && !showPaintChoices)
        s.paintId = "none";
    const char* title = !original ? "Swap or spawn an item"
                        : s.choosingSpawn ? "Choose paint and spawn"
                        : s.choosingReplacement && !replacement ? "Choose its replacement"
                        : replacement ? "Review and apply" : "Choose an action";
    const char* description = !original ? "Select an item, then choose Swap to change its look or Spawn to add it to your local inventory."
                              : s.choosingSpawn ? "Choose paint if available, then create a separate local inventory item."
                              : s.choosingReplacement && !replacement ? "The catalogue now shows compatible replacement visuals."
                              : replacement ? "Choose paint if available, then apply the visual swap."
                                            : "Swap this item's appearance or spawn it as a separate local inventory item.";
    PageHeader(TakeTop(area, PageHeaderHeight(description, width)), title, description);

    if (original) {
        ImRect bar = TakeTop(area, std::round(54.0f * scale)); Surface(bar); ImRect row = Inset(bar, m.xl, m.md);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        std::string summary = original->name;
        if (replacement) summary += "  \xE2\x86\x92  " + replacement->name;
        draw::TextIn(dl, type::Role::BodyStrong, row, c.textPrimary, summary.c_str(), draw::Align::Left);

        ButtonOptions back; back.variant = ButtonVariant::Secondary; back.size = ButtonSize::Small;
        const float backW = std::round(72.0f * scale);
        ImRect backBox = TakeRight(row, backW); row.Max.x -= m.md;
        backBox = CenterIn(backBox, ImVec2(backBox.GetWidth(), ButtonHeight(back.size)));
        if (Button("##swapBack", backBox, replacement ? "Change" : "Back", back)) {
            if (replacement) s.replacementItemId.clear();
            else if (s.choosingReplacement) s.choosingReplacement = false;
            else if (s.choosingSpawn) { s.choosingSpawn = false; s.paintId = "none"; }
            else s.selectedItemId.clear();
            s.search.clear(); s.page = 0; queryKey_.clear();
        }

        if (!replacement && !s.choosingReplacement && !s.choosingSpawn) {
            ButtonOptions spawnAction; spawnAction.variant = ButtonVariant::Primary;
            spawnAction.size = ButtonSize::Small;
            ImRect spawnActionBox = TakeRight(row, std::round(108.0f * scale)); row.Max.x -= m.sm;
            spawnActionBox = CenterIn(spawnActionBox,
                                      ImVec2(spawnActionBox.GetWidth(), ButtonHeight(spawnAction.size)));
            const bool chooseSpawn = Button("##chooseSpawn", spawnActionBox, "Spawn item", spawnAction);
            ButtonOptions swapAction; swapAction.variant = ButtonVariant::Primary;
            swapAction.primaryColor = theme::Hex(0x247A68);
            swapAction.size = ButtonSize::Small;
            ImRect swapActionBox = TakeRight(row, std::round(104.0f * scale));
            swapActionBox = CenterIn(swapActionBox,
                                     ImVec2(swapActionBox.GetWidth(), ButtonHeight(swapAction.size)));
            const bool chooseSwap = Button("##chooseSwap", swapActionBox, "Swap item", swapAction);
            if (chooseSpawn) {
                s.choosingSpawn = true;
                s.paintId = "none";
                queryKey_.clear();
            } else if (chooseSwap) {
                s.choosingReplacement = true;
                s.choosingSpawn = false;
                s.paintId = "none";
                s.rarityFilter = 0;
                s.paintableOnly = false;
                s.hideLicensed = false;
                s.search.clear(); s.page = 0; queryKey_.clear();
            }
        }

        if (s.choosingSpawn) {
            ButtonOptions spawn; spawn.variant = ButtonVariant::Primary; spawn.size = ButtonSize::Small;
            spawn.disabled = spawning_;
            ImRect spawnBox = TakeRight(row, std::round(108.0f * scale));
            spawnBox = CenterIn(spawnBox, ImVec2(spawnBox.GetWidth(), ButtonHeight(spawn.size)));
            const char* label = spawning_ ? "Spawning..." : "Spawn item";
            if (Button("##applySpawn", spawnBox, label, spawn)) {
                const backend::Paint* selectedPaint = original->paintable
                    ? context.services.items->FindSpawnPaint(s.paintId)
                    : context.services.items->FindPaint("none");
                if (!selectedPaint) {
                    PushToast(ToastTone::Error, "Spawn failed", "The selected paint is unavailable.");
                } else {
                    const backend::Item item = *original;
                    const backend::Paint paint = *selectedPaint;
                    auto* loadouts = context.services.loadouts;
                    spawning_ = true;
                    spawningAllPaints_ = false;
                    spawningEverything_ = false;
                    PushToast(ToastTone::Info, "Spawning local item",
                              "Adding a separate item to the local inventory.");
                    spawnTask_ = std::async(std::launch::async, [loadouts, item, paint] {
                        try {
                            const bool ok = loadouts->SpawnLocal(item, &paint);
                            return std::make_pair(ok, ok ? std::string{} : loadouts->LastError());
                        } catch (const std::exception& error) {
                            return std::make_pair(false, std::string("Local item error: ") + error.what());
                        } catch (...) {
                            return std::make_pair(false, std::string("The local item helper stopped unexpectedly."));
                        }
                    });
                }
            }

            if (original->paintable) {
                row.Max.x -= m.sm;
                ButtonOptions allPaints;
                allPaints.variant = ButtonVariant::Secondary;
                allPaints.size = ButtonSize::Small;
                allPaints.disabled = spawn.disabled;
                ImRect allPaintsBox = TakeRight(row, std::round(142.0f * scale));
                allPaintsBox = CenterIn(allPaintsBox,
                    ImVec2(allPaintsBox.GetWidth(), ButtonHeight(allPaints.size)));
                const char* allLabel = spawningAllPaints_ ? "Spawning paints..." : "Spawn all paints";
                if (Button("##spawnAllPaints", allPaintsBox, allLabel, allPaints)) {
                    const backend::Item item = *original;
                    std::vector<backend::Paint> paintVariants;
                    for (const backend::Paint& paint : context.services.items->SpawnPaints())
                        if (!paint.none && backend::SupportsSpawnPaint(*original, paint))
                            paintVariants.push_back(paint);
                    auto* loadouts = context.services.loadouts;
                    spawning_ = true;
                    spawningAllPaints_ = true;
                    spawningEverything_ = false;
                    PushToast(ToastTone::Info, "Spawning all paints",
                              "Adding one local inventory item for every paint color.");
                    spawnTask_ = std::async(std::launch::async,
                        [loadouts, item, paints = std::move(paintVariants)] {
                            std::size_t completed = 0;
                            try {
                                for (const backend::Paint& paint : paints) {
                                    if (!loadouts->SpawnLocal(item, &paint)) {
                                        std::string error = loadouts->LastError();
                                        if (completed > 0)
                                            error = std::to_string(completed) + " paints were added before the failure. " + error;
                                        return std::make_pair(false, error);
                                    }
                                    ++completed;
                                }
                                return std::make_pair(true, std::to_string(completed) +
                                    " painted variants were added to the local inventory.");
                            } catch (const std::exception& error) {
                                return std::make_pair(false, std::string("Local item error: ") + error.what());
                            } catch (...) {
                                return std::make_pair(false,
                                    std::string("The local item helper stopped unexpectedly."));
                            }
                        });
                }
            }
        }

        if (replacement) {
            ButtonOptions apply; apply.variant = ButtonVariant::Primary; apply.size = ButtonSize::Small;
            apply.disabled = applying_ || !swapClickReady_;
            const float applyW = std::round(94.0f * scale);
            ImRect applyBox = TakeRight(row, applyW); row.Max.x -= m.md;
            applyBox = CenterIn(applyBox, ImVec2(applyBox.GetWidth(), ButtonHeight(apply.size)));
            if (Button("##stepApply", applyBox, applying_ ? "Applying..." : "Swap", apply)) {
                const backend::Paint* paint = context.services.items->FindPaint(s.paintId);
                if (!paint) PushToast(ToastTone::Error, "Swap failed", "The selected paint is unavailable.");
                else if (context.services.game->Refresh(), context.services.game->Status().running) {
                    PushToast(ToastTone::Error, "Close Rocket League",
                              "Item swaps edit package files that the running game keeps locked. Close Rocket League, then apply again.");
                }
                else {
                    const backend::Item target = *original, donor = *replacement;
                    const backend::Paint selectedPaint = *paint; auto* swaps = context.services.swaps;
                    float checkedBoostColor[3]{};
                    const bool validBoostColor = ParseHexColor(s.alphaBoostColorHex, checkedBoostColor);
                    const std::string boostColor = IsGoldRush(replacement) && validBoostColor &&
                                                   Lower(s.alphaBoostColorHex) != "#f7a829"
                        ? s.alphaBoostColorHex : std::string{};
                    applying_ = true;
                    swapClickReady_ = false;
                    const char* kind = target.category == backend::ItemCategory::Decal
                                           ? "Building the isolated painted decal package."
                                           : target.category == backend::ItemCategory::Body
                                                 ? "Building the painted body donor package."
                                                 : "Building the painted item package.";
                    PushToast(ToastTone::Info, "Applying swap", kind);
                    applyTask_ = std::async(std::launch::async, [swaps, target, donor, selectedPaint, boostColor] {
                        try {
                            const bool ok = swaps->Apply(target, donor, selectedPaint, boostColor);
                            return std::make_pair(ok, ok ? std::string{} : swaps->LastError());
                        } catch (const std::exception& error) {
                            return std::make_pair(false, std::string("Swap engine error: ") + error.what());
                        } catch (...) {
                            return std::make_pair(false, std::string("The swap engine stopped unexpectedly."));
                        }
                    });
                }
            }
        }
        SkipTop(area, m.xl);

        if ((replacement || s.choosingSpawn) && showPaintChoices) {
            const auto& paints = s.choosingSpawn
                ? context.services.items->SpawnPaints() : context.services.items->Paints();
            const int columns = width >= 980.0f * scale ? 5 : 4;
            const float gap = m.sm;
            const float chipH = std::round(42.0f * scale);
            const int rows = (static_cast<int>(paints.size()) + columns - 1) / columns;
            const float panelH = m.xl * 2.0f + type::LineHeight(type::Role::BodyStrong) + m.lg +
                                 rows * chipH + std::max(0, rows - 1) * gap;
            ImRect paintPanel = TakeTop(area, panelH); Surface(paintPanel);
            ImRect paintArea = Inset(paintPanel, m.xl, m.xl);
            draw::Text(dl, type::Role::BodyStrong, paintArea.Min, c.textPrimary, "Paint appearance");
            paintArea.Min.y += type::LineHeight(type::Role::BodyStrong) + m.lg;
            const float chipW = (paintArea.GetWidth() - gap * (columns - 1)) / columns;
            for (size_t i = 0; i < paints.size(); ++i) {
                const int column = static_cast<int>(i) % columns;
                const int rowIndex = static_cast<int>(i) / columns;
                ImRect chip(ImVec2(paintArea.Min.x + column * (chipW + gap),
                                  paintArea.Min.y + rowIndex * (chipH + gap)),
                            ImVec2(paintArea.Min.x + column * (chipW + gap) + chipW,
                                  paintArea.Min.y + rowIndex * (chipH + gap) + chipH));
                const backend::Paint& option = paints[i];
                const bool supported = !s.choosingSpawn || backend::SupportsSpawnPaint(*original, option);
                const Interaction hit = Interactive(("##paintChip" + std::to_string(i)).c_str(), chip, !supported);
                // Commit on mouse-down and resolve selection before painting this
                // frame, so the highlight never trails the color the user clicked.
                if (supported && hit.pressed) s.paintId = option.id;
                const bool selected = s.paintId == option.id;
                // Paint choices are densely packed, so an animated hover fade
                // reads as a trail when the pointer crosses several chips.
                // Use the immediate hit state here; selection remains persistent.
                draw::Rect(dl, chip, selected ? c.accentSubtle : supported && hit.hovered ? c.surfaceHover : c.surfaceInset,
                           m.radiusMd);
                draw::RectOutline(dl, chip, selected ? c.accent : c.border, m.radiusMd,
                                  selected ? 2.0f : 1.0f);
                const ImVec2 dot(chip.Min.x + m.lg + std::round(8.0f * scale), chip.GetCenter().y);
                const ImU32 color = theme::Hex(option.none ? 0x59616C : option.rgb);
                dl->AddCircleFilled(dot, std::round(7.0f * scale),
                                    supported ? color : theme::WithAlpha(color, 0.35f), 20);
                draw::TextIn(dl, type::Role::Caption,
                             ImRect(ImVec2(dot.x + m.xl, chip.Min.y), chip.Max),
                             !supported ? c.textDisabled : selected ? c.textPrimary : c.textSecondary,
                             option.name.c_str(), draw::Align::Left);
                if (!supported)
                    TooltipForRect(("##unsupportedPaintChip" + std::to_string(i)).c_str(), chip,
                                   "This paint is not available for this item.");
            }
            SkipTop(area, m.xl);
        } else if (replacement || s.choosingSpawn) {
            s.paintId = "none";
        }

        if (replacement && IsGoldRush(replacement)) {
            ImRect alphaPanel = TakeTop(area, std::round(84.0f * scale)); Surface(alphaPanel);
            ImRect alphaRow = Inset(alphaPanel, m.xl, m.lg);
            draw::Text(dl, type::Role::BodyStrong, ImVec2(alphaRow.Min.x, alphaRow.Min.y),
                       c.textPrimary, "Alpha Boost color");
            draw::Text(dl, type::Role::Caption,
                       ImVec2(alphaRow.Min.x, alphaRow.Min.y + type::LineHeight(type::Role::BodyStrong) + m.xs),
                       c.textTertiary, s.alphaBoostCustomColor ? s.alphaBoostColorHex.c_str() : "Default Alpha Boost color");
            ButtonOptions secondary; secondary.variant = ButtonVariant::Secondary;
            ImRect defaultBox = TakeRight(alphaRow, std::round(190.0f * scale)); alphaRow.Max.x -= m.md;
            ImRect customBox = TakeRight(alphaRow, std::round(150.0f * scale));
            if (Button("##alphaDefault", defaultBox, "Default color", secondary)) {
                s.alphaBoostCustomColor = false;
                s.alphaBoostColorHex = "#F7A829";
            }
            ButtonOptions colorButton; colorButton.variant = s.alphaBoostCustomColor ? ButtonVariant::Primary : ButtonVariant::Secondary;
            if (Button("##alphaCustom", customBox, "Custom color", colorButton))
                ImGui::OpenPopup("Alpha Boost color");
            SkipTop(area, m.xl);
        } else {
            s.alphaBoostCustomColor = false;
        }
    }

    if (ImGui::BeginPopupModal("Alpha Boost color", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        float selected[3]{0.97f, 0.66f, 0.16f};
        ParseHexColor(s.alphaBoostColorHex, selected);
        ImGui::TextUnformatted("Choose a local Alpha Boost color");
        ImGui::Spacing();
        const ImVec2 wheelStart = ImGui::GetCursorScreenPos();
        const float wheelSize = std::round(250.0f * scale);
        if (ColorWheel("##alphaWheel", ImRect(wheelStart, ImVec2(wheelStart.x + wheelSize,
                                                                  wheelStart.y + wheelSize)), selected)) {
            s.alphaBoostColorHex = HexFromColor(selected);
            s.alphaBoostCustomColor = true;
        }
        ImGui::Dummy(ImVec2(wheelSize, wheelSize));
        ImGui::SetNextItemWidth(std::round(250.0f * scale));
        if (ImGui::InputText("Hex", &s.alphaBoostColorHex)) {
            if (!s.alphaBoostColorHex.empty() && s.alphaBoostColorHex.front() != '#')
                s.alphaBoostColorHex.insert(s.alphaBoostColorHex.begin(), '#');
            std::transform(s.alphaBoostColorHex.begin(), s.alphaBoostColorHex.end(),
                           s.alphaBoostColorHex.begin(), [](unsigned char ch) {
                               return static_cast<char>(std::toupper(ch));
                           });
            float checked[3]{};
            if (ParseHexColor(s.alphaBoostColorHex, checked)) s.alphaBoostCustomColor = true;
        }
        ImGui::Spacing();
        if (ImGui::Button("Default Alpha Boost color")) {
            s.alphaBoostColorHex = "#F7A829";
            s.alphaBoostCustomColor = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Use color")) {
            float checked[3]{};
            if (ParseHexColor(s.alphaBoostColorHex, checked)) {
                s.alphaBoostCustomColor = true;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    if (!replacement) {
        std::vector<TabItem> tabs; tabs.push_back({"All", static_cast<int>(context.services.items->All().size())});
        std::array<int, static_cast<size_t>(backend::ItemCategory::COUNT_)> counts{};
        for (const auto& item : context.services.items->All()) ++counts[static_cast<size_t>(item.category)];
        for (size_t i = 0; i < counts.size(); ++i) {
            if (i == static_cast<size_t>(backend::ItemCategory::PlayerTitle)) continue;
            tabs.push_back({i == static_cast<size_t>(backend::ItemCategory::Currency) ? "Credits" : backend::CategoryLabel(static_cast<backend::ItemCategory>(i)), counts[i]});
        }
        if (TabsWidth(tabs) > width) for (auto& tab : tabs) tab.count = -1;
        const bool useTabs = TabsWidth(tabs) <= width; std::vector<std::string> categories;
        if (!useTabs) for (const auto& tab : tabs) categories.push_back(tab.label);
        DrawToolbar(TakeTop(area, width < 840.0f * scale ? m.controlMd * 2.0f + m.md : SearchFieldHeight()), context, useTabs ? nullptr : &categories); SkipTop(area, m.lg);
        if (useTabs) {
            // Player titles have their own page and are omitted from the visible tabs.
            constexpr int titles = static_cast<int>(backend::ItemCategory::PlayerTitle) + 1;
            int visibleTab = s.categoryTab > titles ? s.categoryTab - 1 : s.categoryTab;
            if (Tabs("##stepCategories", TakeTop(area, TabsHeight()), tabs, visibleTab)) {
                s.categoryTab = visibleTab >= titles ? visibleTab + 1 : visibleTab;
                s.page = 0;
            }
            SkipTop(area, m.lg);
        }
        area.Max.y = content.Max.y - m.pagePadY;
        if (s.categoryTab == static_cast<int>(backend::ItemCategory::Currency) + 1) {
            auto credits = backend::LoadAppearance();
            auto panel = TakeTop(area, 190.f * scale); Surface(panel);
            auto body = Inset(panel, m.xl, m.lg);
            auto* dl = ImGui::GetWindowDrawList();
            draw::TextIn(dl,type::Role::SectionTitle,TakeTop(body,28.f*scale),c.textPrimary,"Credits (Experimental)");
            draw::TextIn(dl,type::Role::Caption,TakeTop(body,24.f*scale),c.textSecondary,
                "Client-side balance for the Item Shop. Saves for the next launch.");
            SkipTop(body,m.sm);
            static std::string amount = std::to_string(credits.creditsAmount);
            TextFieldOptions field; field.placeholder = "Credit amount";
            TextField("##cosmeticCreditsAmount",TakeTop(body,36.f*scale),amount,field);
            int value=0;bool valid=!amount.empty() && amount.size()<=10 &&
                std::all_of(amount.begin(),amount.end(),[](unsigned char ch){return std::isdigit(ch)!=0;});
            if(valid) { try { const auto parsed=std::stoll(amount);valid=parsed<=2000000000; if(valid)value=static_cast<int>(parsed); } catch(...) {valid=false;} }
            SkipTop(body,m.md);
            auto actions=TakeTop(body,36.f*scale);
            auto updateCredits=[&](bool enabled,int nextAmount,bool acceptDisclaimer=false) {
                if(updatingCredits_)return;
                context.services.game->Refresh();
                const bool live=context.services.game->Status().running;
                auto* loadouts=context.services.loadouts;
                updatingCredits_=true;
                creditsTask_=std::async(std::launch::async,[loadouts,enabled,nextAmount,live,acceptDisclaimer] {
                    auto settings=backend::LoadAppearance();
                    if(acceptDisclaimer)settings.fakeCreditsDisclaimerAccepted=true;
                    settings.creditsEnabled=enabled;settings.creditsAmount=enabled?nextAmount:0;
                    settings.fakeWalletRevision++;
                    std::string error;if(!backend::SaveAppearance(settings,error))return std::make_pair(false,error);
                    backend::ResetFakeWalletBalance();
                    return std::make_pair(true,std::string(live?"Saved for the next launch through RocketSwap.":"Credits saved for the next launch through RocketSwap."));
                });
            };
            static int pendingItemCreditsKind = 0; // 1=credits, 2=tournament
            static int pendingItemCreditsAmount = 0;
            ButtonOptions spawn;spawn.variant=ButtonVariant::Primary;spawn.disabled=!valid||updatingCredits_;
            if(Button("##spawnCredits",TakeLeft(actions,160.f*scale),updatingCredits_?"Updating...":"Spawn credits",spawn)){
                if(!credits.fakeCreditsDisclaimerAccepted){pendingItemCreditsKind=1;pendingItemCreditsAmount=value;OpenModal("##itemFakeCreditsDisclaimer");}
                else updateCredits(true,value);
            }
            actions.Min.x+=m.md;
            ButtonOptions remove;remove.variant=ButtonVariant::Secondary;remove.disabled=updatingCredits_;
            if(Button("##deleteCredits",TakeLeft(actions,170.f*scale),"Delete credits",remove)){updateCredits(false,0);amount="0";}

            SkipTop(area, m.lg);
            auto tourPanel = TakeTop(area, 190.f * scale); Surface(tourPanel);
            auto tourBody = Inset(tourPanel, m.xl, m.lg);
            draw::TextIn(dl,type::Role::SectionTitle,TakeTop(tourBody,28.f*scale),c.textPrimary,"Tournament Credits (Experimental)");
            draw::TextIn(dl,type::Role::Caption,TakeTop(tourBody,24.f*scale),c.textSecondary,
                "Client-side balance for Tournament Cups. Saves for the next launch.");
            SkipTop(tourBody,m.sm);
            static std::string tourAmount = std::to_string(credits.tournamentCreditsAmount);
            TextFieldOptions tourField; tourField.placeholder = "Tournament credit amount";
            TextField("##cosmeticTournamentCreditsAmount",TakeTop(tourBody,36.f*scale),tourAmount,tourField);
            int tourValue=0;bool tourValid=!tourAmount.empty() && tourAmount.size()<=10 &&
                std::all_of(tourAmount.begin(),tourAmount.end(),[](unsigned char ch){return std::isdigit(ch)!=0;});
            if(tourValid) { try { const auto parsed=std::stoll(tourAmount);tourValid=parsed<=2000000000; if(tourValid)tourValue=static_cast<int>(parsed); } catch(...) {tourValid=false;} }
            SkipTop(tourBody,m.md);
            auto tourActions=TakeTop(tourBody,36.f*scale);
            auto updateTournamentCredits=[&](bool enabled,int nextAmount,bool acceptDisclaimer=false) {
                if(updatingCredits_)return;
                context.services.game->Refresh();
                const bool live=context.services.game->Status().running;
                auto* loadouts=context.services.loadouts;
                updatingCredits_=true;
                creditsTask_=std::async(std::launch::async,[loadouts,enabled,nextAmount,live,acceptDisclaimer] {
                    auto settings=backend::LoadAppearance();
                    if(acceptDisclaimer)settings.fakeCreditsDisclaimerAccepted=true;
                    settings.tournamentCreditsEnabled=enabled;settings.tournamentCreditsAmount=enabled?nextAmount:0;
                    settings.fakeWalletRevision++;
                    std::string error;if(!backend::SaveAppearance(settings,error))return std::make_pair(false,error);
                    backend::ResetFakeWalletBalance();
                    return std::make_pair(true,std::string(live?"Saved for the next launch through RocketSwap.":"Tournament credits saved for the next launch through RocketSwap."));
                });
            };
            ButtonOptions tourSpawn;tourSpawn.variant=ButtonVariant::Primary;tourSpawn.disabled=!tourValid||updatingCredits_;
            if(Button("##spawnTournamentCredits",TakeLeft(tourActions,220.f*scale),updatingCredits_?"Updating...":"Spawn tournament credits",tourSpawn)){
                if(!credits.fakeCreditsDisclaimerAccepted){pendingItemCreditsKind=2;pendingItemCreditsAmount=tourValue;OpenModal("##itemFakeCreditsDisclaimer");}
                else updateTournamentCredits(true,tourValue);
            }
            tourActions.Min.x+=m.md;
            ButtonOptions tourRemove;tourRemove.variant=ButtonVariant::Secondary;tourRemove.disabled=updatingCredits_;
            if(Button("##deleteTournamentCredits",TakeLeft(tourActions,220.f*scale),"Delete tournament credits",tourRemove)){updateTournamentCredits(false,0);tourAmount="0";}

            const char* disclaimerText =
                "Fake credits are only visible to you, and purchases are meant to stay on your PC. "
                "Real purchases (credits, Rocket Pass, blueprints) are blocked while this is on. "
                "This feature is still being tested, and a bug could cause a real purchase. "
                "We recommend using it on an account with no real credits. "
                "RocketSwap isn't responsible for real credits spent and can't refund them.";
            ModalOptions modalOpt;
            modalOpt.title = "Experimental feature";
            modalOpt.width = 480.f * scale;
            const float bodyW = modalOpt.width - m.xl * 2.f;
            const float bodyH = draw::TextWrappedHeight(type::Role::Body, bodyW, disclaimerText) + m.md;
            const float footerH = ButtonHeight(ButtonSize::Medium);
            if (const ModalFrame modal = BeginModal("##itemFakeCreditsDisclaimer", modalOpt, bodyH, footerH); modal.open) {
                draw::TextWrapped(ImGui::GetWindowDrawList(), type::Role::Body, modal.body.Min,
                                  modal.body.GetWidth(), c.textSecondary, disclaimerText);
                ImRect footer = modal.footer;
                ButtonOptions acceptBtn;
                acceptBtn.variant = ButtonVariant::Primary;
                const float acceptW = ButtonWidth("I understand, turn it on", acceptBtn);
                if (Button("##acceptItemFakeCredits", TakeRight(footer, acceptW), "I understand, turn it on", acceptBtn)) {
                    if (pendingItemCreditsKind == 1) updateCredits(true, pendingItemCreditsAmount, true);
                    else if (pendingItemCreditsKind == 2) updateTournamentCredits(true, pendingItemCreditsAmount, true);
                    pendingItemCreditsKind = 0;
                    CloseModal();
                }
                footer.Max.x -= m.sm;
                ButtonOptions cancelBtn;
                cancelBtn.variant = ButtonVariant::Secondary;
                const float cancelW = ButtonWidth("Cancel", cancelBtn);
                if (Button("##cancelItemFakeCredits", TakeRight(footer, cancelW), "Cancel", cancelBtn)) {
                    pendingItemCreditsKind = 0;
                    CloseModal();
                }
                EndModal(modal);
            }
        } else DrawGrid(area, context);
    }

    ModalOptions confirm;
    confirm.title = "Spawn every item and supported paint?";
    confirm.description = "Add catalogue items, including decals and goal explosions. Titles have their own Spawn all action.";
    confirm.icon = icons::Icon::Package;
    confirm.width = std::round(510.0f * scale);
    const ModalFrame frame = BeginModal("##confirmSpawnEveryCatalogItem", confirm,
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
            const auto base = static_cast<unsigned long long>(
                static_cast<unsigned int>(item.productId)) << 8;
            variants.insert(base);
            if (item.paintable)
                for (const auto& paint : context.services.items->SpawnPaints())
                    if (!paint.none && backend::SupportsSpawnPaint(item, paint))
                        variants.insert(base | static_cast<unsigned int>(paint.gameId));
        }
        char message[512];
        std::snprintf(message, sizeof(message),
                      "%zu variants across %zu items, including %zu decals and %zu goal explosions, will be added. Existing variants are reused. While Rocket League is open, items are delivered through the live connection. With the game closed, a recovery backup is created before editing the save. The save may grow to about 70 MB.\n\nWarning: this may crash Rocket League or lower performance throughout Rocket League menus.",
                      variants.size(), products.size(), decals.size(), explosions.size());
        draw::TextWrapped(ImGui::GetWindowDrawList(), type::Role::Body, frame.body.Min,
                          frame.body.GetWidth(), c.textSecondary, message);

        ImRect actions = frame.footer;
        ButtonOptions cancel; cancel.variant = ButtonVariant::Secondary;
        const float cancelWidth = std::max(ButtonWidth("Cancel", cancel),
                                           std::round(92.0f * scale));
        ImRect confirmBox = TakeRight(actions, std::round(174.0f * scale));
        actions.Max.x -= m.md;
        ImRect cancelBox = TakeRight(actions, cancelWidth);
        if (Button("##cancelSpawnEveryCatalogItem", cancelBox, "Cancel", cancel))
            CloseModal();

        context.services.game->Refresh();
        ButtonOptions apply; apply.variant = ButtonVariant::Primary;
        apply.disabled = spawning_;
        if (Button("##confirmSpawnEveryCatalogItemAction", confirmBox,
                   spawning_ ? "Spawning..." : "Spawn everything", apply)) {
            CloseModal();
            const std::vector<backend::Item> items = context.services.items->All();
            const std::vector<backend::Paint> paints = context.services.items->SpawnPaints();
            auto* loadouts = context.services.loadouts;
            spawning_ = true;
            spawningAllPaints_ = false;
            spawningEverything_ = true;
            PushToast(ToastTone::Info, "Spawning every item",
                      "Writing and verifying all item and paint variants in one transaction.");
            spawnTask_ = std::async(std::launch::async, [loadouts, items, paints] {
                try {
                    std::size_t added = 0, skipped = 0;
                    if (!loadouts->SpawnAllLocal(items, paints, added, skipped))
                        return std::make_pair(false, loadouts->LastError());
                    return std::make_pair(true,
                        "Added " + std::to_string(added) + " variants; skipped " +
                        std::to_string(skipped) + " already present. A recovery backup was created.");
                } catch (const std::exception& error) {
                    return std::make_pair(false,
                        std::string("Bulk inventory error: ") + error.what());
                } catch (...) {
                    return std::make_pair(false,
                        std::string("The bulk inventory helper stopped unexpectedly."));
                }
            });
        }
    }
    EndModal(frame);
    DrawOwnedPrompt(context);
}

}  // namespace rs::ui
