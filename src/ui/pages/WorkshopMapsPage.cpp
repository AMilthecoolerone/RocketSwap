#include "ui/pages/WorkshopMapsPage.h"
#include "backend/WorkshopSlots.h"
#include "ui/ConsoleLog.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <chrono>
#include <future>
#include <string>
#include <utility>
#include <vector>

#include "ui/components/Button.h"
#include "ui/components/Dropdown.h"
#include "ui/components/EmptyState.h"
#include "ui/components/PageHeader.h"
#include "ui/components/Pagination.h"
#include "ui/components/Panel.h"
#include "ui/components/SearchField.h"
#include "ui/components/StatusBadge.h"
#include "ui/components/Toast.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

constexpr int kPageSize = 12;

const std::vector<std::string>& CategoryFilters() {
    static const std::vector<std::string> options = {"All categories", "Training",
                                                     "Obstacle Course", "Freeplay", "Game Mode"};
    return options;
}

const std::vector<std::string>& SortOptions() {
    static const std::vector<std::string> options = {"Most subscribed", "Name A\xE2\x80\x93Z",
                                                     "Recently updated", "Smallest download"};
    return options;
}

std::string Lower(const std::string& value) {
    std::string out = value;
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

std::string FormatSubscribers(int value) {
    char buffer[32];
    if (value >= 1000000) {
        std::snprintf(buffer, sizeof(buffer), "%.1fM subscribers", value / 1000000.0);
    } else if (value >= 1000) {
        std::snprintf(buffer, sizeof(buffer), "%.0fK subscribers", value / 1000.0);
    } else {
        std::snprintf(buffer, sizeof(buffer), "%d subscribers", value);
    }
    return buffer;
}

// Maps have no bundled artwork, so the thumbnail is a composed placeholder:
// a recessed panel carrying the category glyph and the map's initial.
void DrawThumbnail(ImDrawList* dl, const ImRect& box, const backend::WorkshopMap& map,
                   PageContext& context) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    draw::Rect(dl, box, c.surfaceInset, m.radiusMd);
    draw::RectOutline(dl, box, c.borderSubtle, m.radiusMd);
    const platform::Texture texture = context.Image(map.thumbnailPath);
    if (texture.valid()) draw::ImageCover(dl, texture.id, texture.size, box, m.radiusXs);
    else icons::DrawCentered(dl, icons::Icon::Workshop, box.GetCenter(),
                             std::min(box.GetWidth(), box.GetHeight()) * 0.36f, c.textDisabled);

    // Category label over the artwork. A soft bottom scrim keeps it legible on
    // bright thumbnails without wrapping the text in a box.
    if (!map.category.empty()) {
        const float scrimH = std::round(box.GetHeight() * 0.44f);
        dl->PushClipRect(box.Min, box.Max, true);
        dl->AddRectFilledMultiColor(ImVec2(box.Min.x, box.Max.y - scrimH), box.Max,
                                    IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0),
                                    theme::Hex(0x05070A, 0.82f), theme::Hex(0x05070A, 0.82f));
        dl->PopClipRect();
        const float labelH = type::LineHeight(type::Role::Badge);
        draw::Text(dl, type::Role::Badge, ImVec2(box.Min.x + m.md, box.Max.y - m.sm - labelH),
                   c.textPrimary, map.category.c_str());
    }
}

}  // namespace

