#include "ui/pages/NameSpoofingPage.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <windows.h>

#include "ui/components/Button.h"
#include "ui/components/PageHeader.h"
#include "ui/components/Panel.h"
#include "ui/components/SearchField.h"
#include "ui/components/Toast.h"
#include "ui/components/Toggle.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

std::filesystem::path ConfigPath() {
    wchar_t p[32768]{};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", p, static_cast<DWORD>(std::size(p)));
    if (n == 0 || n >= std::size(p)) return {};
    return std::filesystem::path(p) / L"RocketSwapRS" / L"name-spoof.tsv";
}

std::string DetectEpicId() {
    wchar_t p[32768]{};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", p, static_cast<DWORD>(std::size(p)));
    if (n == 0 || n >= std::size(p)) return {};
    const auto dir = std::filesystem::path(p) / L"EpicGamesLauncher" / L"Saved" / L"Data";
    std::filesystem::file_time_type newest{};
    std::string found;
    std::error_code ec;
    try {
        for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
            if (ec) { ec.clear(); continue; }
            std::error_code fileEc;
            if (!e.is_regular_file(fileEc) || fileEc || e.path().extension() != L".dat") continue;
            std::string stem = e.path().stem().string();
            if (stem.rfind("OC_", 0) == 0) stem.erase(0, 3);
            const bool valid = stem.size() == 32 &&
                               std::all_of(stem.begin(), stem.end(),
                                           [](unsigned char c) { return std::isxdigit(c) != 0; });
            const auto time = e.last_write_time(fileEc);
            if (valid && !fileEc && time > newest) { newest = time; found = stem; }
        }
    } catch (const std::filesystem::filesystem_error&) {
    }
    std::transform(found.begin(), found.end(), found.begin(),
                   [](unsigned char c) { return (char)std::tolower(c); });
    return found;
}

bool ValidId(const std::string& id) {
    return id.size() == 32 &&
           std::all_of(id.begin(), id.end(), [](unsigned char ch) { return std::isxdigit(ch) != 0; });
}

}  // namespace

void NameSpoofingPage::Load() {
    if (loaded_) return;
    loaded_ = true;
    std::ifstream in(ConfigPath(), std::ios::binary);
    std::string line;
    if (!std::getline(in, line)) return;
    size_t a = line.find('\t'), b = a == std::string::npos ? a : line.find('\t', a + 1);
    if (a != std::string::npos && b != std::string::npos) {
        enabled_ = line.substr(0, a) == "1";
        accountId_ = line.substr(a + 1, b - a - 1);
        name_ = line.substr(b + 1);
    }
}

bool NameSpoofingPage::Save() {
    const auto path = ConfigPath();
    if (path.empty()) return false;
    try {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << (enabled_ ? "1" : "0") << '\t' << accountId_ << '\t' << name_;
        return static_cast<bool>(out);
    } catch (const std::filesystem::filesystem_error&) {
        return false;
    }
}

