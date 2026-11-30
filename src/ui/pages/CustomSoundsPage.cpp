#include "ui/pages/CustomSoundsPage.h"
#include "ui/components/Button.h"
#include "ui/components/Slider.h"
#include "ui/components/Tabs.h"
#include "ui/components/Panel.h"
#include "ui/components/Toast.h"
#include "ui/core/Draw.h"
#include "ui/core/Widget.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"
#include <windows.h>
#include <commdlg.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace rs::ui {
namespace {
std::filesystem::path PickMp3() {
    wchar_t file[32768]{};
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = GetActiveWindow();
    dialog.lpstrFile = file;
    dialog.nMaxFile = 32768;
    dialog.lpstrFilter = L"MP3 audio (*.mp3)\0*.mp3\0";
    dialog.lpstrTitle = L"Choose a custom sound";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&dialog) ? std::filesystem::path(file) : std::filesystem::path{};
}
void Waveform(const ImRect &box, const backend::sounds::Clip &clip) {
    auto *dl = ImGui::GetWindowDrawList();
    const auto &c = theme::C();
    const float scale = theme::Active().scale();
    dl->AddRectFilled(box.Min, box.Max, c.surfaceInset, 8 * scale);
    if (clip.duration <= 0 || clip.peaks.empty()) {
        draw::TextIn(dl, type::Role::Secondary, box, c.textTertiary,
                     "Upload an MP3 to choose a sound segment", draw::Align::Center);
        return;
    }
    const float start = box.Min.x + box.GetWidth() * clip.start / clip.duration,
                end = box.Min.x + box.GetWidth() * clip.end / clip.duration;
    dl->AddRectFilled(ImVec2(start, box.Min.y), ImVec2(end, box.Max.y), theme::WithAlpha(c.accent, .16f),
                      4 * scale);
    const float spacing = box.GetWidth() / clip.peaks.size();
    for (size_t i = 0; i < clip.peaks.size(); ++i) {
        const auto peak = std::isfinite(clip.peaks[i]) ? std::clamp(clip.peaks[i], 0.f, 1.f) : 0.f;
        const float x = box.Min.x + (i + .5f) * spacing,
                    h = std::max(2 * scale, peak * (box.GetHeight() - 16 * scale));
        dl->AddLine(ImVec2(x, box.GetCenter().y - h * .5f), ImVec2(x, box.GetCenter().y + h * .5f),
                    x >= start && x <= end ? c.accent : c.textTertiary, std::max(1.f, spacing * .5f));
    }
    dl->AddLine(ImVec2(start, box.Min.y + 5 * scale), ImVec2(start, box.Max.y - 5 * scale), c.accent,
                2 * scale);
    dl->AddLine(ImVec2(end, box.Min.y + 5 * scale), ImVec2(end, box.Max.y - 5 * scale), c.accent, 2 * scale);
}
} // namespace
void CustomSoundsPage::Draw(const ImRect &content, PageContext &context) {
    namespace sound = backend::sounds;
    const auto &m = theme::M();
    const auto &c = theme::C();
    const float scale = theme::Active().scale();
    const auto status = context.services.game->Status();
    if (!loaded_ || install_ != status.installPath) {
        install_ = status.installPath;
        config_ = sound::Load();
        loaded_ = true;
        for (int i = 0; i < 3; ++i)
            applied_[i] = !install_.empty() && sound::IsApplied(std::filesystem::u8path(install_), i);
    }
    if (task_.valid() && task_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const auto result = task_.get();
        config_ = sound::Load();
        if (taskKind_ >= 0 && !install_.empty())
            applied_[taskKind_] = sound::IsApplied(std::filesystem::u8path(install_), taskKind_);
        PushToast(result.first ? ToastTone::Success : ToastTone::Error, "Custom Sounds",
                  result.second.c_str());
        taskKind_ = -1;
    }
    const bool busy = task_.valid();
    if (dirty_ && !busy && !ImGui::IsMouseDown(0)) {
        const auto saved = sound::Save(config_);
        dirty_ = false;
        if (!saved.first)
            PushToast(ToastTone::Error, "Custom Sounds", saved.second.c_str());
    }
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##customSounds", content.GetSize())) {
        EndScrollArea();
        return;
    }
    ImRect area = MiscToolColumn(content.GetWidth());
    auto *dl = ImGui::GetWindowDrawList();
    draw::TextIn(dl, type::Role::SectionTitle, TakeTop(area, type::LineHeight(type::Role::SectionTitle)),
                 c.textPrimary, "Custom Sounds");
    SkipTop(area, m.sm);
    const char *intro = "Choose a sound, upload your MP3 and preview the part you want to use.";
    area.Min.y +=
        draw::TextWrapped(dl, type::Role::Secondary, area.Min, area.GetWidth(), c.textSecondary, intro) +
        m.lg;
    const char *descriptions[] = {
        "Replaces the flip-reset indicator sound. Turn on flip-reset audio in Rocket League's settings.",
        "Replaces the Standard goal explosion sound, including freeplay. Equip Standard to use it.",
        "Plays your sound when the game reports a crossbar hit. Keep RocketSwap open. Original game audio "
        "still plays."};
    Tabs("##soundCategory", TakeTop(area, TabsHeight()),
         {{"Flip reset", -1}, {"Goal scored", -1}, {"Crossbar hit", -1}}, selectedSound_);
    SkipTop(area, m.lg);
    {
        const int i = selectedSound_;
        ImGui::PushID(i);
        auto &clip = config_[i];
        const bool hasSound = !clip.file.empty();
        ImRect panel = TakeTop(area, hasSound ? 310.f * scale : 188.f * scale);
        Surface(panel);
        ImRect body = Inset(panel, m.xl, m.lg);
        ImRect header = TakeTop(body, ButtonHeight(ButtonSize::Small));
        ButtonOptions buttonOptions;
        buttonOptions.size = ButtonSize::Small;
        buttonOptions.disabled = busy;
        const auto upload = TakeRight(header, 116.f * scale);
        header.Max.x -= m.md;
        if (Button("##upload", upload, hasSound ? "Change MP3" : "Upload MP3", buttonOptions)) {
            const auto path = PickMp3();
            if (!path.empty()) {
                sound::Save(config_);
                dirty_ = false;
                taskKind_ = i;
                task_ = std::async(std::launch::async, [i, path] { return sound::Import(i, path); });
            }
        }
        if (hasSound) {
            const auto removeBox = TakeRight(header, 116.f * scale);
            header.Max.x -= m.sm;
            ButtonOptions remove = buttonOptions;
            remove.disabled = busy || (applied_[i] && i != 2 && status.running);
            if (Button("##remove", removeBox, "Remove MP3", remove)) {
                dirty_ = false;
                taskKind_ = i;
                const auto root = std::filesystem::u8path(install_);
                task_ = std::async(std::launch::async, [root, i] { return sound::Remove(root, i); });
            }
        }
        draw::TextIn(dl, type::Role::BodyStrong, header, c.textPrimary, sound::Label(i));
        SkipTop(body, m.sm);
        body.Min.y += draw::TextWrapped(dl, type::Role::Secondary, body.Min, body.GetWidth(), c.textSecondary,
                                        descriptions[i]) +
                      m.md;
        if (hasSound) {
            auto name = TakeTop(body, type::LineHeight(type::Role::Caption));
            char length[72];
            std::snprintf(length, sizeof(length), "%.2fs selected / %.2fs total", clip.end - clip.start,
                          clip.duration);
            auto timing = TakeRight(name, 220.f * scale);
            draw::TextIn(dl, type::Role::Caption, timing, c.textTertiary, length, draw::Align::Right);
            name.Max.x -= m.md;
            draw::TextIn(dl, type::Role::Caption, name, c.textSecondary, clip.name.c_str());
            SkipTop(body, m.sm);
        }
        Waveform(TakeTop(body, 64.f * scale), clip);
        SkipTop(body, m.md);
        if (hasSound) {
            auto trimArea = TakeTop(body, SliderHeight());
            auto startArea = TakeLeft(trimArea, (trimArea.GetWidth() - m.lg) * .5f);
            trimArea.Min.x += m.lg;
            auto trimControl = [&](ImRect row, const char *label, const char *id, float &value, float minimum,
                                   float maximum) {
                draw::TextIn(dl, type::Role::Secondary, TakeLeft(row, 48.f * scale), c.textSecondary, label);
                SliderOptions options;
                options.min = minimum;
                options.max = std::max(minimum, maximum);
                options.step = .01f;
                options.format = "%.2fs";
                options.displayScale = 1;
                options.disabled = busy;
                options.valueColumnWidth = 62.f * scale;
                if (Slider(id, row, value, options))
                    dirty_ = true;
            };
            const float previousStart = clip.start;
            trimControl(startArea, "Start", "##start", clip.start, 0, std::max(0.f, clip.duration - .05f));
            if (clip.start != previousStart)
                clip.end =
                    std::clamp(clip.end, clip.start + .05f, std::min(clip.duration, clip.start + 30.f));
            if (clip.end - clip.start > 30)
                clip.end = clip.start + 30;
            trimControl(trimArea, "End", "##end", clip.end, clip.start + .05f,
                        std::min(clip.duration, clip.start + 30));
            SkipTop(body, m.md);
            auto volume = TakeTop(body, SliderHeight());
            auto text = TakeLeft(volume, 55.f * scale);
            draw::TextIn(dl, type::Role::Secondary, text, c.textSecondary, "Volume");
            SliderOptions options;
            options.disabled = busy;
            options.valueColumnWidth = 62.f * scale;
            if (Slider("##volume", volume, clip.volume, options))
                dirty_ = true;
        }
        auto actions = ImRect(body.Min.x, panel.Max.y - m.lg - ButtonHeight(ButtonSize::Small), body.Max.x,
                              panel.Max.y - m.lg);
        ButtonOptions apply = buttonOptions;
        apply.variant = ButtonVariant::Primary;
        apply.disabled = busy || (i != 2 && status.running) || !hasSound || !status.installed;
        ButtonOptions restore = buttonOptions;
        restore.disabled = busy || (i != 2 && status.running) || !applied_[i];
        const auto applyBox = TakeRight(actions, 110.f * scale);
        actions.Max.x -= m.sm;
        const auto restoreBox = TakeRight(actions, 110.f * scale);
        actions.Max.x -= m.sm;
        if (Button("##apply", applyBox, i == 2 ? "Enable sound" : "Apply sound", apply)) {
            const auto saved = sound::Save(config_);
            dirty_ = false;
            if (!saved.first)
                PushToast(ToastTone::Error, "Custom Sounds", saved.second.c_str());
            else {
                taskKind_ = i;
                const auto root = std::filesystem::u8path(install_);
                const auto selected = clip;
                task_ = std::async(std::launch::async,
                                   [root, i, selected] { return sound::Apply(root, i, selected); });
            }
        }
        if (Button("##restore", restoreBox, i == 2 ? "Disable sound" : "Restore original", restore)) {
            taskKind_ = i;
            const auto root = std::filesystem::u8path(install_);
            task_ = std::async(std::launch::async, [root, i] { return sound::Apply(root, i, {}, true); });
        }
        if (hasSound) {
            buttonOptions.disabled = busy;
            const auto preview = TakeLeft(actions, 90.f * scale);
            if (Button("##preview", preview, "Preview", buttonOptions)) {
                const auto selected = clip;
                taskKind_ = i;
                task_ = std::async(std::launch::async, [selected] { return sound::Preview(selected); });
            }
            actions.Min.x += m.sm;
            buttonOptions.disabled = false;
            if (Button("##stop", TakeLeft(actions, 66.f * scale), "Stop", buttonOptions))
                sound::StopPreview();
        }
        ImGui::PopID();
        SkipTop(area, m.lg);
    }
    draw::TextIn(dl, type::Role::Caption, TakeTop(area, type::LineHeight(type::Role::Caption)),
                 c.textTertiary,
                 selectedSound_ == 2 ? "Keep RocketSwap open for crossbar sounds. Older crossbar patches "
                                       "need Rocket League closed once to restore the original audio."
                                     : "Close Rocket League to apply or restore this sound. Your MP3 stays "
                                       "on your PC; clips can be up to 30 seconds.");
    ReserveTo(area.Min.y + PageBottomPadding());
    EndScrollArea();
}
} // namespace rs::ui
