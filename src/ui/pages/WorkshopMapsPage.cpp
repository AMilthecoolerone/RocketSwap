#include "ui/pages/WorkshopMapsPage.h"
#include "backend/WorkshopSlots.h"
#include "ui/ConsoleLog.h"
#include "ui/WorkshopFormat.h"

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

enum SortIndex { kMostDownloaded, kTopRated, kRecentlyUpdated, kNameAZ, kSmallest, kSortCount };

const std::vector<std::string>& SortOptions() {
    static const std::vector<std::string> options = {
        "Most downloaded", "Top rated", "Recently updated", "Name A\xE2\x80\x93Z", "Smallest download"};
    return options;
}

std::string Lower(const std::string& value) {
    std::string out = value;
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

// Breaks `text` into at most `maxLines` lines that fit `width`, ending the last
// one with an ellipsis when the text is longer, so cards keep one height.
std::vector<std::string> ClampLines(type::Role role, const std::string& text, float width,
                                    int maxLines) {
    std::vector<std::string> lines;
    std::string current;
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t space = text.find(' ', at);
        const std::string word = text.substr(at, space == std::string::npos ? std::string::npos : space - at);
        at = space == std::string::npos ? text.size() : space + 1;
        if (word.empty()) continue;
        const std::string candidate = current.empty() ? word : current + " " + word;
        if (draw::TextSize(role, candidate.c_str()).x <= width || current.empty()) {
            current = candidate;
            continue;
        }
        lines.push_back(current);
        current = word;
        if (static_cast<int>(lines.size()) == maxLines) break;
    }
    if (static_cast<int>(lines.size()) < maxLines && !current.empty()) {
        lines.push_back(current);
        current.clear();
    }
    const bool cut = at < text.size() || !current.empty();
    for (std::string& line : lines) {
        if (draw::TextSize(role, line.c_str()).x > width) line = draw::Truncate(role, line.c_str(), width);
    }
    if (cut && !lines.empty()) {
        lines.back() = draw::Truncate(role, (lines.back() + "\xE2\x80\xA6").c_str(), width);
    }
    return lines;
}

// A thin progress track. A negative fraction shows a moving segment instead,
// for steps that report no measurable progress.
void ProgressBar(ImDrawList* dl, const ImRect& track, float fraction) {
    const theme::Palette& c = theme::C();
    const float radius = track.GetHeight() * 0.5f;
    draw::Rect(dl, track, c.surfaceInset, radius);
    if (fraction >= 0.0f) {
        const float w = std::max(track.GetHeight(), track.GetWidth() * std::clamp(fraction, 0.0f, 1.0f));
        draw::Rect(dl, ImRect(track.Min, ImVec2(track.Min.x + w, track.Max.y)), c.accent, radius);
        return;
    }
    const float span = track.GetWidth() * 0.3f;
    const float t = static_cast<float>(std::fmod(ImGui::GetTime() * 0.8, 1.0));
    const float x0 = track.Min.x - span + (track.GetWidth() + span) * t;
    dl->PushClipRect(track.Min, track.Max, true);
    draw::Rect(dl, ImRect(x0, track.Min.y, x0 + span, track.Max.y), c.accent, radius);
    dl->PopClipRect();
}

// A dark pill over artwork, used for ratings, downloads and the slot badge.
float ImagePillWidth(icons::Icon icon, const char* label) {
    const theme::Metrics& m = theme::M();
    const float iconSize = type::LineHeight(type::Role::Badge) - 2.0f;
    return m.sm + (icon != icons::Icon::None ? iconSize + m.xs : 0.0f) +
           draw::TextSize(type::Role::Badge, label).x + m.sm;
}