void NameSpoofingPage::Draw(const ImRect& content, PageContext& context) {
    Load();
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##nameSpoof", content.GetSize())) {
        EndScrollArea();
        return;
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImRect area = PageColumn(content.GetWidth());
    const float width = area.GetWidth();

    PageHeader(TakeTop(area, PageHeaderHeight(app::PageDescription(app::PageId::NameSpoofing), width)),
               "Name Spoofing", app::PageDescription(app::PageId::NameSpoofing));

    // Detect edits this frame so we can persist without an Apply button.
    const bool prevEnabled = enabled_;
    const std::string prevId = accountId_, prevName = name_;

    const bool idOk = ValidId(accountId_);
    const bool complete = idOk && !name_.empty();
    const bool active = enabled_ && complete;

    // --- identity card ------------------------------------------------------
    SectionHeading(
        TakeTop(area, SectionHeadingHeight("Spoofed identity",
                                           "Replaces the display name Epic returns for your account "
                                           "— only on this PC, only for Rocket League.",
                                           width) +
                          m.lg),
        "Spoofed identity",
        "Replaces the display name Epic returns for your account — only on this PC, only for "
        "Rocket League.");

    ImRect panel = TakeTop(area, std::round(340.0f * scale));
    Surface(panel);
    ImRect body = Inset(panel, m.xl, m.xl);

    const bool gameRunning = context.services.game && context.services.game->Status().running;
    // Status line: dot + plain words.
    {
        ImRect statusRow = TakeTop(body, type::LineHeight(type::Role::BodyStrong));
        const float dot = 7.0f * scale;
        const ImU32 col = active ? c.success : (enabled_ ? c.warning : c.textDisabled);
        const char* label = active ? (gameRunning ? "Active — change anytime and apply live in lobby"
                                                  : "Active on next launch")
                                   : enabled_ ? "Enabled — needs a valid ID and name" : "Off";
        dl->AddCircleFilled(ImVec2(statusRow.Min.x + dot * 0.5f, statusRow.GetCenter().y), dot * 0.5f,
                            col);
        draw::Text(dl, type::Role::BodyStrong,
                   ImVec2(statusRow.Min.x + dot + m.sm,
                          statusRow.GetCenter().y - type::LineHeight(type::Role::BodyStrong) * 0.5f),
                   active ? c.textPrimary : c.textSecondary, label);
        SkipTop(body, m.lg);
    }

    // Epic Account ID + Auto-fill.
    const float rowH = SearchFieldHeight();
    {
        const float autoW = ButtonWidth("Auto-fill", {});
        ImRect idRow = TakeTop(body, rowH);
        ImRect field = idRow;
        field.Max.x -= autoW + m.md;
        TextFieldOptions idOpt;
        idOpt.placeholder = "32-character Epic Account ID";
        idOpt.maxLength = 32;
        TextField("##epicId", field, accountId_, idOpt);
        ButtonOptions autoButton;
        autoButton.variant = ButtonVariant::Secondary;
        if (Button("##autoEpic",
                   ImRect(field.Max.x + m.md, idRow.Min.y, idRow.Max.x, idRow.Max.y), "Auto-fill",
                   autoButton)) {
            std::string detected = DetectEpicId();
            if (detected.empty())
                PushToast(ToastTone::Error, "Epic Account ID not found",
                          "Open the Epic Games Launcher and sign in, then try again.");
            else {
                accountId_ = detected;
                PushToast(ToastTone::Success, "Epic Account ID found",
                          "Filled from the most recent Epic Launcher account file.");
            }
        }
    }
    SkipTop(body, m.md);

    // Display name + Apply live in lobby button.
    {
        ButtonOptions applyBtn;
        applyBtn.variant = ButtonVariant::Primary;
        const float applyW = ButtonWidth("Apply in lobby", applyBtn);
        ImRect nameRow = TakeTop(body, rowH);
        ImRect nameField = nameRow;
        nameField.Max.x -= applyW + m.md;
        TextFieldOptions nameOpt;
        nameOpt.placeholder = "Spoofed display name";
        nameOpt.maxLength = 64;
        TextField("##spoofedName", nameField, name_, nameOpt);
        if (Button("##applyLiveName",
                   ImRect(nameField.Max.x + m.md, nameRow.Min.y, nameRow.Max.x, nameRow.Max.y),
                   "Apply in lobby", applyBtn)) {
            if (!ValidId(accountId_) || name_.empty()) {
                PushToast(ToastTone::Error, "Name Spoofing",
                          "Enter a valid 32-character Epic Account ID and a display name first.");
            } else {
                enabled_ = true;
                Save();
                if (!gameRunning) {
                    PushToast(ToastTone::Info, "Name Spoofing",
                              "Saved. Launch Rocket League through RocketSwap to apply it.");
                } else {
                    const auto cfgPath = ConfigPath();
                    if (!cfgPath.empty()) {
                        const auto profilesDir = cfgPath.parent_path() / L"Profiles";
                        std::error_code ec;
                        std::filesystem::create_directories(profilesDir, ec);
                        const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                               std::chrono::system_clock::now().time_since_epoch())
                                               .count();
                        nlohmann::json req{
                            {"nonce", std::to_string(nowMs)},
                            {"name", name_},
                            {"requestedAtMs", nowMs},
                        };
                        const auto reqPath = profilesDir / L"live-name-request.json";
                        const auto tmpPath = profilesDir / L"live-name-request.json.tmp";
                        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
                        out << req.dump();
                        out.close();
                        if (out && MoveFileExW(tmpPath.c_str(), reqPath.c_str(),
                                               MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                            if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE,
                                                       L"Local\\RocketSwapLobbyAppearanceV4")) {
                                SetEvent(ev);
                                CloseHandle(ev);
                            }
                            PushToast(ToastTone::Success, "Name Spoofing",
                                      "Live server-sided name update sent to Rocket League.");
                        } else {
                            PushToast(ToastTone::Error, "Name Spoofing",
                                      "Could not dispatch the live name update.");
                        }
                    }
                }
            }
        }
    }
    SkipTop(body, m.lg);

    // Primary control: the on/off toggle.
    Toggle("##nameEnabled",
           ListRow(TakeTop(body, rowH), "Enable name spoofing",
                   "Applies at launch and can be updated live in the lobby (server-sided).",
                   ToggleSize().x),
           enabled_);

    // Inline hint when enabled but not ready.
    if (enabled_ && !complete) {
        SkipTop(body, m.sm);
        ImRect warn = TakeTop(body, type::LineHeight(type::Role::Caption));
        draw::TextIn(dl, type::Role::Caption, warn, c.warning,
                     !idOk ? "Enter a valid 32-character Epic Account ID (use Auto-fill)."
                           : "Enter a display name to use.",
                     draw::Align::Left);
    }

    // Persist any change immediately.
    if (enabled_ != prevEnabled || accountId_ != prevId || name_ != prevName) Save();

    ReserveTo(area.Min.y + PageBottomPadding());
    EndScrollArea();
}

}  // namespace rs::ui
