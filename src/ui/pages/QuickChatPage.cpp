#include "ui/pages/QuickChatPage.h"
#include "backend/ControllerInput.h"
#include "ui/components/Button.h"
#include "ui/components/Dropdown.h"
#include "ui/components/SearchField.h"
#include "ui/components/Toggle.h"
#include "ui/components/Panel.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"
namespace rs::ui {
void QuickChatPage::Draw(const ImRect &content, PageContext &) {
    namespace q = backend::quickchat;
    if (!loaded_) {
        config_ = q::Load();
        loaded_ = true;
    }
    const auto &m = theme::M();
    const auto &c = theme::C();
    const float s = theme::Active().scale();
    bool changed = false;
    if (capture_ != -1 && ImGui::GetTime() > captureAfter_) {
        if (GetAsyncKeyState(VK_ESCAPE) & 0x8000)
            capture_ = -1;
        else if (captureType_ == 0) {
            for (int vk = 8; vk < 255; ++vk) {
                if (vk == VK_ESCAPE || vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU ||
                    (vk >= VK_LSHIFT && vk <= VK_RMENU))
                    continue;
                if (!(GetAsyncKeyState(vk) & 0x8000))
                    continue;
                if (capture_ == -2)
                    config_.globalKey = vk;
                else if (capture_ == -3)
                    config_.teamKey = vk;
                else {
                    auto &msg = config_.messages[capture_];
                    msg.key = vk;
                    msg.modifiers = ((GetAsyncKeyState(VK_CONTROL) & 0x8000) ? 1 : 0) |
                                    ((GetAsyncKeyState(VK_SHIFT) & 0x8000) ? 2 : 0) |
                                    ((GetAsyncKeyState(VK_MENU) & 0x8000) ? 4 : 0);
                }
                capture_ = -1;
                changed = true;
                break;
            }
        } else {
            const auto buttons = backend::ControllerButtons();
            if (firstControllerButton_ && buttons.empty())
                controllerReleased_ = true;
            if (!buttons.empty()) {
                auto &msg = config_.messages[capture_];
                if (controllerCount_ == 0) {
                    msg.controller = buttons.front();
                    msg.controllerModifier = 0;
                    capture_ = -1;
                    changed = true;
                } else if (!firstControllerButton_) {
                    firstControllerButton_ = buttons.front();
                    controllerReleased_ = false;
                } else if (controllerReleased_ && buttons.front() != firstControllerButton_) {
                    msg.controllerModifier = firstControllerButton_;
                    msg.controller = buttons.front();
                    capture_ = -1;
                    changed = true;
                }
            }
        }
    }

    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##quickChats", content.GetSize())) {
        EndScrollArea();
        return;
    }
    ImRect area = PageColumn(content.GetWidth(), 1100 * s);
    auto *dl = ImGui::GetWindowDrawList();
    ImRect top = TakeTop(area, 68 * s);
    auto toggle = TakeRight(top, ToggleSize().x);
    changed |= Toggle("##enableQuickChats", toggle, config_.enabled);
    draw::TextIn(dl, type::Role::SectionTitle, TakeTop(top, type::LineHeight(type::Role::SectionTitle)),
                 c.textPrimary, "Custom Quick Chats");
    SkipTop(top, m.sm);
    draw::TextWrapped(
        dl, type::Role::Secondary, top.Min, top.GetWidth() - m.lg, c.textSecondary,
        "Your message, your bind. Send to everyone or your team while Rocket League is focused.");
    SkipTop(area, m.md);
    if (!error_.empty()) {
        area.Min.y += draw::TextWrapped(dl, type::Role::Secondary, area.Min, area.GetWidth(), c.warning,
                                        error_.c_str()) +
                      m.md;
    }
    auto captureButton = [&](const char *id, ImRect box, int index, int type, const std::string &label) {
        ButtonOptions opt;
        opt.size = ButtonSize::Small;
        opt.variant =
            capture_ == index && captureType_ == type ? ButtonVariant::Primary : ButtonVariant::Secondary;
        if (Button(id, box, capture_ == index && captureType_ == type ? "Press a bind..." : label.c_str(),
                   opt)) {
            capture_ = index;
            captureType_ = type;
            captureAfter_ = ImGui::GetTime() + .25;
            if (type == 1) {
                controllerCount_ = config_.messages[index].controllerModifier ? 1 : 0;
                firstControllerButton_ = 0;
                controllerReleased_ = false;
            }
        }
    };
    for (size_t i = 0; i < config_.messages.size(); ++i) {
        ImGui::PushID((int)i);
        auto &msg = config_.messages[i];
        const bool choosingController = capture_ == (int)i && captureType_ == 1;
        ImRect card = TakeTop(area, (choosingController ? 188 : 140) * s);
        Surface(card);
        auto body = Inset(card, m.lg, m.md);
        auto header = TakeTop(body, ButtonHeight(ButtonSize::Small));
        auto del = TakeRight(header, 70 * s);
        header.Max.x -= m.md;
        auto enabled = TakeRight(header, ToggleSize().x);
        changed |= Toggle("##messageEnabled", enabled, msg.enabled);
        header.Max.x -= m.md;
        auto channel = TakeRight(header, 125 * s);
        changed |= Dropdown("##channel", channel, {"Global chat", "Team chat"}, msg.channel);
        header.Max.x -= m.md;
        std::string title = "Quick chat " + std::to_string(i + 1);
        draw::TextIn(dl, type::Role::BodyStrong, header, c.textPrimary, title.c_str());
        ButtonOptions remove;
        remove.size = ButtonSize::Small;
        remove.variant = ButtonVariant::Danger;
        bool deleted = Button("##delete", del, "Delete", remove);
        SkipTop(body, m.sm);
        TextFieldOptions text;
        text.placeholder = "Type your quick chat (up to 120 characters)";
        text.maxLength = 480;
        changed |= TextField("##text", TakeTop(body, SearchFieldHeight()), msg.text, text);
        SkipTop(body, m.md);
        auto binds = TakeTop(body, ButtonHeight(ButtonSize::Small));
        const float width = (binds.GetWidth() - 2 * m.sm - 86 * s) * .5f;
        std::string key = (msg.modifiers & 1 ? "Ctrl + " : "");
        if (msg.modifiers & 2)
            key += "Shift + ";
        if (msg.modifiers & 4)
            key += "Alt + ";
        key += q::KeyName(msg.key);
        captureButton("##key", TakeLeft(binds, width), (int)i, 0,
                      msg.key ? "KBM: " + key : "Add KBM keybind");
        binds.Min.x += m.sm;
        const std::string pad =
            msg.controller
                ? "Controller: " +
                      (msg.controllerModifier ? q::ControllerName(msg.controllerModifier) + " + " : "") +
                      q::ControllerName(msg.controller)
                : "Add controller shortcut";
        captureButton("##pad", TakeLeft(binds, width), (int)i, 1, pad);
        binds.Min.x += m.sm;
        ButtonOptions clear;
        clear.size = ButtonSize::Small;
        if (Button("##clear", binds, "Clear", clear)) {
            msg.key = msg.modifiers = msg.controller = msg.controllerModifier = 0;
            capture_ = -1;
            changed = true;
        }
        if (choosingController) {
            SkipTop(body, m.md);
            auto row = TakeTop(body, DropdownHeight());
            auto count = TakeLeft(row, 150 * s);
            row.Min.x += m.md;
            if (Dropdown("##controllerCount", count, {"1 button", "2 buttons"}, controllerCount_)) {
                firstControllerButton_ = 0;
                controllerReleased_ = false;
                captureAfter_ = ImGui::GetTime() + .25;
            }
            const char *prompt = controllerCount_ == 0     ? "Press your controller button."
                                 : !firstControllerButton_ ? "Press the first button."
                                 : !controllerReleased_    ? "Release it, then press the second button."
                                                           : "Press the second button.";
            draw::TextIn(dl, type::Role::Secondary, row, c.textSecondary, prompt);
        }
        ImGui::PopID();
        SkipTop(area, m.md);
        if (deleted) {
            config_.messages.erase(config_.messages.begin() + i);
            capture_ = -1;
            changed = true;
            --i;
        }
    }
    ButtonOptions add;
    add.variant = ButtonVariant::Primary;
    add.size = ButtonSize::Small;
    add.disabled = config_.messages.size() >= 24;
    if (Button("##addQuickChat", TakeTop(area, ButtonHeight(ButtonSize::Small)), "Add quick chat", add)) {
        config_.messages.push_back({});
        changed = true;
    }
    SkipTop(area, m.xl);
    auto panel = TakeTop(area, 94 * s);
    Surface(panel);
    auto body = Inset(panel, m.lg, m.md);
    draw::TextIn(dl, type::Role::BodyStrong, TakeTop(body, type::LineHeight(type::Role::BodyStrong)),
                 c.textPrimary, "Rocket League chat keys");
    SkipTop(body, m.md);
    auto keys = TakeTop(body, ButtonHeight(ButtonSize::Small));
    auto global = TakeLeft(keys, (keys.GetWidth() - m.md) * .5f);
    keys.Min.x += m.md;
    captureButton("##globalKey", global, -2, 0, "Global chat: " + q::KeyName(config_.globalKey));
    captureButton("##teamKey", keys, -3, 0, "Team chat: " + q::KeyName(config_.teamKey));
    SkipTop(area, m.md);
    area.Min.y +=
        draw::TextWrapped(dl, type::Role::Secondary, area.Min, area.GetWidth(), c.textSecondary,
                          "Match the chat keys to your Rocket League bindings. If a shortcut also "
                          "triggers a game action, unbind that action in Rocket League. For two-button "
                          "shortcuts, hold the first button and press the second. Hold-to-repeat is off.") +
        m.md;
    if (changed) {
        const auto result = q::Save(config_);
        error_ = result.first ? "" : result.second;
    }
    ReserveTo(area.Min.y + PageBottomPadding());
    EndScrollArea();
}
} // namespace rs::ui
