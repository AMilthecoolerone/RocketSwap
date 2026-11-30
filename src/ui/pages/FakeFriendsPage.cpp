#include "ui/pages/FakeFriendsPage.h"

#include <algorithm>
#include <cctype>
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
    wchar_t path[32768]{};
    const DWORD count = GetEnvironmentVariableW(L"LOCALAPPDATA", path,
                                                 static_cast<DWORD>(std::size(path)));
    if (count == 0 || count >= std::size(path)) return {};
    return std::filesystem::path(path) / L"RocketSwapRS" / L"fake-friends.json";
}

bool ValidEpicId(const std::string& value) {
    return value.size() == 32 &&
           std::all_of(value.begin(), value.end(),
                       [](unsigned char ch) { return std::isxdigit(ch) != 0; });
}

std::string MaskedId(const std::string& value) {
    if (value.size() < 6) return "Epic ID hidden";
    return "Epic ID .........................." + value.substr(value.size() - 6);
}

}  // namespace

void FakeFriendsPage::Load() {
    if (loaded_) return;
    loaded_ = true;
    try {
        std::ifstream input(ConfigPath(), std::ios::binary);
        if (!input) return;
        const auto json = nlohmann::json::parse(input, nullptr, false);
        if (!json.is_object() || !json.contains("friends") || !json["friends"].is_array()) return;
        for (const auto& item : json["friends"]) {
            if (!item.is_object()) continue;
            Entry entry;
            entry.accountId = item.value("accountId", "");
            entry.displayName = item.value("displayName", "");
            entry.active = item.value("active", true);
            entry.favorite = item.value("favorite", false);
            std::transform(entry.accountId.begin(), entry.accountId.end(), entry.accountId.begin(),
                           [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            if (ValidEpicId(entry.accountId) && !entry.displayName.empty() &&
                entry.displayName.size() <= 64 &&
                std::none_of(entry.displayName.begin(), entry.displayName.end(),
                             [](unsigned char ch) { return std::iscntrl(ch) != 0; }))
                entries_.push_back(std::move(entry));
        }
    } catch (...) {
        // Invalid or unreadable local state is ignored; no test data is imported.
    }
}

bool FakeFriendsPage::Save() const {
    const auto path = ConfigPath();
    if (path.empty()) return false;
    try {
        std::filesystem::create_directories(path.parent_path());
        nlohmann::json json;
        json["version"] = 1;
        json["friends"] = nlohmann::json::array();
        for (const Entry& entry : entries_) {
            json["friends"].push_back({
                {"accountId", entry.accountId},
                {"displayName", entry.displayName},
                {"active", entry.active},
                {"favorite", entry.favorite},
            });
        }
        const auto temporary = std::filesystem::path(path.wstring() + L".tmp");
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output) return false;
        output << json.dump(2) << '\n';
        output.close();
        if (!output) return false;
        return MoveFileExW(temporary.c_str(), path.c_str(),
                           MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
    } catch (...) {
        return false;
    }
}

bool FakeFriendsPage::Add() {
    std::string normalized = accountId_;
    std::transform(normalized.begin(), normalized.end(), normalized.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    if (!ValidEpicId(normalized) || displayName_.empty() || displayName_.size() > 64 ||
        std::any_of(displayName_.begin(), displayName_.end(),
                    [](unsigned char ch) { return std::iscntrl(ch) != 0; }))
        return false;
    auto existing = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& entry) {
        return entry.accountId == normalized;
    });
    if (existing == entries_.end())
        entries_.push_back({normalized, displayName_, true, favorite_});
    else {
        existing->displayName = displayName_;
        existing->active = true;
        existing->favorite = favorite_;
    }
    if (!Save()) return false;
    accountId_.clear();
    displayName_.clear();
    favorite_ = false;
    return true;
}

void FakeFriendsPage::Draw(const ImRect& content, PageContext&) {
    Load();
    const auto& colors = theme::C();
    const auto& metrics = theme::M();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##fakeFriends", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = PageColumn(content.GetWidth(), std::round(920.0f * scale));
    const float width = area.GetWidth();
    ImDrawList* drawList = ImGui::GetWindowDrawList();

    PageHeader(TakeTop(area, PageHeaderHeight(app::PageDescription(app::PageId::FakeFriends), width)),
               "Fake Friends", app::PageDescription(app::PageId::FakeFriends));

    SectionHeading(TakeTop(area, SectionHeadingHeight(
        "Add by Epic ID",
        "Entries are stored only on this Windows account. Full IDs are hidden after saving.",
        width) + metrics.lg),
        "Add by Epic ID",
        "Entries are stored only on this Windows account. Full IDs are hidden after saving.");

    ImRect addPanel = TakeTop(area, std::round(245.0f * scale));
    Surface(addPanel);
    ImRect form = Inset(addPanel, metrics.xl, metrics.lg);
    draw::TextIn(drawList, type::Role::Label,
                 TakeTop(form, type::LineHeight(type::Role::Label)), colors.textSecondary,
                 "Epic account ID", draw::Align::Left);
    SkipTop(form, metrics.sm);
    TextFieldOptions idOptions;
    idOptions.placeholder = "32 hexadecimal characters";
    idOptions.maxLength = 32;
    TextField("##fakeFriendEpicId", TakeTop(form, SearchFieldHeight()), accountId_, idOptions);
    SkipTop(form, metrics.md);
    draw::TextIn(drawList, type::Role::Label,
                 TakeTop(form, type::LineHeight(type::Role::Label)), colors.textSecondary,
                 "Local display name", draw::Align::Left);
    SkipTop(form, metrics.sm);
    TextFieldOptions nameOptions;
    nameOptions.placeholder = "Name shown in your local friends list";
    nameOptions.maxLength = 64;
    TextField("##fakeFriendName", TakeTop(form, SearchFieldHeight()), displayName_, nameOptions);
    SkipTop(form, metrics.md);
    ImRect actions = TakeTop(form, ButtonHeight(ButtonSize::Medium));
    ButtonOptions addOptions;
    addOptions.variant = ButtonVariant::Primary;
    addOptions.leadingIcon = icons::Icon::Plus;
    const float addWidth = ButtonWidth("Add friend", addOptions);
    ImRect addBox = TakeRight(actions, addWidth);
    actions.Max.x -= metrics.lg;
    ToggleOptions compact; compact.compact = true;
    Toggle("##fakeFriendFavorite",
           ListRow(actions, "Favorite", "Show this entry as a favorite.", ToggleSize(compact).x),
           favorite_, compact);
    if (Button("##addFakeFriend", CenterIn(addBox, ImVec2(addWidth, ButtonHeight(addOptions.size))),
               "Add friend", addOptions)) {
        if (Add())
            PushToast(ToastTone::Success, "Fake friend added", "Active on the next RS launch.");
        else
            PushToast(ToastTone::Error, "Could not add friend",
                      "Enter a valid 32-character Epic ID and a display name.");
    }
    SkipTop(area, metrics.xl);

    const size_t activeCount = static_cast<size_t>(std::count_if(
        entries_.begin(), entries_.end(), [](const Entry& entry) { return entry.active; }));
    const std::string summary = std::to_string(activeCount) + " active of " +
                                std::to_string(entries_.size()) +
                                " saved. Changes apply on the next RS launch.";
    SectionHeading(TakeTop(area, SectionHeadingHeight("Saved entries", summary.c_str(), width) + metrics.lg),
                   "Saved entries", summary.c_str());

    if (entries_.empty()) {
        ImRect empty = TakeTop(area, std::round(100.0f * scale));
        Surface(empty, SurfaceLevel::Inset);
        draw::TextIn(drawList, type::Role::Secondary, empty, colors.textSecondary,
                     "No fake friends saved.", draw::Align::Center);
    } else {
        size_t removeIndex = entries_.size();
        for (size_t index = 0; index < entries_.size(); ++index) {
            Entry& entry = entries_[index];
            ImRect row = TakeTop(area, std::round(82.0f * scale));
            Surface(row);
            ImRect inner = Inset(row, metrics.xl, metrics.md);
            const float removeWidth = ButtonWidth("Remove", {});
            ImRect removeBox = TakeRight(inner, removeWidth);
            inner.Max.x -= metrics.lg;
            ImRect toggleBox = TakeRight(inner, ToggleSize().x);
            inner.Max.x -= metrics.lg;
            draw::Text(drawList, type::Role::BodyStrong, inner.Min, colors.textPrimary,
                       entry.displayName.c_str());
            const std::string masked = MaskedId(entry.accountId) +
                                       (entry.favorite ? "  |  Favorite" : "");
            draw::Text(drawList, type::Role::Caption,
                       ImVec2(inner.Min.x, inner.Min.y + type::LineHeight(type::Role::BodyStrong) + metrics.xs),
                       colors.textSecondary, masked.c_str());
            const bool before = entry.active;
            Toggle(("##fakeActive" + std::to_string(index)).c_str(), toggleBox, entry.active);
            if (before != entry.active) Save();
            ButtonOptions removeOptions;
            removeOptions.variant = ButtonVariant::Danger;
            removeOptions.size = ButtonSize::Small;
            removeOptions.leadingIcon = icons::Icon::Trash;
            if (Button(("##removeFake" + std::to_string(index)).c_str(),
                       CenterIn(removeBox, ImVec2(removeWidth, ButtonHeight(removeOptions.size))),
                       "Remove", removeOptions))
                removeIndex = index;
            SkipTop(area, metrics.md);
        }
        if (removeIndex < entries_.size()) {
            entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(removeIndex));
            if (Save()) PushToast(ToastTone::Success, "Fake friend removed", "The entry was deleted locally.");
        }
    }

    SkipTop(area, metrics.lg);
    ImRect notice = TakeTop(area, std::round(76.0f * scale));
    Surface(notice, SurfaceLevel::Inset);
    notice = Inset(notice, metrics.xl, metrics.md);
    draw::TextIn(drawList, type::Role::Secondary, notice, colors.textSecondary,
                 "Local display only. It does not create a friendship or online status, and the proxy is removed when RS closes.",
                 draw::Align::Left);
    ReserveTo(area.Min.y + PageBottomPadding());
    EndScrollArea();
}

}  // namespace rs::ui