void WorkshopMapsPage::Draw(const ImRect& content, PageContext& context) {
    app::WorkshopState& s = context.state->workshop;
    const backend::GameStatus& game = context.services.game->Status();
    const std::string cooked =
        game.installPath.empty() ? "" : game.installPath + "\\TAGame\\CookedPCConsole";

    // Network transfer, archive extraction and arena replacement can take
    // minutes. Complete them away from the render thread, then publish the
    // result here where UI and catalog state are safe to update.
    if (operation_ != Operation::None && operationTask_.valid() &&
        operationTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const auto result = operationTask_.get();
        const bool hadRestoreAll = operation_ == Operation::RestoreAll;
        if (operation_ == Operation::Install) {
            if (result.first) {
                context.services.workshop->SetInstalled(operationMapId_, true);
                PushToast(ToastTone::Success, "Workshop map installed",
                          ("Saved in " + backend::workshop::ArenaDisplayLabel(operationArena_) +
                           " (" + operationArena_ + "). Backup preserved.").c_str());
                LogInfo("Workshop", "Installed " + operationMapName_ + " into " +
                                        operationArena_ + ".");
            } else {
                PushToast(ToastTone::Error, "Installation failed", result.second.c_str());
                LogError("Workshop", result.second);
            }
        } else if (hadRestoreAll) {
            if (result.first) {
                PushToast(ToastTone::Success, "All arenas restored",
                          "All pre-installed Workshop slots were restored from backup.");
                LogInfo("Workshop", "Restored all pre-installed Labs arenas.");
            } else {
                PushToast(ToastTone::Error, "Restore failed", result.second.c_str());
                LogError("Workshop", result.second);
            }
        } else {
            if (result.first) {
                PushToast(ToastTone::Success, "Arena restored",
                          "The original Labs arena was restored from backup.");
                LogInfo("Workshop", "Restored the original " + operationArena_ + " arena.");
            } else {
                PushToast(ToastTone::Error, "Restore failed", result.second.c_str());
                LogError("Workshop", result.second);
            }
        }
        installedSlots_ = context.services.workshop->InstalledSlots(cooked);
        if (operation_ == Operation::Install && result.first && !arenas_.empty()) {
            s.replacementArena = backend::workshop::PickPreferredArena(
                arenas_, installedSlots_, "");
            manualArenaChosen_ = false;
        }
        operation_ = Operation::None;
        operationMapId_.clear();
        operationMapName_.clear();
        operationArena_.clear();
    }
    const bool busy = operation_ != Operation::None;
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    ImRect area = PageContentRect(content, theme::M().pageWideMaxWidth);
    const float width = area.GetWidth();
    if (cooked != syncedCooked_) {
        syncedCooked_ = cooked;
        arenas_.clear();
        if (!cooked.empty()) arenas_ = context.services.workshop->Arenas(cooked);
        if (arenas_.empty()) arenas_.push_back("Labs_Underpass_P.upk");
        installedSlots_ = context.services.workshop->InstalledSlots(cooked);
        if (!manualArenaChosen_) {
            s.replacementArena = backend::workshop::PickPreferredArena(
                arenas_, installedSlots_, s.replacementArena);
        }
    }
    if (arenas_.empty()) arenas_.push_back("Labs_Underpass_P.upk");

    // --- header -----------------------------------------------------------
    {
        const std::vector<PageAction> actions = {
            {"##restoreArena", "Restore arena", icons::Icon::None, ButtonVariant::Secondary,
             busy, busy ? "Wait for the current Workshop operation to finish" : nullptr},
        };
        const ImRect header =
            TakeTop(area, PageHeaderHeight(app::PageDescription(app::PageId::WorkshopMaps), width));
        const int clicked = PageHeader(header, "Workshop Maps",
                                       app::PageDescription(app::PageId::WorkshopMaps), actions);
        if (clicked == 0) {
            auto* workshop = context.services.workshop;
            operation_ = Operation::Restore;
            operationArena_ = s.replacementArena;
            const std::string arena = operationArena_;
            LogInfo("Workshop", "Restoring the original " + arena + ".");
            operationTask_ = std::async(std::launch::async, [workshop, cooked, arena] {
                const bool ok = workshop->Restore(cooked, arena);
                return std::make_pair(ok, ok ? std::string{} : workshop->LastError());
            });
        }
    }

    // --- toolbar ----------------------------------------------------------
    {
        ImRect row = TakeTop(area, SearchFieldHeight());
        const ImRect sortBox = TakeRight(row, std::round(180.0f * scale));
        row.Max.x -= m.md;
        const ImRect categoryBox = TakeRight(row, std::round(230.0f * scale));
        row.Max.x -= m.md;

        DropdownOptions sortOptions;
        sortOptions.leadingIcon = icons::Icon::Sliders;
        if (Dropdown("##mapSort", sortBox, SortOptions(), s.sortIndex, sortOptions)) {
            s.page = 0;
        }
        int arenaIndex = 0;
        std::vector<std::string> arenaLabels;
        arenaLabels.reserve(arenas_.size());
        for (size_t i = 0; i < arenas_.size(); ++i) {
            if (arenas_[i] == s.replacementArena) arenaIndex = static_cast<int>(i);
            std::string entryLabel = backend::workshop::ArenaDisplayLabel(arenas_[i]);
            std::string occupiedName;
            for (const auto& slot : installedSlots_) {
                if (slot.arenaFile == arenas_[i]) {
                    occupiedName = slot.mapName;
                    break;
                }
            }
            if (!occupiedName.empty()) {
                entryLabel += " · " + occupiedName;
            } else if (!backend::workshop::FreeplaySupportedArena(arenas_[i])) {
                entryLabel += " (Labs mode)";
            }
            arenaLabels.push_back(std::move(entryLabel));
        }
        DropdownOptions categoryOptions; categoryOptions.leadingIcon=icons::Icon::Workshop;
        categoryOptions.disabled = busy;
        if (Dropdown("##replacementArena", categoryBox, arenaLabels, arenaIndex, categoryOptions)) {
            s.replacementArena = arenas_[arenaIndex];
            manualArenaChosen_ = true;
        }
        SearchFieldOptions search;
        search.placeholder = "Search maps and authors";
        if (SearchField("##mapSearch", row, s.search, search)) {
            s.page = 0;
        }
        SkipTop(area, m.md);
    }

    // --- pre-installed in-game slots strip --------------------------------
    {
        const backend::WorkshopOverlaySettings overlayCfg =
            backend::workshop::LoadWorkshopOverlaySettings();
        const auto pendingInstalls = context.services.workshop->PendingInstalls(cooked);
        const float stripPad = m.md;
        const int slotCount = static_cast<int>(installedSlots_.size());
        const float headerRowH = std::round(28.0f * scale);
        const float chipRowH = ButtonHeight(ButtonSize::Small);
        const float stripH = slotCount > 0
            ? (stripPad * 2.0f + headerRowH + m.xs + chipRowH)
            : (stripPad * 2.0f + headerRowH);
        const ImRect strip = TakeTop(area, stripH);
        Surface(strip);
        ImRect inner = Inset(strip, m.lg, stripPad);
        const ImRect topLine = TakeTop(inner, headerRowH);
        std::string hotkeyText = overlayCfg.enabled
            ? ("In-game switcher: " + backend::workshop::WorkshopHotkeyLabel(overlayCfg.toggleVk))
            : "In-game switcher disabled (enable in Overlays)";
        if (!pendingInstalls.empty()) {
            hotkeyText += "  ·  " + std::to_string(pendingInstalls.size()) +
                          " queued (auto-installs when RL closes)";
        }
        if (slotCount == 0) {
            draw::TextIn(dl, type::Role::Secondary, topLine, c.textSecondary,
                         "Install maps onto different Labs arenas below, then press the hotkey in-game to switch & launch.",
                         draw::Align::Left);
            draw::TextIn(dl, type::Role::Caption, topLine, c.accent, hotkeyText.c_str(),
                         draw::Align::Right);
        } else {
            char titleBuf[144];
            std::snprintf(titleBuf, sizeof(titleBuf),
                          "Pre-installed in-game slots (%d)  ·  %s", slotCount, hotkeyText.c_str());
            ButtonOptions restoreAllOpt;
            restoreAllOpt.size = ButtonSize::Small;
            restoreAllOpt.variant = ButtonVariant::Ghost;
            restoreAllOpt.disabled = busy;
            const float allW = ButtonWidth("Restore all", restoreAllOpt);
            const ImRect allBtnRect(topLine.Max.x - allW, topLine.Min.y, topLine.Max.x, topLine.Max.y);
            draw::TextIn(dl, type::Role::CardTitle,
                         ImRect(topLine.Min.x, topLine.Min.y, allBtnRect.Min.x - m.md, topLine.Max.y),
                         c.textPrimary, titleBuf, draw::Align::Left);
            if (Button("##restoreAllSlots", allBtnRect, "Restore all", restoreAllOpt)) {
                auto* workshop = context.services.workshop;
                operation_ = Operation::RestoreAll;
                LogInfo("Workshop", "Restoring all pre-installed Workshop arenas.");
                operationTask_ = std::async(std::launch::async, [workshop, cooked] {
                    const bool ok = workshop->RestoreAll(cooked);
                    return std::make_pair(ok, ok ? std::string{} : workshop->LastError());
                });
            }
            SkipTop(inner, m.xs);
            const ImRect slotsRow = TakeTop(inner, chipRowH);
            float cx = slotsRow.Min.x;
            for (int si = 0; si < slotCount; ++si) {
                const auto& slot = installedSlots_[si];
                std::string chip = slot.arenaLabel + ": " + slot.mapName;
                if (chip.size() > 34) chip = chip.substr(0, 31) + "...";
                ButtonOptions chipBtn;
                chipBtn.size = ButtonSize::Small;
                chipBtn.variant = ButtonVariant::Secondary;
                chipBtn.leadingIcon = icons::Icon::Close;
                chipBtn.disabled = busy;
                const float cw = std::min(ButtonWidth(chip.c_str(), chipBtn), slotsRow.GetWidth() * 0.48f);
                if (cx + cw > slotsRow.Max.x) break;
                char chipId[48];
                std::snprintf(chipId, sizeof(chipId), "##slotRestore%d", si);
                if (Button(chipId, ImRect(cx, slotsRow.Min.y, cx + cw, slotsRow.Max.y), chip.c_str(), chipBtn)) {
                    auto* workshop = context.services.workshop;
                    operation_ = Operation::Restore;
                    operationArena_ = slot.arenaFile;
                    const std::string arena = operationArena_;
                    LogInfo("Workshop", "Restoring " + arena + ".");
                    operationTask_ = std::async(std::launch::async, [workshop, cooked, arena] {
                        const bool ok = workshop->Restore(cooked, arena);
                        return std::make_pair(ok, ok ? std::string{} : workshop->LastError());
                    });
                }
                cx += cw + m.sm;
            }
        }
        SkipTop(area, m.lg);
    }

    // --- query ------------------------------------------------------------
    const std::vector<backend::WorkshopMap>& maps = context.services.workshop->All();
    const std::string needle = Lower(s.search);
    std::vector<int> matches;
    for (int i = 0; i < static_cast<int>(maps.size()); ++i) {
        // Shared Workshop Textures is a utility, prepared automatically by InstallMap.
        if (maps[i].id == "96") continue;
        if (s.categoryFilter > 0 && maps[i].category != CategoryFilters()[s.categoryFilter]) {
            continue;
        }
        if (!needle.empty() && Lower(maps[i].name).find(needle) == std::string::npos &&
            Lower(maps[i].author).find(needle) == std::string::npos) {
            continue;
        }
        matches.push_back(i);
    }
    std::stable_sort(matches.begin(), matches.end(), [&](int a, int b) {
        switch (s.sortIndex) {
            case 1: return Lower(maps[a].name) < Lower(maps[b].name);
            case 3: return maps[a].sizeMb < maps[b].sizeMb;
            case 2:
            case 0:
            default: return maps[a].subscribers > maps[b].subscribers;
        }
    });

    const int total = static_cast<int>(matches.size());
    const int pageCount = std::max(1, (total + kPageSize - 1) / kPageSize);
    s.page = std::clamp(s.page, 0, pageCount - 1);

    // --- cards ------------------------------------------------------------
    area.Max.y = content.Max.y - m.pagePadY;
    const ImRect footer = TakeBottom(area, PaginationHeight() + m.xl);

    ImGui::SetCursorScreenPos(area.Min);
    ScrollAreaOptions scrollOptions;
    scrollOptions.showScrolledDivider = true;
    scrollOptions.fadeEdges = true;
    if (BeginScrollArea("##mapScroll", area.GetSize(), scrollOptions)) {
        // The scroll area is its own ImGui window; take its draw list, not the
        // page's, so cards are clipped to the scrolling viewport.
        dl = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float listWidth = area.GetWidth() - m.xl;

        if (total == 0) {
            EmptyStateOptions empty;
            empty.icon = icons::Icon::Workshop;
            empty.title = "No maps match your search";
            empty.description = "Try a different term, or reset the category filter.";
            empty.actionLabel = "Reset filters";
            const ImRect box(origin.x, origin.y, origin.x + listWidth,
                             origin.y + std::max(area.GetHeight() - m.x4l, 260.0f * scale));
            if (EmptyState("##mapsEmpty", box, empty)) {
                s.search.clear();
                s.categoryFilter = 0;
            }
            ReserveSpace(ImVec2(listWidth, box.GetHeight()));
        } else {
            const GridSpec grid =
                ComputeGrid(listWidth, std::round(300.0f * scale), m.md, 1, 3);
            const float cardHeight = std::round(258.0f * scale);
            const int first = s.page * kPageSize;
            const int last = std::min(total, first + kPageSize);

            for (int i = first; i < last; ++i) {
                const int index = i - first;
                const int column = index % grid.columns;
                const int row = index / grid.columns;
                const ImRect card(origin.x + (grid.cellWidth + grid.gap) * column,
                                  origin.y + (cardHeight + grid.gap) * row,
                                  origin.x + (grid.cellWidth + grid.gap) * column +
                                      grid.cellWidth,
                                  origin.y + (cardHeight + grid.gap) * row + cardHeight);
                if (!InView(card)) {
                    continue;
                }
                const backend::WorkshopMap& map = maps[matches[i]];

                char id[48];
                std::snprintf(id, sizeof(id), "##map%d", i);
                const Interaction state = Interactive(id, Snap(card));
                const bool selected = s.selectedMapId == map.id;

                draw::Rect(dl, state.bounds,
                           theme::Mix(c.surface, c.surfaceHover, state.hover), m.radiusSm);
                draw::RectOutline(dl, state.bounds,
                                  theme::Mix(theme::Mix(c.border, c.borderStrong, state.hover),
                                             c.accent, selected ? 1.0f : 0.0f),
                                  m.radiusSm);
                draw::FocusRing(dl, state.bounds, m.radiusSm, state.focus);
                if (state.pressed) {
                    s.selectedMapId = map.id;
                }

                ImRect inner = Inset(state.bounds, m.md, m.md);
                const ImRect thumb(inner.Min.x, inner.Min.y, inner.Max.x,
                                   inner.Min.y + std::round(126.0f * scale));
                DrawThumbnail(dl, thumb, map, context);

                ImRect text = inner;
                text.Min.y = thumb.Max.y + m.md;

                float y = text.Min.y;
                draw::TextIn(dl, type::Role::CardTitle,
                             ImRect(text.Min.x, y, text.Max.x,
                                    y + type::LineHeight(type::Role::CardTitle)),
                             c.textPrimary, map.name.c_str(), draw::Align::Left, false);
                y += type::LineHeight(type::Role::CardTitle) + m.xxs;

                char byline[128];
                std::snprintf(byline, sizeof(byline), "by %s", map.author.c_str());
                draw::TextIn(dl, type::Role::Caption,
                             ImRect(text.Min.x, y, text.Max.x,
                                    y + type::LineHeight(type::Role::Caption)),
                             c.textTertiary, byline, draw::Align::Left);
                y += type::LineHeight(type::Role::Caption) + m.sm;

                draw::TextWrapped(dl, type::Role::Secondary, ImVec2(text.Min.x, y),
                                  text.GetWidth(), c.textSecondary, map.description.c_str());

                // Footer strip: metadata on the left, install control on the right.
                const ImRect bottom(inner.Min.x, inner.Max.y - ButtonHeight(ButtonSize::Small),
                                    inner.Max.x, inner.Max.y);

                std::string slotBadge;
                for (const auto& slot : installedSlots_) {
                    if (slot.mapId == map.id) {
                        slotBadge = slot.arenaLabel;
                        break;
                    }
                }
                char meta[96];
                if (!slotBadge.empty()) {
                    std::snprintf(meta, sizeof(meta), "In %s", slotBadge.c_str());
                } else {
                    std::snprintf(meta, sizeof(meta), "Map #%s   \xC2\xB7   BakkesPlugins", map.id.c_str());
                }
                draw::TextIn(dl, type::Role::Caption, bottom,
                             slotBadge.empty() ? c.textTertiary : c.accent, meta, draw::Align::Left);

                ButtonOptions install;
                install.size = ButtonSize::Small;
                install.variant =
                    map.installed ? ButtonVariant::Subtle : ButtonVariant::Secondary;
                install.leadingIcon =
                    map.installed ? icons::Icon::Check : icons::Icon::Download;
                const bool installingThis = busy && operation_ == Operation::Install &&
                                            operationMapId_ == map.id;
                install.disabled = busy;
                const std::string status=installingThis?context.services.workshop->OperationStatus():std::string{};
                const std::string label = installingThis ? (status.empty()?"Working...":status) :
                                    map.installed ? "Reinstall" : "Install";
                const float buttonWidth = std::min(ButtonWidth(label.c_str(), install),bottom.GetWidth()*.62f);

                char buttonId[48];
                std::snprintf(buttonId, sizeof(buttonId), "##install%d", i);
                if (Button(buttonId,
                           ImRect(bottom.Max.x - buttonWidth, bottom.Min.y, bottom.Max.x,
                                  bottom.Max.y),
                           label.c_str(), install)) {
                    auto* workshop = context.services.workshop;
                    operation_ = Operation::Install;
                    operationMapId_ = map.id;
                    operationMapName_ = map.name;
                    operationArena_ = s.replacementArena;
                    LogInfo("Workshop", "Downloading " + map.name + " from BakkesPlugins.");
                    const std::string mapId = operationMapId_;
                    const std::string arena = operationArena_;
                    operationTask_ = std::async(std::launch::async,
                        [workshop, mapId, cooked, arena] {
                            const bool ok = workshop->Install(mapId, cooked, arena);
                            return std::make_pair(ok, ok ? std::string{} : workshop->LastError());
                        });
                }
            }
            const int rows = (last - first + grid.columns - 1) / grid.columns;
            ReserveSpace(ImVec2(listWidth, (cardHeight + grid.gap) * rows + m.xl));
        }
    }
    EndScrollArea();
    dl = ImGui::GetWindowDrawList();

    // Opaque band so scrolled cards pass behind the pager rather than through it.
    draw::Rect(dl, footer, c.canvas);
    draw::HDivider(dl, footer.Min.x, footer.Max.x, footer.Min.y, c.borderSubtle);
    Pagination("##mapPages",
               ImRect(footer.Min.x, footer.Min.y + m.xl, footer.Max.x, footer.Max.y), s.page,
               kPageSize, total, "maps");
}

}  // namespace rs::ui
