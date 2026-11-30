#include "ui/pages/PingDiagnosticsPage.h"
#include <windows.h>
#include <algorithm>
#include <fstream>
#include <iterator>
#include <cmath>
#include <nlohmann/json.hpp>
#include "ui/components/Toggle.h"
#include "ui/components/Button.h"
#include "ui/components/Panel.h"
#include "ui/components/SearchField.h"
#include "ui/components/SegmentedControl.h"

#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {
int ParsePing(const std::string& text) {
    if (text.empty() || text.size() > 3 || !std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; })) return -1;
    return std::stoi(text);
}
}

PingDiagnosticsPage::PingDiagnosticsPage() {
    try {
        wchar_t local[32768]{};
        const DWORD count = GetEnvironmentVariableW(L"LOCALAPPDATA", local, 32768);
        if (!count || count >= 32768) return;
        std::ifstream stream(std::filesystem::path(local) / L"RocketSwapRS/PingControl/settings.json");
        nlohmann::json saved; stream >> saved;
        stream.close(); // Release the Windows file handle before atomic replacement below.
        // Only restore settings written by the persistent UI, not old test runs.
        if (saved.value("preferencesVersion", 0) != 1) return;
        pingMode_ = saved.value("mode", 0);
        fixedPing_ = saved.value("fixed", 999);
        minimumPing_ = saved.value("rangeMinimum", 900);
        maximumPing_ = saved.value("rangeMaximum", 999);
        if ((pingMode_ != 0 && pingMode_ != 1) || fixedPing_ < 0 || fixedPing_ > 999 ||
            minimumPing_ < 0 || maximumPing_ > 999 || minimumPing_ > maximumPing_) {
            pingMode_ = 0; fixedPing_ = 999; minimumPing_ = 900; maximumPing_ = 999;
            return;
        }
        fixedText_ = std::to_string(fixedPing_);
        minimumText_ = std::to_string(minimumPing_);
        maximumText_ = std::to_string(maximumPing_);
        if (SavePingSettings(saved.value("enabled", false)))
            pingStatus_ = pingEnabled_ ? "Saved. Applies on your next launch." : "Off.";
    } catch (...) { /* Missing or invalid preferences leave the feature off. */ }
}
bool PingDiagnosticsPage::SavePingSettings(bool enabled) {
    try {
        wchar_t local[32768]{};
        const DWORD count = GetEnvironmentVariableW(L"LOCALAPPDATA", local, 32768);
        if (!count || count >= 32768) return false;
        const auto root = std::filesystem::path(local) / L"RocketSwapRS/PingControl";
        std::filesystem::create_directories(root);
        const auto path = root / L"settings.json";
        const auto staged = root / (L"settings-" + std::to_wstring(GetCurrentProcessId()) + L".tmp");
        int savedMinimum = minimumPing_, savedMaximum = maximumPing_;
        if (savedMinimum > savedMaximum) {
            // Off must always work, even while the range is half edited.
            savedMinimum = 900; savedMaximum = 999;
            try {
                std::ifstream previous(path); nlohmann::json old; previous >> old;
                const int low = old.value("rangeMinimum", 900), high = old.value("rangeMaximum", 999);
                if (low >= 0 && low <= high && high <= 999) { savedMinimum = low; savedMaximum = high; }
            } catch (...) { }
        }
        const int minimum = pingMode_ == 0 ? fixedPing_ : minimumPing_;
        const int maximum = pingMode_ == 0 ? fixedPing_ : maximumPing_;
        {
            std::ofstream stream(staged, std::ios::binary | std::ios::trunc);
            stream << "{\"ownerProcessId\":" << GetCurrentProcessId()
                << ",\"enabled\":" << (enabled ? "true" : "false")
                << ",\"privateTest\":false,\"nativeVersion\":1"
                << ",\"minimum\":" << minimum << ",\"maximum\":" << maximum
                << ",\"preferencesVersion\":1,\"mode\":" << pingMode_
                << ",\"fixed\":" << fixedPing_ << ",\"rangeMinimum\":" << savedMinimum
                << ",\"rangeMaximum\":" << savedMaximum << "}";
            stream.flush();
            if (!stream.good()) return false;
        }
        if (!MoveFileExW(staged.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return false;
        if (enabled) {
            std::error_code error;
            std::filesystem::remove(root / (L"status-" + std::to_wstring(GetCurrentProcessId()) + L".txt"), error);
        }
        pingEnabled_ = enabled;
        return true;
    } catch (...) { return false; }
}
void PingDiagnosticsPage::PollPingStatus() {
    if (ImGui::GetTime() - lastPingPoll_ < 0.5) return;
    lastPingPoll_ = ImGui::GetTime();
    wchar_t local[32768]{};
    const DWORD count = GetEnvironmentVariableW(L"LOCALAPPDATA", local, 32768);
    if (!count || count >= 32768) return;
    const auto path = std::filesystem::path(local) / L"RocketSwapRS/NativePing/session.json";
    try {
        std::ifstream stream(path); nlohmann::json session; stream >> session;
        const int minimum = pingMode_ == 0 ? fixedPing_ : minimumPing_;
        const int maximum = pingMode_ == 0 ? fixedPing_ : maximumPing_;
        const auto& applied = session.at("settings");
        pingStatus_ = pingEnabled_ && applied.at("minimum") == minimum && applied.at("maximum") == maximum
            ? "Active for this launch." : "Saved. Restart Rocket League to apply.";
    } catch (...) {
        pingStatus_ = pingEnabled_ ? "Saved. Applies on your next launch." : "Off.";
    }
}
void PingDiagnosticsPage::Draw(const ImRect& content, PageContext& context) {
    (void)context;
    PollPingStatus();
    const auto& m = theme::M(); const auto& c = theme::C(); const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##pingDiagnostic", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = MiscToolColumn(content.GetWidth());
    auto* dl = ImGui::GetWindowDrawList();

    const float headerH = std::round(44.0f * scale);
    const float labelHeight = type::LineHeight(type::Role::Caption);
    const float inputBlockH = labelHeight + m.xs + SearchFieldHeight();
    const float statusH = std::round(44.0f * scale);
    const float noteH = type::LineHeight(type::Role::Caption);
    const float settingsHeight = m.lg * 2.0f + headerH + m.md + inputBlockH + m.sm + noteH + m.md + statusH;
    ImRect settingsPanel = TakeTop(area, settingsHeight);
    Surface(settingsPanel);
    ImRect settings = Inset(settingsPanel, m.xl, m.lg);

    // Unified header bar: Enable toggle on left, Fixed / Range mode buttons on right
    ImRect header = TakeTop(settings, headerH);
    bool edited = false;
    ButtonOptions rangeOpt;
    rangeOpt.size = ButtonSize::Small;
    rangeOpt.variant = pingMode_ == 1 ? ButtonVariant::Primary : ButtonVariant::Secondary;
    ButtonOptions fixedOpt;
    fixedOpt.size = ButtonSize::Small;
    fixedOpt.variant = pingMode_ == 0 ? ButtonVariant::Primary : ButtonVariant::Secondary;
    const float rangeW = ButtonWidth("Random range", rangeOpt);
    const float fixedW = ButtonWidth("Fixed ping", fixedOpt);
    const float btnH = ButtonHeight(ButtonSize::Small);
    const ImRect rangeBox = RightCenter(header, ImVec2(rangeW, btnH));
    const ImRect fixedBox(rangeBox.Min.x - m.xs - fixedW, rangeBox.Min.y,
                          rangeBox.Min.x - m.xs, rangeBox.Max.y);
    if (Button("##fixedMode", fixedBox, "Fixed ping", fixedOpt)) { pingMode_ = 0; edited = true; }
    if (Button("##randomMode", rangeBox, "Random range", rangeOpt)) { pingMode_ = 1; edited = true; }
    header.Max.x = fixedBox.Min.x - m.lg;

    bool desiredEnabled = pingEnabled_;
    const ImRect toggleBox = LeftCenter(header, ToggleSize());
    const bool toggled = Toggle("##pingEnabled", toggleBox, desiredEnabled);
    draw::TextIn(dl, type::Role::BodyStrong,
                 ImRect(toggleBox.Max.x + m.sm, header.Min.y, header.Max.x, header.Max.y),
                 c.textPrimary, "Enable");

    SkipTop(settings, m.sm);
    RowDivider(settings, 0.f);
    SkipTop(settings, m.sm);

    TextFieldOptions pingField; pingField.placeholder = "0 - 999"; pingField.maxLength = 3;
    ImRect inputs = TakeTop(settings, inputBlockH);
    auto input = [&](const char* id, ImRect bounds, const char* label, std::string& text, int& value) {
        draw::TextIn(dl, type::Role::Caption, TakeTop(bounds, labelHeight), c.textSecondary, label, draw::Align::Left);
        SkipTop(bounds, m.xs);
        if (TextField(id, TakeTop(bounds, SearchFieldHeight()), text, pingField)) {
            const int parsed = ParsePing(text);
            if (parsed >= 0) value = parsed;
            edited = true;
        }
    };
    if (pingMode_ == 0) {
        input("##fixedPing", inputs, "Reported ping (ms)", fixedText_, fixedPing_);
    } else {
        const float half = (inputs.GetWidth() - m.md) * 0.5f;
        ImRect left = TakeLeft(inputs, half); inputs.Min.x += m.md;
        input("##minimumPing", left, "Minimum (ms)", minimumText_, minimumPing_);
        input("##maximumPing", inputs, "Maximum (ms)", maximumText_, maximumPing_);
    }
    SkipTop(settings, m.sm);
    draw::TextIn(dl, type::Role::Caption, TakeTop(settings, noteH), c.textTertiary,
                 pingMode_ == 0
                     ? "Changes the ping reported to other players (0-999 ms). Restart through RocketSwap to apply."
                     : "Picks a value within this range for each report (0-999 ms). Restart through RocketSwap to apply.");
    if (toggled || edited) {
        const bool valid = pingMode_ == 0 ? ParsePing(fixedText_) >= 0
            : ParsePing(minimumText_) >= 0 && ParsePing(maximumText_) >= 0 && minimumPing_ <= maximumPing_;
        if (!valid && !(toggled && !desiredEnabled))
            pingStatus_ = "Invalid value. Last saved settings remain active; enter 0-999 ms.";
        else if (SavePingSettings(desiredEnabled))
            pingStatus_ = "Saved. Restart Rocket League to apply.";
        else
            pingStatus_ = "Could not save the settings. The previous applied state remains in effect.";
    }
    SkipTop(settings, m.md);
    ImRect pingState = TakeTop(settings, statusH);
    Surface(pingState, SurfaceLevel::Inset, m.radiusMd);
    ImRect stateBody = Inset(pingState, m.md, m.xs);
    const char* stateLabel = pingEnabled_ ? "ON" : "OFF";
    const float radius = std::round(3.0f * scale);
    dl->AddCircleFilled(ImVec2(stateBody.Min.x + radius, std::round(stateBody.GetCenter().y)), radius,
                       pingEnabled_ ? c.accent : c.textTertiary);
    stateBody.Min.x += radius * 2.0f + m.sm;
    const float labelWidth = std::ceil(draw::TextSize(type::Role::Caption, stateLabel).x);
    draw::TextIn(dl, type::Role::Caption, TakeLeft(stateBody, labelWidth), c.textPrimary, stateLabel, draw::Align::Left);
    stateBody.Min.x += m.md;
    draw::TextIn(dl, type::Role::Caption, stateBody, c.textSecondary, pingStatus_.c_str(), draw::Align::Left);

    ReserveTo(area.Min.y + PageBottomPadding()); EndScrollArea();
}
}