float ImagePill(ImDrawList* dl, const ImVec2& topLeft, icons::Icon icon, const char* label,
                ImU32 iconColor, ImU32 fill) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float h = type::LineHeight(type::Role::Badge) + m.xs * 2.0f;
    const float iconSize = h - m.xs * 2.0f - 2.0f;
    const float w = ImagePillWidth(icon, label);
    const ImRect pill(topLeft, ImVec2(topLeft.x + w, topLeft.y + h));
    draw::Rect(dl, pill, fill, m.radiusPill);
    float x = pill.Min.x + m.sm;
    if (icon != icons::Icon::None) {
        icons::DrawCentered(dl, icon, ImVec2(x + iconSize * 0.5f, pill.GetCenter().y), iconSize, iconColor);
        x += iconSize + m.xs;
    }
    draw::TextIn(dl, type::Role::Badge, ImRect(x, pill.Min.y, pill.Max.x, pill.Max.y), c.textPrimary,
                 label, draw::Align::Left);
    return w;
}

void DrawArtwork(ImDrawList* dl, const ImRect& box, const std::string& thumbnailPath,
                 PageContext& context, float rounding) {
    const theme::Palette& c = theme::C();
    draw::Rect(dl, box, c.surfaceInset, rounding);
    const platform::Texture texture = context.Image(thumbnailPath);
    if (texture.valid()) draw::ImageCover(dl, texture.id, texture.size, box, rounding);
    else icons::DrawCentered(dl, icons::Icon::Workshop, box.GetCenter(),
                             std::min(box.GetWidth(), box.GetHeight()) * 0.36f, c.textDisabled);
}

