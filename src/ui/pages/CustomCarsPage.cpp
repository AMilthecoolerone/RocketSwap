#include "ui/pages/CustomCarsPage.h"
#include "backend/CustomCars.h"
#include "ui/components/Button.h"
#include "ui/components/Dropdown.h"
#include "ui/components/Panel.h"
#include "ui/components/Toggle.h"
#include "ui/components/Toast.h"
#include "ui/core/Layout.h"
#include "ui/core/Draw.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"
#include <windows.h>
#include <commdlg.h>
#include <chrono>
#include <cmath>

namespace rs::ui {
void CustomCarsPage::Draw(const ImRect& content, PageContext& context) {
    if (import_.valid() && import_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const auto result = import_.get();
        PushToast(result.first ? ToastTone::Success : ToastTone::Error, "Custom Cars", result.second.c_str());
    }
    const auto& m = theme::M();
    const auto& c = theme::C();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##customCars", content.GetSize())) { EndScrollArea(); return; }
    ImRect area = MiscToolColumn(content.GetWidth());
    auto* dl = ImGui::GetWindowDrawList();

    auto config = backend::LoadCustomCarSettings();
    const auto cars = backend::LoadCustomCars();
    std::vector<std::string> choices;
    int selected = -1;
    for (size_t i = 0; i < cars.size(); ++i) {
        choices.push_back(cars[i].name);
        if (cars[i].id == config.selected) selected = static_cast<int>(i);
    }
    if (choices.empty()) choices.push_back("Import a model pack first");
    auto save = [&] {
        std::string error;
        if (!backend::SaveCustomCarSettings(config, error))
            PushToast(ToastTone::Error, "Custom Cars", error.c_str());
    };

    const char* footer = "Equip Octane and launch through RocketSwap. Original vehicle handling is preserved.";
    const float headerH = std::round(44.f * scale);
    const float rowH = std::round(50.f * scale);
    const float footerH = draw::TextWrappedHeight(type::Role::Caption, area.GetWidth() - m.xl * 2.f, footer);
    const float panelH = m.lg * 2.f + headerH + m.md + rowH + m.md + footerH;

    const ImRect panel = TakeTop(area, panelH);
    Surface(panel);
    ImRect body = Inset(panel, m.xl, m.lg);

    ImRect header = TakeTop(body, headerH);
    ButtonOptions importBtn;
    importBtn.disabled = import_.valid();
    importBtn.size = ButtonSize::Small;
    importBtn.variant = ButtonVariant::Secondary;
    const char* importLabel = import_.valid() ? "Importing..." : "Import ZIP";
    const ImRect actionBox = RightCenter(header, ImVec2(ButtonWidth(importLabel, importBtn), ButtonHeight(ButtonSize::Small)));
    if (Button("##importCar", actionBox, importLabel, importBtn)) {
        wchar_t path[32768]{};
        OPENFILENAMEW dialog{sizeof(dialog)};
        dialog.hwndOwner = static_cast<HWND>(ImGui::GetMainViewport()->PlatformHandleRaw);
        dialog.lpstrFilter = L"Custom car packs (*.zip)\0*.zip\0";
        dialog.lpstrFile = path;
        dialog.nMaxFile = 32768;
        dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&dialog)) {
            import_ = std::async(std::launch::async, [zip = std::filesystem::path(path),
                                                      assets = std::filesystem::u8path(context.assetsDir)] {
                return backend::ImportCustomCar(zip, assets);
            });
        }
    }
    header.Max.x = actionBox.Min.x - m.lg;

    const ImRect toggleBox = LeftCenter(header, ToggleSize());
    bool enabled = config.enabled;
    if (Toggle("##customCarEnabled", toggleBox, enabled)) {
        config.enabled = enabled;
        save();
    }
    draw::TextIn(dl, type::Role::BodyStrong,
                 ImRect(toggleBox.Max.x + m.sm, header.Min.y, header.Max.x, header.Max.y),
                 c.textPrimary, "Enable");

    SkipTop(body, m.sm);
    RowDivider(body, 0.f);
    SkipTop(body, m.sm);

    ImRect modelRow = TakeTop(body, rowH);
    const float dropW = std::min(300.f * scale, modelRow.GetWidth() * 0.58f);
    draw::TextIn(dl, type::Role::BodyStrong,
                 ImRect(modelRow.Min.x, modelRow.Min.y, modelRow.Max.x - dropW - m.md, modelRow.Max.y),
                 c.textPrimary, "Model");
    DropdownOptions dropdown;
    dropdown.disabled = cars.empty() || import_.valid();
    dropdown.searchable = true;
    if (Dropdown("##customModel", RightCenter(modelRow, ImVec2(dropW, DropdownHeight())), choices, selected, dropdown) &&
        selected >= 0 && selected < static_cast<int>(cars.size())) {
        config.selected = cars[selected].id;
        save();
    }

    SkipTop(body, m.md);
    draw::TextWrapped(dl, type::Role::Caption, body.Min, body.GetWidth(), c.textTertiary, footer);
    ReserveTo(area.Min.y + PageBottomPadding());
    EndScrollArea();
}
}
