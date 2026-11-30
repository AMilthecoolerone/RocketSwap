#include "ui/pages/ConsolePage.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "ui/ConsoleLog.h"
#include "ui/components/EmptyState.h"
#include "ui/components/PageHeader.h"
#include "ui/components/Panel.h"
#include "ui/components/Toast.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

struct Columns {
    float time;
    float source;
    float message;
};

Columns ColumnsFor(float scale) {
    return {std::round(76.0f * scale), std::round(112.0f * scale), 0.0f};
}

ImU32 ToneFor(LogLevel level) {
    const theme::Palette& c = theme::C();
    switch (level) {
        case LogLevel::Error: return c.error;
        case LogLevel::Warning: return c.warning;
        default: return c.info;
    }
}

}  // namespace

void ConsolePage::Draw(const ImRect& content, PageContext&) {
    const theme::Metrics& m = theme::M();
    const theme::Palette& c = theme::C();
    const float scale = theme::Active().scale();

    ImRect area = PageContentRect(content, m.pageWideMaxWidth);
    const auto& entries = ConsoleEntries();

    {
        const std::vector<PageAction> actions = {
            {"##copyConsole", "Copy", icons::Icon::None, ButtonVariant::Primary,
             entries.empty(), "Copy console output"},
            {"##clearConsole", "Clear", icons::Icon::None, ButtonVariant::Danger,
             entries.empty(), "Clear console history"}};
        const char* description = "Status, errors and steps to resolve them.";
        const ImRect header = TakeTop(area, PageHeaderHeight(description, area.GetWidth()));
        const int action = PageHeader(header, "Console", description, actions);
        if (action == 0) {
            const std::string text = ConsoleText();
            ImGui::SetClipboardText(text.c_str());
            PushToast(ToastTone::Success, "Console copied",
                      "The current console output is ready to paste.");
        } else if (action == 1) {
            ClearConsole();
        }
    }

    // At-a-glance health replaces the old wall of undifferentiated rows.
    int errors = 0, warnings = 0;
    for (const auto& entry : entries) {
        errors += entry.level == LogLevel::Error;
        warnings += entry.level == LogLevel::Warning;
    }
    const float summaryHeight = std::round(78.0f * scale);
    const float gap = m.md;
    const float cardWidth = (area.GetWidth() - gap * 2.0f) / 3.0f;
    const char* labels[] = {"SYSTEM HEALTH", "ERRORS", "ACTIVITY"};
    const std::string values[] = {
        errors ? "Needs attention" : warnings ? "Warnings" : "All clear",
        std::to_string(errors),
        entries.empty() ? std::string("No events") : std::to_string(entries.size()) + " events"};
    const ImU32 tones[] = {errors ? c.error : warnings ? c.warning : c.success,
                           errors ? c.error : c.textSecondary, c.info};
    for (int i = 0; i < 3; ++i) {
        ImRect card(area.Min.x + i * (cardWidth + gap), area.Min.y,
                    area.Min.x + i * (cardWidth + gap) + cardWidth,
                    area.Min.y + summaryHeight);
        Surface(card);
        ImRect inner = Inset(card, m.xl, m.md);
        draw::Text(ImGui::GetWindowDrawList(), type::Role::Overline, inner.Min,
                   c.textTertiary, labels[i]);
        draw::Text(ImGui::GetWindowDrawList(), type::Role::BodyStrong,
                   ImVec2(inner.Min.x, inner.Min.y + type::LineHeight(type::Role::Overline) + m.sm),
                   tones[i], values[i].c_str());
    }
    SkipTop(area, summaryHeight + m.xl);

    const float available = std::max(0.0f, content.Max.y - m.pagePadY - area.Min.y);
    const float rowHeight = std::round(type::LineHeight(type::Role::Body) + m.xl);
    const float headerHeight = std::round(type::LineHeight(type::Role::Overline) + m.lg * 2.0f);

    // The panel grows with the log and stops at the page edge. A fixed
    // full-height box holding two lines is the single worst shape on a page.
    const float wanted = headerHeight + rowHeight * static_cast<float>(entries.size()) + m.md;
    const float panelHeight =
        std::clamp(wanted, std::round(200.0f * scale), std::max(available, 1.0f));
    ImRect panel = TakeTop(area, panelHeight);
    Surface(panel);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const Columns columns = ColumnsFor(scale);
    const float padX = m.xl;

    // --- column header ----------------------------------------------------
    {
        const ImRect head = TakeTop(panel, headerHeight);
        ImRect inner = Inset(head, padX, 0.0f);
        float x = inner.Min.x;
        draw::TextIn(dl, type::Role::Overline, ImRect(x, head.Min.y, x + columns.time, head.Max.y),
                     c.textTertiary, "Time", draw::Align::Left);
        x += columns.time;
        draw::TextIn(dl, type::Role::Overline,
                     ImRect(x, head.Min.y, x + columns.source, head.Max.y), c.textTertiary,
                     "Source", draw::Align::Left);
        x += columns.source;
        draw::TextIn(dl, type::Role::Overline, ImRect(x, head.Min.y, inner.Max.x, head.Max.y),
                     c.textTertiary, "Message", draw::Align::Left);
        draw::HDivider(dl, head.Min.x, head.Max.x, head.Max.y, c.borderSubtle);
    }

    if (entries.empty()) {
        EmptyStateOptions empty;
        empty.icon = icons::Icon::Info;
        empty.title = "No events yet";
        empty.description = "Actions you take in RocketSwap are recorded here.";
        empty.compact = true;
        EmptyState("##consoleEmpty", panel, empty);
        return;
    }

    ImGui::SetCursorScreenPos(panel.Min);
    ScrollAreaOptions options;
    options.fadeEdges = true;
    if (BeginScrollArea("##consoleScroll", panel.GetSize(), options)) {
        ImDrawList* listDl = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float width = panel.GetWidth();
        const bool wasAtBottom = AtBottom();

        for (size_t i = 0; i < entries.size(); ++i) {
            const ImRect row(origin.x, origin.y + rowHeight * i, origin.x + width,
                             origin.y + rowHeight * (i + 1));
            if (!InView(row)) {
                continue;
            }
            const LogEntry& entry = entries[i];
            const ImU32 tone = ToneFor(entry.level);

            // Zebra striping rather than a divider per row: at log density a
            // rule under every line turns the panel into a ledger.
            if (i % 2 == 1) {
                draw::Rect(listDl, row, theme::WithAlpha(c.surfaceHover, 0.35f), 0.0f);
            }

            ImRect inner = Inset(row, padX, 0.0f);
            const float dot = std::round(5.0f * scale);
            listDl->AddCircleFilled(ImVec2(inner.Min.x + dot * 0.5f, row.GetCenter().y),
                                    dot * 0.5f, tone, 12);

            float x = inner.Min.x + dot + m.md;
            draw::TextIn(listDl, type::Role::Caption,
                         ImRect(x, row.Min.y, x + columns.time, row.Max.y), c.textTertiary,
                         entry.time.c_str(), draw::Align::Left);
            x += columns.time;
            draw::TextIn(listDl, type::Role::Label,
                         ImRect(x, row.Min.y, x + columns.source - m.md, row.Max.y), tone,
                         entry.source.c_str(), draw::Align::Left);
            x += columns.source;
            draw::TextIn(listDl, type::Role::Body, ImRect(x, row.Min.y, inner.Max.x, row.Max.y),
                         c.textPrimary, entry.message.c_str(), draw::Align::Left);
        }
        ReserveSpace(ImVec2(width, rowHeight * static_cast<float>(entries.size())));

        // Follow the tail only while the reader is already there.
        if (wasAtBottom && entries.size() != lastEntryCount_) {
            ScrollToBottom();
        }
    }
    EndScrollArea();
    lastEntryCount_ = entries.size();
}

}  // namespace rs::ui