// Map artwork with its stats over a soft scrim, and the slot it is in.
void DrawThumbnail(ImDrawList* dl, const ImRect& box, const backend::WorkshopMap& map,
                   const std::string& slotLabel, PageContext& context) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    DrawArtwork(dl, box, map.thumbnailPath, context, m.radiusMd);
    draw::RectOutline(dl, box, c.borderSubtle, m.radiusMd);

    const ImU32 pillFill = theme::Hex(0x05070A, 0.72f);
    const std::string downloads = map.subscribers > 0 ? workshopfmt::CompactCount(map.subscribers) : "";
    char rating[16] = "";
    if (map.rating > 0.0f) std::snprintf(rating, sizeof(rating), "%.1f", map.rating);
    if (!downloads.empty() || rating[0]) {
        const float pillH = type::LineHeight(type::Role::Badge) + m.xs * 2.0f;
        const float scrimH = std::round(box.GetHeight() * 0.42f);
        dl->PushClipRect(box.Min, box.Max, true);
        dl->AddRectFilledMultiColor(ImVec2(box.Min.x, box.Max.y - scrimH), box.Max,
                                    IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0),
                                    theme::Hex(0x05070A, 0.70f), theme::Hex(0x05070A, 0.70f));
        dl->PopClipRect();
        float x = box.Min.x + m.sm;
        const float y = box.Max.y - m.sm - pillH;
        if (rating[0]) {
            x += ImagePill(dl, ImVec2(x, y), icons::Icon::Star, rating, theme::Hex(0xF5C451), pillFill) + m.xs;
        }
        if (!downloads.empty()) {
            ImagePill(dl, ImVec2(x, y), icons::Icon::Download, downloads.c_str(), c.textSecondary, pillFill);
        }
    }
    if (!slotLabel.empty()) {
        const std::string label = "In " + slotLabel;
        const float pillW = ImagePillWidth(icons::Icon::CheckCircle, label.c_str());
        ImagePill(dl, ImVec2(box.Max.x - m.sm - pillW, box.Min.y + m.sm), icons::Icon::CheckCircle,
                  label.c_str(), c.success, pillFill);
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
                          (operationMapName_ + " is in " +
                           backend::workshop::ArenaDisplayLabel(operationArena_) +
                           ". The original arena is backed up.").c_str());
                LogInfo("Workshop", "Installed " + operationMapName_ + " into " +
                                        operationArena_ + ".");
            } else {
                PushToast(ToastTone::Error, "Installation failed", result.second.c_str());
                LogError("Workshop", result.second);
            }
        } else if (hadRestoreAll) {
            if (result.first) {
                PushToast(ToastTone::Success, "All arenas restored",
                          "Every in-game slot is back to its original arena.");
                LogInfo("Workshop", "Restored all pre-installed Labs arenas.");
            } else {
                PushToast(ToastTone::Error, "Restore failed", result.second.c_str());
                LogError("Workshop", result.second);
            }
        } else {
            if (result.first) {
                PushToast(ToastTone::Success, "Arena restored",
                          (backend::workshop::ArenaDisplayLabel(operationArena_) +
                           " is back to the original arena.").c_str());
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

        if (s.sortIndex < 0 || s.sortIndex >= kSortCount) s.sortIndex = kMostDownloaded;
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
        if (!needle.empty() && Lower(maps[i].name).find(needle) == std::string::npos &&
            Lower(maps[i].author).find(needle) == std::string::npos &&
            Lower(maps[i].description).find(needle) == std::string::npos) {
            continue;
        }
        matches.push_back(i);
    }
    std::stable_sort(matches.begin(), matches.end(), [&](int a, int b) {
        const backend::WorkshopMap& x = maps[a];
        const backend::WorkshopMap& y = maps[b];
        switch (s.sortIndex) {
            case kTopRated:
                if (x.rating != y.rating) return x.rating > y.rating;
                if (x.ratingCount != y.ratingCount) return x.ratingCount > y.ratingCount;
                return x.subscribers > y.subscribers;
            case kRecentlyUpdated: return x.updated > y.updated;
            case kNameAZ: return Lower(x.name) < Lower(y.name);
            case kSmallest:
                // Maps with an unknown size go last.
                if ((x.sizeMb > 0.0f) != (y.sizeMb > 0.0f)) return x.sizeMb > 0.0f;
                return x.sizeMb < y.sizeMb;
            case kMostDownloaded:
            default: return x.subscribers > y.subscribers;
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
            empty.description = "Try another name or author.";
            empty.actionLabel = "Clear search";
            const ImRect box(origin.x, origin.y, origin.x + listWidth,
                             origin.y + std::max(area.GetHeight() - m.x4l, 260.0f * scale));
            if (EmptyState("##mapsEmpty", box, empty)) {
                s.search.clear();
            }
            ReserveSpace(ImVec2(listWidth, box.GetHeight()));
        } else {
            const GridSpec grid =
                ComputeGrid(listWidth, std::round(300.0f * scale), m.md, 1, 4);
            const float thumbH = std::round(132.0f * scale);
            const float descLineH = type::LineHeight(type::Role::Secondary);
            const float cardHeight = std::round(m.md * 2.0f + thumbH + m.md +
                                                type::LineHeight(type::Role::CardTitle) + m.xxs +
                                                type::LineHeight(type::Role::Caption) + m.sm +
                                                descLineH * 2.0f + m.md +
                                                ButtonHeight(ButtonSize::Small));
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
                const bool installingThis = busy && operation_ == Operation::Install &&
                                            operationMapId_ == map.id;

                draw::Rect(dl, state.bounds,
                           theme::Mix(c.surface, c.surfaceHover, state.hover), m.radiusMd);
                // Only an install in progress is outlined; clicking a card does not
                // leave a highlight behind.
                draw::RectOutline(dl, state.bounds,
                                  theme::Mix(theme::Mix(c.border, c.borderStrong, state.hover),
                                             c.accent, installingThis ? 1.0f : 0.0f),
                                  m.radiusMd);

                std::string slotLabel;
                for (const auto& slot : installedSlots_) {
                    if (slot.mapId == map.id) {
                        slotLabel = slot.arenaLabel;
                        break;
                    }
                }

                ImRect inner = Inset(state.bounds, m.md, m.md);
                const ImRect thumb = TakeTop(inner, thumbH);
                DrawThumbnail(dl, thumb, map, slotLabel, context);
                SkipTop(inner, m.md);

                const std::string title = draw::Truncate(type::Role::CardTitle, map.name.c_str(), inner.GetWidth());
                draw::TextIn(dl, type::Role::CardTitle, TakeTop(inner, type::LineHeight(type::Role::CardTitle)),
                             c.textPrimary, title.c_str(), draw::Align::Left, false);
                SkipTop(inner, m.xxs);
                const std::string byline = map.author.empty() ? "Unknown author" : "by " + map.author;
                draw::TextIn(dl, type::Role::Caption, TakeTop(inner, type::LineHeight(type::Role::Caption)),
                             map.author.empty() ? c.textDisabled : c.textTertiary,
                             draw::Truncate(type::Role::Caption, byline.c_str(), inner.GetWidth()).c_str(),
                             draw::Align::Left);
                SkipTop(inner, m.sm);

                const ImRect desc = TakeTop(inner, descLineH * 2.0f);
                if (map.description.empty()) {
                    draw::Text(dl, type::Role::Secondary, desc.Min, c.textDisabled, "No description yet.");
                } else {
                    float y = desc.Min.y;
                    for (const std::string& line : ClampLines(type::Role::Secondary, map.description,
                                                              desc.GetWidth(), 2)) {
                        draw::Text(dl, type::Role::Secondary, ImVec2(desc.Min.x, y), c.textSecondary, line.c_str());
                        y += descLineH;
                    }
                }

                // Footer: size and date on the left, install control on the right.
                const ImRect bottom(inner.Min.x, inner.Max.y - ButtonHeight(ButtonSize::Small),
                                    inner.Max.x, inner.Max.y);
                ButtonOptions install;
                install.size = ButtonSize::Small;
                install.variant = slotLabel.empty() ? ButtonVariant::Secondary : ButtonVariant::Ghost;
                install.leadingIcon = slotLabel.empty() ? icons::Icon::Download : icons::Icon::Refresh;
                install.disabled = busy;
                const std::string status =
                    installingThis ? context.services.workshop->OperationStatus() : std::string{};
                const float progress = installingThis ? workshopfmt::InstallProgress(status, map.sizeMb) : 0.0f;
                std::string label = slotLabel.empty() ? "Install" : "Reinstall";
                if (installingThis) {
                    char percent[16];
                    std::snprintf(percent, sizeof(percent), "%d%%", static_cast<int>(std::round(progress * 100.0f)));
                    label = progress >= 0.0f ? percent : "Working";
                    install.leadingIcon = icons::Icon::None;
                }
                const float buttonWidth = std::max(ButtonWidth(label.c_str(), install),
                                                   std::round(84.0f * scale));
                const ImRect buttonBox(bottom.Max.x - buttonWidth, bottom.Min.y, bottom.Max.x, bottom.Max.y);
                const ImRect left(bottom.Min.x, bottom.Min.y, buttonBox.Min.x - m.md, bottom.Max.y);

                if (installingThis) {
                    const float textH = type::LineHeight(type::Role::Caption);
                    const float barH = std::max(3.0f, std::round(4.0f * scale));
                    const float top = left.GetCenter().y - (textH + m.xs + barH) * 0.5f;
                    const std::string step = draw::Truncate(type::Role::Caption,
                                                            status.empty() ? "Starting..." : status.c_str(),
                                                            left.GetWidth());
                    draw::Text(dl, type::Role::Caption, ImVec2(left.Min.x, top), c.accent, step.c_str());
                    ProgressBar(dl, ImRect(left.Min.x, top + textH + m.xs, left.Max.x, top + textH + m.xs + barH),
                                progress);
                } else {
                    std::string meta = workshopfmt::Size(map.sizeMb);
                    const std::string when = workshopfmt::MonthYear(map.updated);
                    if (!when.empty()) meta += (meta.empty() ? "Updated " : "  \xC2\xB7  ") + when;
                    if (meta.empty()) meta = "Map #" + map.id;
                    draw::TextIn(dl, type::Role::Caption, left, c.textTertiary,
                                 draw::Truncate(type::Role::Caption, meta.c_str(), left.GetWidth()).c_str(),
                                 draw::Align::Left);
                }

                char buttonId[48];
                std::snprintf(buttonId, sizeof(buttonId), "##install%d", i);
                if (Button(buttonId, buttonBox, label.c_str(), install)) {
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
