#include "ui/pages/DecalStudioPage.h"

#include <windows.h>
#include <commdlg.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <queue>
#include <utility>

#include "app/Localization.h"
#include "app/platform/D3D11Renderer.h"
#include "ui/ConsoleLog.h"
#include "ui/components/Button.h"
#include "ui/components/Checkbox.h"
#include "ui/components/ColorWheel.h"
#include "ui/components/Dropdown.h"
#include "ui/components/EmptyState.h"
#include "ui/components/IconButton.h"
#include "ui/components/Panel.h"
#include "ui/components/SearchField.h"
#include "ui/components/SegmentedControl.h"
#include "ui/components/Slider.h"
#include "ui/components/StatusBadge.h"
#include "ui/components/Toast.h"
#include "ui/components/Toggle.h"
#include "ui/components/Tooltip.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {

using app::Tr;

constexpr float kPi = 3.14159265358979323846f;
constexpr size_t kMaxUndoSteps = 28;

constexpr unsigned int kStudioSwatches[] = {
    0xE8342E, 0x3B82F6, 0x22C55E, 0xF59E0B, 0xA855F7,
    0xEC4899, 0x14B8A6, 0xFFFFFF, 0x9CA3AF, 0x14171F,
};

struct FinishPreset {
    const char* name;
    float roughness;
    float metalness;
};

constexpr FinishPreset kFinishPresets[] = {
    {"Glossy", 0.22f, 0.12f},
    {"Matte", 0.86f, 0.02f},
    {"Metallic", 0.28f, 0.88f},
    {"Anodized", 0.19f, 0.96f},
    {"Carbon Matte", 0.72f, 0.30f},
    {"Custom", 0.35f, 0.20f},
};

const std::array<const char*, 5> kQuickCarNames = {
    "Fennec", "Octane", "Dominus", "Breakout", "Merc",
};

std::filesystem::path PathFromUtf8(const std::string& utf8) {
    if (utf8.empty()) return {};
    const int needed =
        MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(),
                        needed);
    return std::filesystem::path(wide);
}

std::string Utf8FromPath(const std::filesystem::path& path) {
    const std::wstring wide = path.wstring();
    if (wide.empty()) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                           nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), needed,
                        nullptr, nullptr);
    return out;
}

std::string LowerAscii(std::string s) {
    for (char& ch : s) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return s;
}

uint8_t FloatToByte(float v) {
    return static_cast<uint8_t>(std::clamp(std::round(v * 255.0f), 0.0f, 255.0f));
}

float BlendChannel(float base, float top, int mode) {
    switch (mode) {
        case 1:  // Multiply
            return base * top;
        case 2:  // Screen
            return 1.0f - (1.0f - base) * (1.0f - top);
        case 3:  // Overlay
            return base < 0.5f ? (2.0f * base * top) : (1.0f - 2.0f * (1.0f - base) * (1.0f - top));
        default:  // Normal
            return top;
    }
}

void DrawUvTriangleLine(ImDrawList* dl, const ImRect& uvRect, float u0, float v0, float u1,
                        float v1, ImU32 col) {
    const float w = uvRect.GetWidth();
    const float h = uvRect.GetHeight();
    dl->AddLine(ImVec2(uvRect.Min.x + u0 * w, uvRect.Min.y + v0 * h),
                ImVec2(uvRect.Min.x + u1 * w, uvRect.Min.y + v1 * h), col, 1.0f);
}

bool OpenFileDialogW(const wchar_t* filter, std::filesystem::path& outPath) {
    wchar_t selected[32768]{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = GetActiveWindow();
    dialog.lpstrFile = selected;
    dialog.nMaxFile = static_cast<DWORD>(std::size(selected));
    dialog.lpstrFilter = filter;
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&dialog)) return false;
    outPath = std::filesystem::path(selected);
    return true;
}

bool SaveFileDialogW(const wchar_t* filter, const wchar_t* defExt, const std::string& defaultName,
                     std::filesystem::path& outPath) {
    std::wstring initial = PathFromUtf8(defaultName).wstring();
    wchar_t fileBuf[32768]{};
    if (!initial.empty()) {
        wcsncpy_s(fileBuf, initial.c_str(), _TRUNCATE);
    }
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = GetActiveWindow();
    dialog.lpstrFile = fileBuf;
    dialog.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
    dialog.lpstrFilter = filter;
    dialog.lpstrDefExt = defExt;
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&dialog)) return false;
    outPath = std::filesystem::path(fileBuf);
    return true;
}

std::string SanitizeFilename(std::string s) {
    for (char& ch : s) {
        if (std::string("\\/:*?\"<>|\t\r\n").find(ch) != std::string::npos) ch = '_';
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '.')) s.pop_back();
    return s.empty() ? std::string("custom-decal") : s;
}

}  // namespace

DecalStudioPage::~DecalStudioPage() {
    if (loadCarTask_.valid()) loadCarTask_.wait();
    if (umodelTask_.valid()) umodelTask_.wait();
    if (actionTask_.valid()) actionTask_.wait();
    viewport_.Shutdown();
}

namespace {

void StudioFieldLabel(ImDrawList* dl, ImRect& area, const char* label, const char* value = nullptr) {
    const auto& c = theme::C();
    const auto& m = theme::M();
    const float h = type::LineHeight(type::Role::Caption);
    ImRect row = TakeTop(area, h);
    draw::TextIn(dl, type::Role::Caption, row, c.textSecondary, label, draw::Align::Left);
    if (value) draw::TextIn(dl, type::Role::Caption, row, c.textTertiary, value, draw::Align::Right);
    SkipTop(area, m.xs);
}

bool StudioSlider(ImDrawList* dl, ImRect& area, const char* label, const char* id, float& value,
                  const SliderOptions& opts) {
    const auto& m = theme::M();
    StudioFieldLabel(dl, area, label);
    const bool changed = Slider(id, TakeTop(area, SliderHeight()), value, opts);
    SkipTop(area, m.sm);
    return changed;
}

// Collapsible inspector section header. Returns the (possibly toggled) open state.
void StudioSectionHeader(const char* id, ImRect& area, icons::Icon icon, const char* title, bool& open,
                         const char* trailing = nullptr) {
    const auto& c = theme::C();
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImRect row = TakeTop(area, std::round(34.0f * scale));
    const Interaction it = Interactive(id, row);
    if (it.hovered) SetCursor(Cursor::Hand);
    if (it.pressed) open = !open;
    if (it.hover > 0.01f) dl->AddRectFilled(row.Min, row.Max, theme::WithAlpha(c.textPrimary, 0.04f * it.hover), m.radiusMd);
    const float iconS = std::round(15.0f * scale);
    const float x0 = row.Min.x + m.xs;
    icons::DrawCentered(dl, icon, ImVec2(x0 + iconS * 0.5f, row.GetCenter().y), iconS, c.accent);
    draw::TextIn(dl, type::Role::CardTitle, ImRect(x0 + iconS + m.sm, row.Min.y, row.Max.x - 28.0f * scale, row.Max.y),
                 c.textPrimary, title, draw::Align::Left);
    const float chevS = std::round(14.0f * scale);
    icons::DrawCentered(dl, open ? icons::Icon::ChevronUp : icons::Icon::ChevronDown,
                        ImVec2(row.Max.x - m.xs - chevS * 0.5f, row.GetCenter().y), chevS, c.textTertiary);
    if (trailing) {
        draw::TextIn(dl, type::Role::Caption, ImRect(row.Min.x, row.Min.y, row.Max.x - m.xs - chevS - m.sm, row.Max.y),
                     c.textTertiary, trailing, draw::Align::Right);
    }
    SkipTop(area, open ? m.sm : m.xs);
}

void StudioSectionEnd(ImDrawList* dl, ImRect& area, float width) {
    const auto& c = theme::C();
    const auto& m = theme::M();
    SkipTop(area, m.sm);
    draw::HDivider(dl, area.Min.x, area.Min.x + width, area.Min.y, c.borderSubtle);
    SkipTop(area, m.sm);
}

// Icon-only tool button for the vertical rail.
bool StudioRailTool(const char* id, const ImRect& box, icons::Icon icon, const char* tip, const char* key,
                    bool selected) {
    const auto& c = theme::C();
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const Interaction it = Interactive(id, box);
    if (it.hovered) SetCursor(Cursor::Hand);
    if (it.visible) {
        if (selected) {
            dl->AddRectFilled(box.Min, box.Max, theme::WithAlpha(c.accent, 0.18f), m.radiusMd);
            draw::RectOutline(dl, box, theme::WithAlpha(c.accent, 0.7f), m.radiusMd, 1.0f);
        } else if (it.hover > 0.01f) {
            dl->AddRectFilled(box.Min, box.Max, theme::WithAlpha(c.textPrimary, 0.06f * it.hover), m.radiusMd);
        }
        icons::DrawCentered(dl, icon, box.GetCenter(), std::round(19.0f * scale),
                            selected ? c.accent : (it.hover > 0.01f ? c.textPrimary : c.textSecondary));
    }
    Tooltip(it, tip, key);
    return it.pressed;
}

// Colour target chip: swatch + label, selectable like a tab.
bool StudioColorChip(const char* id, const ImRect& box, const float rgb[3], const char* label, bool selected) {
    const auto& c = theme::C();
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const Interaction it = Interactive(id, box);
    if (it.hovered) SetCursor(Cursor::Hand);
    if (it.visible) {
        const ImU32 fill = selected ? theme::WithAlpha(c.accent, 0.12f)
                                    : (it.hover > 0.01f ? c.surfaceHover : c.surfaceInset);
        dl->AddRectFilled(box.Min, box.Max, fill, m.radiusMd);
        draw::RectOutline(dl, box, selected ? c.accent : c.borderSubtle, m.radiusMd, selected ? 1.5f : 1.0f);
        const float sw = std::round(16.0f * scale);
        const ImVec2 sc(box.Min.x + m.md + sw * 0.5f, box.GetCenter().y);
        dl->AddCircleFilled(sc, sw * 0.5f,
                            IM_COL32(static_cast<int>(rgb[0] * 255.f + .5f), static_cast<int>(rgb[1] * 255.f + .5f),
                                     static_cast<int>(rgb[2] * 255.f + .5f), 255), 20);
        dl->AddCircle(sc, sw * 0.5f, IM_COL32(255, 255, 255, 70), 20, 1.0f);
        const float tx = sc.x + sw * 0.5f + m.sm;
        const std::string text = draw::Truncate(type::Role::Body, label, box.Max.x - m.sm - tx);
        draw::TextIn(dl, type::Role::Body, ImRect(tx, box.Min.y, box.Max.x - m.sm, box.Max.y),
                     selected ? c.textPrimary : c.textSecondary, text.c_str(), draw::Align::Left);
    }
    return it.pressed;
}

// Small toggle chip (Flip H, Spin, Wheels...).
bool StudioChip(const char* id, const ImRect& box, const char* label, bool on, icons::Icon icon = icons::Icon::None) {
    ButtonOptions o;
    o.variant = ButtonVariant::Secondary;
    o.size = ButtonSize::Small;
    o.selected = on;
    o.leadingIcon = icon;
    return Button(id, box, label, o);
}

// Translucent caption pill drawn over the viewport.
void StudioHintPill(ImDrawList* dl, const ImVec2& bottomLeft, float maxW, const char* text) {
    const auto& c = theme::C();
    const auto& m = theme::M();
    const std::string t = draw::Truncate(type::Role::Caption, text, maxW - m.md * 2.0f);
    const ImVec2 ts = draw::TextSize(type::Role::Caption, t.c_str());
    const float h = ts.y + m.sm * 2.0f;
    const ImRect pill(bottomLeft.x, bottomLeft.y - h, bottomLeft.x + ts.x + m.md * 2.0f, bottomLeft.y);
    dl->AddRectFilled(pill.Min, pill.Max, IM_COL32(8, 10, 14, 200), h * 0.5f);
    draw::TextIn(dl, type::Role::Caption, pill, c.textSecondary, t.c_str(), draw::Align::Center);
}

}  // namespace

void DecalStudioPage::EnsureInitialized(const PageContext& context) {
    if (initialized_) return;
    initialized_ = true;
    InitDefaultLayers(texSize_);
    RefreshCatalog(context);

    // Pick Fennec first if available, otherwise the first available car.
    if (!orderedCarIndices_.empty()) {
        int fennecOrder = -1;
        int firstAvailableOrder = -1;
        for (size_t i = 0; i < orderedCarIndices_.size(); ++i) {
            const auto& car = allCars_[static_cast<size_t>(orderedCarIndices_[i])];
            if (car.available && firstAvailableOrder < 0) {
                firstAvailableOrder = static_cast<int>(i);
            }
            if (LowerAscii(car.name) == "fennec" && car.available) {
                fennecOrder = static_cast<int>(i);
                break;
            }
        }
        selectedCarOrderIdx_ = (std::max)(0, fennecOrder >= 0 ? fennecOrder : firstAvailableOrder);
        RebuildCarDropdownLists();
        if (!umodelExe_.empty() && allCars_[static_cast<size_t>(orderedCarIndices_[static_cast<size_t>(selectedCarOrderIdx_)])].available) {
            StartLoadCar(context);
        }
    }
}

void DecalStudioPage::RefreshCatalog(const PageContext& context) {
    if (context.services.game != nullptr) {
        context.services.game->Refresh();
        cachedInstallPath_ = context.services.game->Status().installPath;
    }
    const auto assetsDir = PathFromUtf8(context.assetsDir);
    umodelExe_ = backend::FindUModelExecutable(assetsDir);

    allCars_.clear();
    orderedCarIndices_.clear();
    carDropdownLabels_.clear();
    catalogError_.clear();

    std::string error;
    if (!backend::LoadStudioCatalog(assetsDir, PathFromUtf8(cachedInstallPath_), allCars_, error)) {
        catalogError_ = error;
        return;
    }

    for (size_t i = 0; i < allCars_.size(); ++i) {
        orderedCarIndices_.push_back(static_cast<int>(i));
    }
    std::stable_sort(orderedCarIndices_.begin(), orderedCarIndices_.end(), [&](int a, int b) {
        const auto& ca = allCars_[static_cast<size_t>(a)];
        const auto& cb = allCars_[static_cast<size_t>(b)];
        if (ca.available != cb.available) return ca.available > cb.available;
        if (ca.popular != cb.popular) return ca.popular > cb.popular;
        return LowerAscii(ca.name) < LowerAscii(cb.name);
    });

    for (int idx : orderedCarIndices_) {
        const auto& car = allCars_[static_cast<size_t>(idx)];
        carDropdownLabels_.push_back(car.available ? car.name : (car.name + " (missing UPK)"));
    }
    selectedCarOrderIdx_ = std::clamp(selectedCarOrderIdx_, 0,
                                      (std::max)(0, static_cast<int>(orderedCarIndices_.size()) - 1));
    RebuildCarDropdownLists();
}

void DecalStudioPage::RebuildCarDropdownLists() {
    skinDropdownLabels_.clear();
    skinDropdownLabels_.push_back(Tr("No stock decal"));
    if (orderedCarIndices_.empty()) {
        selectedSkinIdx_ = 0;
        return;
    }
    const int carIdx = orderedCarIndices_[static_cast<size_t>(std::clamp(
        selectedCarOrderIdx_, 0, static_cast<int>(orderedCarIndices_.size()) - 1))];
    for (const auto& skin : allCars_[static_cast<size_t>(carIdx)].skins) {
        skinDropdownLabels_.push_back(skin.name);
    }
    selectedSkinIdx_ = std::clamp(selectedSkinIdx_, 0,
                                  (std::max)(0, static_cast<int>(skinDropdownLabels_.size()) - 1));
}

void DecalStudioPage::SelectCarByName(const std::string& name, const PageContext& context) {
    const std::string needle = LowerAscii(name);
    for (size_t i = 0; i < orderedCarIndices_.size(); ++i) {
        const auto& car = allCars_[static_cast<size_t>(orderedCarIndices_[i])];
        if (LowerAscii(car.name) == needle) {
            selectedCarOrderIdx_ = static_cast<int>(i);
            selectedSkinIdx_ = 0;
            RebuildCarDropdownLists();
            StartLoadCar(context);
            return;
        }
    }
}

void DecalStudioPage::StartDownloadUModel(const PageContext& context) {
    if (downloadingUModel_) return;
    downloadingUModel_ = true;
    umodelTaskError_.clear();
    umodelTask_ = std::async(std::launch::async, []() -> std::pair<bool, std::filesystem::path> {
        std::filesystem::path exe;
        std::string error;
        if (!backend::DownloadUModelExecutable(exe, error)) {
            return {false, PathFromUtf8(error)};
        }
        return {true, exe};
    });
    PushToast(ToastTone::Info, Tr("Decal Studio"),
              Tr("Downloading UE Viewer (umodel_64.exe)..."));
    (void)context;
}

void DecalStudioPage::StartLoadCar(const PageContext& context) {
    if (loadingCar_ || orderedCarIndices_.empty()) return;
    if (umodelExe_.empty()) {
        umodelExe_ = backend::FindUModelExecutable(PathFromUtf8(context.assetsDir));
    }
    if (umodelExe_.empty()) {
        lastLoadError_ =
            Tr("UE Viewer (umodel_64.exe) is not installed yet. Use Download UE Viewer first.");
        PushToast(ToastTone::Warning, Tr("Decal Studio"), lastLoadError_);
        return;
    }
    if (cachedInstallPath_.empty() && context.services.game != nullptr) {
        context.services.game->Refresh();
        cachedInstallPath_ = context.services.game->Status().installPath;
    }
    if (cachedInstallPath_.empty()) {
        lastLoadError_ = Tr("Rocket League installation was not detected.");
        PushToast(ToastTone::Error, Tr("Decal Studio"), lastLoadError_);
        return;
    }

    const int carIdx = orderedCarIndices_[static_cast<size_t>(selectedCarOrderIdx_)];
    const backend::StudioCar car = allCars_[static_cast<size_t>(carIdx)];
    int skinId = 0;
    if (selectedSkinIdx_ > 0 && selectedSkinIdx_ - 1 < static_cast<int>(car.skins.size())) {
        skinId = car.skins[static_cast<size_t>(selectedSkinIdx_ - 1)].id;
    }

    loadingCar_ = true;
    loadingCarName_ = car.name;
    lastLoadError_.clear();
    loadWarning_.clear();

    const std::filesystem::path assetsDir = PathFromUtf8(context.assetsDir);
    const std::filesystem::path installRoot = PathFromUtf8(cachedInstallPath_);
    const std::filesystem::path umodel = umodelExe_;
    const int targetTexSize = texSize_;
    const bool needsSkinFilter =
        !car.skins.empty() &&
        std::find(filteredCarBodyIds_.begin(), filteredCarBodyIds_.end(), car.id) ==
            filteredCarBodyIds_.end();

    loadCarTask_ = std::async(
        std::launch::async, [assetsDir, installRoot, umodel, car, skinId, targetTexSize, needsSkinFilter]() {
            LoadedCarBundle out;
            std::string error;
            if (skinId > 0) {
                if (!backend::InspectDecalTarget(assetsDir, installRoot, skinId, error)) {
                    out.invalidTargetSkin = true;
                    out.error = error;
                    return out;
                }
            }
            if (needsSkinFilter) {
                std::vector<int> candidateIds;
                candidateIds.reserve(car.skins.size());
                for (const auto& s : car.skins) candidateIds.push_back(s.id);
                if (backend::FilterUsableCarDecals(assetsDir, installRoot, candidateIds, out.validSkinIds)) {
                    out.hasValidSkins = true;
                    out.filteredBodyId = car.id;
                }
            }
            if (!backend::PrepareCarAssets(assetsDir, installRoot, umodel, car, skinId, out.assets,
                                           error)) {
                out.error = error;
                return out;
            }
            if (!backend::LoadGltfModel(out.assets.modelGltf, out.bodyModel, error)) {
                out.error = error;
                return out;
            }
            if (!out.assets.wheelsGltf.empty() &&
                std::filesystem::is_regular_file(out.assets.wheelsGltf)) {
                std::string wheelErr;
                out.hasWheelModel =
                    backend::LoadGltfModel(out.assets.wheelsGltf, out.wheelModel, wheelErr);
            }

            std::string texErr;
            if (!out.assets.bodyTexture.empty()) {
                backend::RgbaImage raw;
                if (backend::LoadRgbaImage(out.assets.bodyTexture, raw, texErr)) {
                    out.bodyTex = backend::ResizeRgbaImage(raw, targetTexSize, targetTexSize);
                }
            }
            if (!out.assets.chassisTexture.empty()) {
                backend::LoadRgbaImage(out.assets.chassisTexture, out.chassisTex, texErr);
            }
            if (!out.assets.maskTexture.empty()) {
                backend::RgbaImage raw;
                if (backend::LoadRgbaImage(out.assets.maskTexture, raw, texErr)) {
                    out.maskTex = backend::ResizeRgbaImage(raw, targetTexSize, targetTexSize);
                }
            }
            if (!out.assets.wheelTexture.empty()) {
                backend::LoadRgbaImage(out.assets.wheelTexture, out.wheelTex, texErr);
            }
            if (!out.assets.decalTexture.empty()) {
                backend::RgbaImage raw;
                if (backend::LoadRgbaImage(out.assets.decalTexture, raw, texErr)) {
                    out.decalTex = backend::ResizeRgbaImage(raw, targetTexSize, targetTexSize);
                }
            }

            out.success = true;
            return out;
        });
}

void DecalStudioPage::ApplyLoadedBundle(LoadedCarBundle&& bundle, const PageContext& context) {
    if (bundle.hasValidSkins && bundle.filteredBodyId > 0) {
        if (std::find(filteredCarBodyIds_.begin(), filteredCarBodyIds_.end(), bundle.filteredBodyId) ==
            filteredCarBodyIds_.end()) {
            filteredCarBodyIds_.push_back(bundle.filteredBodyId);
        }
        for (auto& car : allCars_) {
            if (car.id != bundle.filteredBodyId) continue;
            int prevSkinId = 0;
            if (selectedSkinIdx_ > 0 && selectedSkinIdx_ - 1 < static_cast<int>(car.skins.size())) {
                prevSkinId = car.skins[static_cast<size_t>(selectedSkinIdx_ - 1)].id;
            }
            car.skins.erase(
                std::remove_if(car.skins.begin(), car.skins.end(),
                               [&](const backend::StudioSkin& s) {
                                   return std::find(bundle.validSkinIds.begin(),
                                                    bundle.validSkinIds.end(),
                                                    s.id) == bundle.validSkinIds.end();
                               }),
                car.skins.end());
            selectedSkinIdx_ = 0;
            if (prevSkinId > 0) {
                for (size_t i = 0; i < car.skins.size(); ++i) {
                    if (car.skins[i].id == prevSkinId) {
                        selectedSkinIdx_ = static_cast<int>(i + 1);
                        break;
                    }
                }
            }
            RebuildCarDropdownLists();
            break;
        }
    }
    if (!bundle.success) {
        if (bundle.invalidTargetSkin) {
            selectedSkinIdx_ = 0;
        }
        lastLoadError_ = bundle.error.empty() ? Tr("Failed to load vehicle.") : bundle.error;
        PushToast(ToastTone::Error, Tr("Decal Studio"), lastLoadError_);
        LogError("Decal Studio", lastLoadError_);
        return;
    }
    if (context.renderer == nullptr || !context.renderer->valid()) {
        lastLoadError_ = Tr("Direct3D 11 device is unavailable.");
        return;
    }

    const bool bodyChanged = !hasLoadedCar_ || activeBodyId_ != bundle.assets.bodyId;
    hasLoadedCar_ = true;
    activeBodyId_ = bundle.assets.bodyId;
    activeCarName_ = bundle.assets.carName;
    loadWarning_ = bundle.assets.warning;
    lastLoadError_.clear();

    if (decalName_ == "Custom Decal" || decalName_.rfind("Custom ", 0) == 0) {
        decalName_ = "Custom " + activeCarName_ + " Decal";
    }

    bodyTex_ = std::move(bundle.bodyTex);
    chassisTex_ = std::move(bundle.chassisTex);
    maskTex_ = std::move(bundle.maskTex);
    wheelTex_ = std::move(bundle.wheelTex);
    decalTex_ = std::move(bundle.decalTex);
    decalIsDiffuse_ = bundle.assets.decalIsDiffuse;

    if (bodyChanged) {
        InitDefaultLayers(texSize_);
    }

    viewport_.LoadCar(context.renderer->device(), context.renderer->context(), bundle.bodyModel,
                      bundle.hasWheelModel ? &bundle.wheelModel : nullptr,
                      bundle.assets.materialRoles, chassisTex_.valid() ? &chassisTex_ : nullptr,
                      wheelTex_.valid() ? &wheelTex_ : nullptr);

    RebuildBaseAndComposite(context);

    if (!loadWarning_.empty()) {
        PushToast(ToastTone::Warning, activeCarName_, loadWarning_);
    } else {
        PushToast(ToastTone::Success, activeCarName_, Tr("3D model ready for painting."));
    }
    LogInfo("Decal Studio", "Loaded " + activeCarName_ + " (BodyID " +
                                std::to_string(activeBodyId_) + ").");
}

void DecalStudioPage::PollAsyncTasks(const PageContext& context) {
    if (downloadingUModel_ && umodelTask_.valid() &&
        umodelTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const auto result = umodelTask_.get();
        downloadingUModel_ = false;
        if (result.first) {
            umodelExe_ = result.second;
            umodelTaskError_.clear();
            PushToast(ToastTone::Success, Tr("UE Viewer installed"),
                      Tr("Ready to extract car meshes."));
            if (!hasLoadedCar_ && !loadingCar_) {
                StartLoadCar(context);
            }
        } else {
            umodelTaskError_ = Utf8FromPath(result.second);
            PushToast(ToastTone::Error, Tr("UE Viewer download failed"), umodelTaskError_);
        }
    }

    if (loadingCar_ && loadCarTask_.valid() &&
        loadCarTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        LoadedCarBundle bundle = loadCarTask_.get();
        loadingCar_ = false;
        loadingCarName_.clear();
        ApplyLoadedBundle(std::move(bundle), context);
    }

    if (actionBusy_ && actionTask_.valid() &&
        actionTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const ActionResult res = actionTask_.get();
        actionBusy_ = false;
        PushToast(res.success ? ToastTone::Success : ToastTone::Error, res.title, res.detail);
        if (res.success) {
            LogInfo("Decal Studio", res.title + ": " + res.detail);
        } else {
            LogError("Decal Studio", res.detail);
        }
    }
}

void DecalStudioPage::InitDefaultLayers(int newSize) {
    texSize_ = newSize;
    imageDragging_ = false;
    layers_.clear();
    PaintLayer layer;
    layer.name = "Decal Layer 1";
    layer.visible = true;
    layer.opacity = 1.0f;
    layer.blendMode = 0;
    layer.pixels.assign(static_cast<size_t>(texSize_) * static_cast<size_t>(texSize_) * 4, 0);
    layers_.push_back(std::move(layer));
    activeLayer_ = 0;
    undoStack_.clear();
    redoStack_.clear();

    baseBuffer_.width = texSize_;
    baseBuffer_.height = texSize_;
    baseBuffer_.pixels.assign(static_cast<size_t>(texSize_) * static_cast<size_t>(texSize_) * 4,
                              255);
    compositeBuffer_.width = texSize_;
    compositeBuffer_.height = texSize_;
    compositeBuffer_.pixels.assign(static_cast<size_t>(texSize_) * static_cast<size_t>(texSize_) * 4,
                                   255);
}

void DecalStudioPage::ResizeCanvas(int newSize, const PageContext& context) {
    if (newSize == texSize_ || newSize <= 0) return;

    for (auto& layer : layers_) {
        backend::RgbaImage src{texSize_, texSize_, layer.pixels};
        backend::RgbaImage dst = backend::ResizeRgbaImage(src, newSize, newSize);
        layer.pixels = std::move(dst.pixels);
    }
    if (bodyTex_.valid()) bodyTex_ = backend::ResizeRgbaImage(bodyTex_, newSize, newSize);
    if (maskTex_.valid()) maskTex_ = backend::ResizeRgbaImage(maskTex_, newSize, newSize);
    if (decalTex_.valid()) decalTex_ = backend::ResizeRgbaImage(decalTex_, newSize, newSize);

    texSize_ = newSize;
    baseBuffer_.width = texSize_;
    baseBuffer_.height = texSize_;
    baseBuffer_.pixels.assign(static_cast<size_t>(texSize_) * static_cast<size_t>(texSize_) * 4,
                              255);
    compositeBuffer_.width = texSize_;
    compositeBuffer_.height = texSize_;
    compositeBuffer_.pixels.assign(static_cast<size_t>(texSize_) * static_cast<size_t>(texSize_) * 4,
                                   255);
    undoStack_.clear();
    redoStack_.clear();
    for (int i = 0; i < static_cast<int>(layers_.size()); ++i)
        if (layers_[static_cast<size_t>(i)].isImage) RenderImageLayer(i);
    RebuildBaseAndComposite(context);
}

void DecalStudioPage::RebuildBaseAndComposite(const PageContext& context) {
    RebuildBaseBuffer();
    CompositeRect(0, 0, texSize_, texSize_);
    UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
}

void DecalStudioPage::RebuildBaseBuffer() {
    baseBuffer_.width = texSize_;
    baseBuffer_.height = texSize_;
    const size_t totalPixels = static_cast<size_t>(texSize_) * static_cast<size_t>(texSize_);
    baseBuffer_.pixels.resize(totalPixels * 4);

    const uint8_t pr = FloatToByte(primaryColor_[0]);
    const uint8_t pg = FloatToByte(primaryColor_[1]);
    const uint8_t pb = FloatToByte(primaryColor_[2]);
    const float sr = secondaryColor_[0] * 255.0f;
    const float sg = secondaryColor_[1] * 255.0f;
    const float sb = secondaryColor_[2] * 255.0f;

    if (!bodyTex_.valid() || bodyTex_.width != texSize_ || bodyTex_.height != texSize_) {
        for (size_t i = 0; i < totalPixels; ++i) {
            baseBuffer_.pixels[i * 4 + 0] = pr;
            baseBuffer_.pixels[i * 4 + 1] = pg;
            baseBuffer_.pixels[i * 4 + 2] = pb;
            baseBuffer_.pixels[i * 4 + 3] = 255;
        }
    } else {
        const bool hasMask =
            maskTex_.valid() && maskTex_.width == texSize_ && maskTex_.height == texSize_;
        const bool hasDecal =
            decalTex_.valid() && decalTex_.width == texSize_ && decalTex_.height == texSize_;
        constexpr float kGain = 1.0f / 172.0f;
        const float pfR = static_cast<float>(pr);
        const float pfG = static_cast<float>(pg);
        const float pfB = static_cast<float>(pb);

        for (size_t i = 0; i < totalPixels; ++i) {
            const size_t p = i * 4;
            const float br = static_cast<float>(bodyTex_.pixels[p + 0]);
            const float bg = static_cast<float>(bodyTex_.pixels[p + 1]);
            const float bb = static_cast<float>(bodyTex_.pixels[p + 2]);
            const float maskR = hasMask ? static_cast<float>(maskTex_.pixels[p + 0]) / 255.0f
                                        : (bodyTex_.pixels[p + 3] > 128 ? 1.0f : 0.0f);
            const float maskG = hasMask ? static_cast<float>(maskTex_.pixels[p + 1]) / 255.0f
                                        : 0.0f;

            float tr = br;
            float tg = bg;
            float tb = bb;

            if (maskR > 0.005f) {
                const float pR = (std::min)(255.0f, br * pfR * kGain);
                const float pG = (std::min)(255.0f, bg * pfG * kGain);
                const float pB = (std::min)(255.0f, bb * pfB * kGain);
                tr = br * (1.0f - maskR) + pR * maskR;
                tg = bg * (1.0f - maskR) + pG * maskR;
                tb = bb * (1.0f - maskR) + pB * maskR;
            }

            if (maskG > 0.005f) {
                const float sR = (std::min)(255.0f, br * sr * kGain);
                const float sG = (std::min)(255.0f, bg * sg * kGain);
                const float sB = (std::min)(255.0f, bb * sb * kGain);
                tr = tr * (1.0f - maskG) + sR * maskG;
                tg = tg * (1.0f - maskG) + sG * maskG;
                tb = tb * (1.0f - maskG) + sB * maskG;
            }

            if (hasDecal && decalIsDiffuse_) {
                // Painted decals (esports, licensed) replace the body artwork outright.
                const float da = static_cast<float>(decalTex_.pixels[p + 3]) / 255.0f;
                tr = tr * (1.0f - da) + static_cast<float>(decalTex_.pixels[p + 0]) * da;
                tg = tg * (1.0f - da) + static_cast<float>(decalTex_.pixels[p + 1]) * da;
                tb = tb * (1.0f - da) + static_cast<float>(decalTex_.pixels[p + 2]) * da;
            } else if (hasDecal) {
                const float da = static_cast<float>(decalTex_.pixels[p + 3]) / 255.0f;
                if (da > 0.004f) {
                    tr = tr * (1.0f - da) + sr * da;
                    tg = tg * (1.0f - da) + sg * da;
                    tb = tb * (1.0f - da) + sb * da;
                }
            }

            baseBuffer_.pixels[p + 0] =
                static_cast<uint8_t>(std::clamp(tr, 0.0f, 255.0f));
            baseBuffer_.pixels[p + 1] =
                static_cast<uint8_t>(std::clamp(tg, 0.0f, 255.0f));
            baseBuffer_.pixels[p + 2] =
                static_cast<uint8_t>(std::clamp(tb, 0.0f, 255.0f));
            baseBuffer_.pixels[p + 3] = 255;
        }
    }
}

void DecalStudioPage::CompositeRect(int minX, int minY, int maxX, int maxY) {
    if (!baseBuffer_.valid()) return;
    minX = std::clamp(minX, 0, texSize_);
    minY = std::clamp(minY, 0, texSize_);
    maxX = std::clamp(maxX, 0, texSize_);
    maxY = std::clamp(maxY, 0, texSize_);
    if (minX >= maxX || minY >= maxY) return;

    const bool useMask =
        maskToBody_ && maskTex_.valid() && maskTex_.width == texSize_ && maskTex_.height == texSize_;
    const bool fallbackBodyAlphaMask = maskToBody_ && !useMask && bodyTex_.valid() &&
                                       bodyTex_.width == texSize_ && bodyTex_.height == texSize_;

    for (int y = minY; y < maxY; ++y) {
        const size_t rowBase = static_cast<size_t>(y) * static_cast<size_t>(texSize_);
        for (int x = minX; x < maxX; ++x) {
            const size_t p = (rowBase + static_cast<size_t>(x)) * 4;
            float r = static_cast<float>(baseBuffer_.pixels[p + 0]) / 255.0f;
            float g = static_cast<float>(baseBuffer_.pixels[p + 1]) / 255.0f;
            float b = static_cast<float>(baseBuffer_.pixels[p + 2]) / 255.0f;

            float maskWeight = 1.0f;
            if (useMask) {
                const uint8_t mr = maskTex_.pixels[p + 0];
                const uint8_t mg = maskTex_.pixels[p + 1];
                maskWeight = static_cast<float>((std::max)(mr, mg)) / 255.0f;
            } else if (fallbackBodyAlphaMask) {
                maskWeight = bodyTex_.pixels[p + 3] > 128 ? 1.0f : 0.0f;
            }

            if (maskWeight > 0.002f) {
                for (const auto& layer : layers_) {
                    if (!layer.visible || layer.opacity <= 0.001f ||
                        layer.pixels.size() != compositeBuffer_.pixels.size()) {
                        continue;
                    }
                    const float la =
                        (static_cast<float>(layer.pixels[p + 3]) / 255.0f) * layer.opacity *
                        maskWeight;
                    if (la <= 0.001f) continue;

                    const float lr = static_cast<float>(layer.pixels[p + 0]) / 255.0f;
                    const float lg = static_cast<float>(layer.pixels[p + 1]) / 255.0f;
                    const float lb = static_cast<float>(layer.pixels[p + 2]) / 255.0f;

                    const float br = BlendChannel(r, lr, layer.blendMode);
                    const float bg = BlendChannel(g, lg, layer.blendMode);
                    const float bb = BlendChannel(b, lb, layer.blendMode);

                    r = r * (1.0f - la) + br * la;
                    g = g * (1.0f - la) + bg * la;
                    b = b * (1.0f - la) + bb * la;
                }
            }

            compositeBuffer_.pixels[p + 0] = FloatToByte(r);
            compositeBuffer_.pixels[p + 1] = FloatToByte(g);
            compositeBuffer_.pixels[p + 2] = FloatToByte(b);
            compositeBuffer_.pixels[p + 3] = 255;
        }
    }
}

void DecalStudioPage::UploadDirtyComposite(const PageContext& context, int minX, int minY, int maxX,
                                           int maxY) {
    if (context.renderer == nullptr || !context.renderer->valid()) return;
    if (!compositeBuffer_.valid()) return;
    viewport_.UpdatePaintTexture(context.renderer->device(), context.renderer->context(),
                                 compositeBuffer_, minX, minY, maxX, maxY);
}

void DecalStudioPage::PushUndo(UndoEntry&& entry) {
    redoStack_.clear();
    if (undoStack_.size() >= kMaxUndoSteps) {
        undoStack_.erase(undoStack_.begin());
    }
    undoStack_.push_back(std::move(entry));
}

void DecalStudioPage::AddLayer() {
    UndoEntry entry;
    entry.kind = UndoEntry::Kind::AddLayer;
    entry.layerIndex = static_cast<int>(layers_.size());
    entry.prevActiveLayer = activeLayer_;
    PaintLayer layer;
    layer.name = "Layer " + std::to_string(layers_.size() + 1);
    layer.visible = true;
    layer.opacity = 1.0f;
    layer.blendMode = 0;
    layer.pixels.assign(static_cast<size_t>(texSize_) * static_cast<size_t>(texSize_) * 4, 0);
    layers_.push_back(std::move(layer));
    activeLayer_ = static_cast<int>(layers_.size()) - 1;
    entry.nextActiveLayer = activeLayer_;
    PushUndo(std::move(entry));
}

void DecalStudioPage::ClearActiveLayer(const PageContext& context) {
    if (layers_.empty() || ActiveIsImage()) return;
    auto& layer = layers_[static_cast<size_t>(activeLayer_)];
    UndoEntry entry;
    entry.kind = UndoEntry::Kind::Pixels;
    entry.layerIndex = activeLayer_;
    entry.minX = 0;
    entry.minY = 0;
    entry.maxX = texSize_;
    entry.maxY = texSize_;
    entry.beforePixels = layer.pixels;
    std::fill(layer.pixels.begin(), layer.pixels.end(), uint8_t{0});
    entry.afterPixels = layer.pixels;
    PushUndo(std::move(entry));
    CompositeRect(0, 0, texSize_, texSize_);
    UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
}

void DecalStudioPage::DeleteActiveLayer(const PageContext& context) {
    if (layers_.size() <= 1) return;
    UndoEntry entry;
    entry.kind = UndoEntry::Kind::RemoveLayer;
    entry.layerIndex = activeLayer_;
    entry.prevActiveLayer = activeLayer_;
    entry.removedLayer = std::move(layers_[static_cast<size_t>(activeLayer_)]);
    layers_.erase(layers_.begin() + activeLayer_);
    activeLayer_ = std::clamp(activeLayer_ - 1, 0, static_cast<int>(layers_.size()) - 1);
    entry.nextActiveLayer = activeLayer_;
    PushUndo(std::move(entry));
    CompositeRect(0, 0, texSize_, texSize_);
    UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
}

void DecalStudioPage::StampUvGuideLayer(const PageContext& context) {
    if (!viewport_.HasCar()) return;
    const auto& model = viewport_.CarModel();
    const auto& primIndices = viewport_.PaintPrimitiveIndices();
    if (primIndices.empty()) return;

    UndoEntry entry;
    entry.kind = UndoEntry::Kind::AddLayer;
    entry.layerIndex = static_cast<int>(layers_.size());
    entry.prevActiveLayer = activeLayer_;

    PaintLayer guide;
    guide.name = "UV Wireframe Guide";
    guide.visible = true;
    guide.opacity = 0.65f;
    guide.blendMode = 0;
    guide.pixels.assign(static_cast<size_t>(texSize_) * static_cast<size_t>(texSize_) * 4, 0);

    auto drawLinePixel = [&](int x0, int y0, int x1, int y1) {
        int dx = std::abs(x1 - x0);
        int dy = -std::abs(y1 - y0);
        int sx = x0 < x1 ? 1 : -1;
        int sy = y0 < y1 ? 1 : -1;
        int err = dx + dy;
        for (int step = 0; step <= dx - dy + 2; ++step) {
            if (x0 >= 0 && x0 < texSize_ && y0 >= 0 && y0 < texSize_) {
                const size_t p = (static_cast<size_t>(y0) * static_cast<size_t>(texSize_) +
                                  static_cast<size_t>(x0)) *
                                 4;
                guide.pixels[p + 0] = 96;
                guide.pixels[p + 1] = 215;
                guide.pixels[p + 2] = 255;
                guide.pixels[p + 3] = 230;
            }
            if (x0 == x1 && y0 == y1) break;
            const int e2 = 2 * err;
            if (e2 >= dy) {
                err += dy;
                x0 += sx;
            }
            if (e2 <= dx) {
                err += dx;
                y0 += sy;
            }
        }
    };

    const float scale = static_cast<float>(texSize_ - 1);
    for (int pIdx : primIndices) {
        if (pIdx < 0 || pIdx >= static_cast<int>(model.primitives.size())) continue;
        const auto& prim = model.primitives[static_cast<size_t>(pIdx)];
        for (size_t i = 0; i + 2 < prim.indices.size(); i += 3) {
            const auto& v0 = prim.vertices[prim.indices[i + 0]];
            const auto& v1 = prim.vertices[prim.indices[i + 1]];
            const auto& v2 = prim.vertices[prim.indices[i + 2]];
            const int x0 = static_cast<int>(std::round(v0.u * scale));
            const int y0 = static_cast<int>(std::round(v0.v * scale));
            const int x1 = static_cast<int>(std::round(v1.u * scale));
            const int y1 = static_cast<int>(std::round(v1.v * scale));
            const int x2 = static_cast<int>(std::round(v2.u * scale));
            const int y2 = static_cast<int>(std::round(v2.v * scale));
            drawLinePixel(x0, y0, x1, y1);
            drawLinePixel(x1, y1, x2, y2);
            drawLinePixel(x2, y2, x0, y0);
        }
    }

    layers_.push_back(std::move(guide));
    activeLayer_ = static_cast<int>(layers_.size()) - 1;
    entry.nextActiveLayer = activeLayer_;
    PushUndo(std::move(entry));
    CompositeRect(0, 0, texSize_, texSize_);
    UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
}

void DecalStudioPage::Undo(const PageContext& context) {
    if (undoStack_.empty()) return;
    UndoEntry e = std::move(undoStack_.back());
    undoStack_.pop_back();

    if (e.kind == UndoEntry::Kind::Pixels) {
        if (e.layerIndex >= 0 && e.layerIndex < static_cast<int>(layers_.size())) {
            auto& pix = layers_[static_cast<size_t>(e.layerIndex)].pixels;
            const int spanW = e.maxX - e.minX;
            const int spanH = e.maxY - e.minY;
            if (static_cast<int>(e.beforePixels.size()) == spanW * spanH * 4) {
                for (int dy = 0; dy < spanH; ++dy) {
                    const size_t dstOff =
                        (static_cast<size_t>(e.minY + dy) * static_cast<size_t>(texSize_) +
                         static_cast<size_t>(e.minX)) *
                        4;
                    const size_t srcOff = static_cast<size_t>(dy) * static_cast<size_t>(spanW) * 4;
                    std::copy_n(e.beforePixels.data() + srcOff, static_cast<size_t>(spanW) * 4,
                                pix.data() + dstOff);
                }
            }
            CompositeRect(e.minX, e.minY, e.maxX, e.maxY);
            UploadDirtyComposite(context, e.minX, e.minY, e.maxX, e.maxY);
        }
    } else if (e.kind == UndoEntry::Kind::AddLayer) {
        if (e.layerIndex >= 0 && e.layerIndex < static_cast<int>(layers_.size()) &&
            layers_.size() > 1) {
            e.removedLayer = std::move(layers_[static_cast<size_t>(e.layerIndex)]);
            layers_.erase(layers_.begin() + e.layerIndex);
            activeLayer_ = std::clamp(e.prevActiveLayer, 0, static_cast<int>(layers_.size()) - 1);
            CompositeRect(0, 0, texSize_, texSize_);
            UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
        }
    } else if (e.kind == UndoEntry::Kind::RemoveLayer) {
        const int pos = std::clamp(e.layerIndex, 0, static_cast<int>(layers_.size()));
        layers_.insert(layers_.begin() + pos, e.removedLayer);
        activeLayer_ = pos;
        CompositeRect(0, 0, texSize_, texSize_);
        UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
    } else if (e.kind == UndoEntry::Kind::ImageEdit) {
        if (e.layerIndex >= 0 && e.layerIndex < static_cast<int>(layers_.size())) {
            layers_[static_cast<size_t>(e.layerIndex)].image = e.imageBefore;
            activeLayer_ = e.layerIndex;
            RefreshImageLayer(e.layerIndex, context);
        }
    }
    redoStack_.push_back(std::move(e));
}

void DecalStudioPage::Redo(const PageContext& context) {
    if (redoStack_.empty()) return;
    UndoEntry e = std::move(redoStack_.back());
    redoStack_.pop_back();

    if (e.kind == UndoEntry::Kind::Pixels) {
        if (e.layerIndex >= 0 && e.layerIndex < static_cast<int>(layers_.size())) {
            auto& pix = layers_[static_cast<size_t>(e.layerIndex)].pixels;
            const int spanW = e.maxX - e.minX;
            const int spanH = e.maxY - e.minY;
            if (static_cast<int>(e.afterPixels.size()) == spanW * spanH * 4) {
                for (int dy = 0; dy < spanH; ++dy) {
                    const size_t dstOff =
                        (static_cast<size_t>(e.minY + dy) * static_cast<size_t>(texSize_) +
                         static_cast<size_t>(e.minX)) *
                        4;
                    const size_t srcOff = static_cast<size_t>(dy) * static_cast<size_t>(spanW) * 4;
                    std::copy_n(e.afterPixels.data() + srcOff, static_cast<size_t>(spanW) * 4,
                                pix.data() + dstOff);
                }
            }
            CompositeRect(e.minX, e.minY, e.maxX, e.maxY);
            UploadDirtyComposite(context, e.minX, e.minY, e.maxX, e.maxY);
        }
    } else if (e.kind == UndoEntry::Kind::AddLayer) {
        const int pos = std::clamp(e.layerIndex, 0, static_cast<int>(layers_.size()));
        layers_.insert(layers_.begin() + pos, e.removedLayer);
        activeLayer_ = pos;
        CompositeRect(0, 0, texSize_, texSize_);
        UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
    } else if (e.kind == UndoEntry::Kind::RemoveLayer) {
        if (e.layerIndex >= 0 && e.layerIndex < static_cast<int>(layers_.size()) &&
            layers_.size() > 1) {
            layers_.erase(layers_.begin() + e.layerIndex);
            activeLayer_ = std::clamp(e.nextActiveLayer, 0, static_cast<int>(layers_.size()) - 1);
            CompositeRect(0, 0, texSize_, texSize_);
            UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
        }
    } else if (e.kind == UndoEntry::Kind::ImageEdit) {
        if (e.layerIndex >= 0 && e.layerIndex < static_cast<int>(layers_.size())) {
            layers_[static_cast<size_t>(e.layerIndex)].image = e.imageAfter;
            activeLayer_ = e.layerIndex;
            RefreshImageLayer(e.layerIndex, context);
        }
    }
    e.time = -1.0;  // never merge a redone edit with the next drag
    undoStack_.push_back(std::move(e));
}

void DecalStudioPage::BeginStroke() {
    if (layers_.empty() || strokeActive_) return;
    strokeActive_ = true;
    strokeLayer_ = activeLayer_;
    strokeBeforeFull_ = layers_[static_cast<size_t>(strokeLayer_)].pixels;
    strokeCoverage_.assign(static_cast<size_t>(texSize_) * static_cast<size_t>(texSize_), 0);
    strokeMinX_ = texSize_;
    strokeMinY_ = texSize_;
    strokeMaxX_ = 0;
    strokeMaxY_ = 0;
    hasLastStrokeUv_ = false;
}

void DecalStudioPage::CommitStroke() {
    if (!strokeActive_) return;
    strokeActive_ = false;
    hasLastStrokeUv_ = false;
    painting3D_ = false;
    painting2D_ = false;

    if (strokeMinX_ < strokeMaxX_ && strokeMinY_ < strokeMaxY_ &&
        strokeLayer_ >= 0 && strokeLayer_ < static_cast<int>(layers_.size())) {
        const int minX = std::clamp(strokeMinX_, 0, texSize_);
        const int minY = std::clamp(strokeMinY_, 0, texSize_);
        const int maxX = std::clamp(strokeMaxX_, 0, texSize_);
        const int maxY = std::clamp(strokeMaxY_, 0, texSize_);
        const int spanW = maxX - minX;
        const int spanH = maxY - minY;
        if (spanW > 0 && spanH > 0) {
            UndoEntry entry;
            entry.kind = UndoEntry::Kind::Pixels;
            entry.layerIndex = strokeLayer_;
            entry.minX = minX;
            entry.minY = minY;
            entry.maxX = maxX;
            entry.maxY = maxY;
            entry.beforePixels.resize(static_cast<size_t>(spanW) * static_cast<size_t>(spanH) * 4);
            entry.afterPixels.resize(static_cast<size_t>(spanW) * static_cast<size_t>(spanH) * 4);
            const auto& afterFull = layers_[static_cast<size_t>(strokeLayer_)].pixels;
            for (int dy = 0; dy < spanH; ++dy) {
                const size_t fullOff =
                    (static_cast<size_t>(minY + dy) * static_cast<size_t>(texSize_) +
                     static_cast<size_t>(minX)) *
                    4;
                const size_t subOff = static_cast<size_t>(dy) * static_cast<size_t>(spanW) * 4;
                std::copy_n(strokeBeforeFull_.data() + fullOff, static_cast<size_t>(spanW) * 4,
                            entry.beforePixels.data() + subOff);
                std::copy_n(afterFull.data() + fullOff, static_cast<size_t>(spanW) * 4,
                            entry.afterPixels.data() + subOff);
            }
            PushUndo(std::move(entry));
        }
    }
    strokeBeforeFull_.clear();
    strokeCoverage_.clear();
}

void DecalStudioPage::DabCircle(int layerIdx, float cx, float cy, float radiusPx, uint8_t cr,
                                uint8_t cg, uint8_t cb, float hardness, float opacity,
                                bool erase) {
    if (layerIdx < 0 || layerIdx >= static_cast<int>(layers_.size())) return;
    auto& layerPix = layers_[static_cast<size_t>(layerIdx)].pixels;
    if (layerPix.size() != strokeBeforeFull_.size()) return;

    const int rCeil = static_cast<int>(std::ceil(radiusPx)) + 1;
    const int x0 = (std::max)(0, static_cast<int>(std::floor(cx)) - rCeil);
    const int y0 = (std::max)(0, static_cast<int>(std::floor(cy)) - rCeil);
    const int x1 = (std::min)(texSize_, static_cast<int>(std::ceil(cx)) + rCeil);
    const int y1 = (std::min)(texSize_, static_cast<int>(std::ceil(cy)) + rCeil);
    if (x0 >= x1 || y0 >= y1) return;

    strokeMinX_ = (std::min)(strokeMinX_, x0);
    strokeMinY_ = (std::min)(strokeMinY_, y0);
    strokeMaxX_ = (std::max)(strokeMaxX_, x1);
    strokeMaxY_ = (std::max)(strokeMaxY_, y1);

    const float invRadius = 1.0f / (std::max)(0.5f, radiusPx);
    const float softSpan = (std::max)(0.001f, 1.0f - hardness);

    for (int y = y0; y < y1; ++y) {
        const float dy = (static_cast<float>(y) + 0.5f) - cy;
        const size_t rowIdx = static_cast<size_t>(y) * static_cast<size_t>(texSize_);
        for (int x = x0; x < x1; ++x) {
            const float dx = (static_cast<float>(x) + 0.5f) - cx;
            const float distNorm = std::sqrt(dx * dx + dy * dy) * invRadius;
            if (distNorm >= 1.0f) continue;

            float falloff = 1.0f;
            if (hardness < 0.99f && distNorm > hardness) {
                const float t = std::clamp(1.0f - (distNorm - hardness) / softSpan, 0.0f, 1.0f);
                falloff = t * t * (3.0f - 2.0f * t);
            }

            const float desiredCov = std::clamp(falloff * opacity, 0.0f, 1.0f);
            const uint8_t desiredCovByte = FloatToByte(desiredCov);
            const size_t covIdx = rowIdx + static_cast<size_t>(x);
            if (desiredCovByte <= strokeCoverage_[covIdx]) continue;
            strokeCoverage_[covIdx] = desiredCovByte;

            const size_t p = covIdx * 4;
            const float sa = static_cast<float>(desiredCovByte) / 255.0f;
            const float br = static_cast<float>(strokeBeforeFull_[p + 0]);
            const float bg = static_cast<float>(strokeBeforeFull_[p + 1]);
            const float bb = static_cast<float>(strokeBeforeFull_[p + 2]);
            const float ba = static_cast<float>(strokeBeforeFull_[p + 3]) / 255.0f;

            if (erase) {
                const float outA = ba * (1.0f - sa);
                layerPix[p + 0] = strokeBeforeFull_[p + 0];
                layerPix[p + 1] = strokeBeforeFull_[p + 1];
                layerPix[p + 2] = strokeBeforeFull_[p + 2];
                layerPix[p + 3] = FloatToByte(outA);
            } else {
                const float outA = sa + ba * (1.0f - sa);
                if (outA <= 0.001f) {
                    layerPix[p + 3] = 0;
                } else {
                    const float outR = (static_cast<float>(cr) * sa + br * ba * (1.0f - sa)) / outA;
                    const float outG = (static_cast<float>(cg) * sa + bg * ba * (1.0f - sa)) / outA;
                    const float outB = (static_cast<float>(cb) * sa + bb * ba * (1.0f - sa)) / outA;
                    layerPix[p + 0] = static_cast<uint8_t>(std::clamp(outR, 0.0f, 255.0f));
                    layerPix[p + 1] = static_cast<uint8_t>(std::clamp(outG, 0.0f, 255.0f));
                    layerPix[p + 2] = static_cast<uint8_t>(std::clamp(outB, 0.0f, 255.0f));
                    layerPix[p + 3] = FloatToByte(outA);
                }
            }
        }
    }
}

void DecalStudioPage::StampBrushAtUv(float u, float v, int& ioDirtyMinX,
                                     int& ioDirtyMinY, int& ioDirtyMaxX, int& ioDirtyMaxY) {
    if (!strokeActive_) BeginStroke();
    const float radiusPx =
        (std::max)(1.5f, (brushSizePx_ * 0.5f) * (static_cast<float>(texSize_) / 1024.0f));
    const uint8_t cr = FloatToByte(brushColor_[0]);
    const uint8_t cg = FloatToByte(brushColor_[1]);
    const uint8_t cb = FloatToByte(brushColor_[2]);
    const bool erase = (tool_ == Tool::Eraser);

    float uStart = u;
    float vStart = v;
    if (hasLastStrokeUv_) {
        const float du = u - lastStrokeU_;
        const float dv = v - lastStrokeV_;
        // Skip interpolation across UV island jumps so unrelated body parts never streak.
        if (std::sqrt(du * du + dv * dv) < 0.16f) {
            uStart = lastStrokeU_;
            vStart = lastStrokeV_;
        }
    }

    const float x0 = uStart * static_cast<float>(texSize_);
    const float y0 = vStart * static_cast<float>(texSize_);
    const float x1 = u * static_cast<float>(texSize_);
    const float y1 = v * static_cast<float>(texSize_);
    const float dist = std::sqrt((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
    const float step = (std::max)(2.0f, radiusPx * 0.28f);
    const int steps = (std::max)(1, static_cast<int>(std::ceil(dist / step)));

    for (int s = 0; s <= steps; ++s) {
        const float t = static_cast<float>(s) / static_cast<float>(steps);
        const float cx = x0 + (x1 - x0) * t;
        const float cy = y0 + (y1 - y0) * t;
        DabCircle(strokeLayer_, cx, cy, radiusPx, cr, cg, cb, brushHardness_, brushOpacity_,
                  erase);
        const int pad = static_cast<int>(std::ceil(radiusPx)) + 2;
        ioDirtyMinX = (std::min)(ioDirtyMinX, static_cast<int>(std::floor(cx)) - pad);
        ioDirtyMinY = (std::min)(ioDirtyMinY, static_cast<int>(std::floor(cy)) - pad);
        ioDirtyMaxX = (std::max)(ioDirtyMaxX, static_cast<int>(std::ceil(cx)) + pad);
        ioDirtyMaxY = (std::max)(ioDirtyMaxY, static_cast<int>(std::ceil(cy)) + pad);
    }

    hasLastStrokeUv_ = true;
    lastStrokeU_ = u;
    lastStrokeV_ = v;
}

// ---------------------------------------------------------------------------
// Image layers
// ---------------------------------------------------------------------------

bool DecalStudioPage::ActiveIsImage() const {
    return activeLayer_ >= 0 && activeLayer_ < static_cast<int>(layers_.size()) &&
           layers_[static_cast<size_t>(activeLayer_)].isImage;
}

void DecalStudioPage::RenderImageLayer(int index) {
    if (index < 0 || index >= static_cast<int>(layers_.size())) return;
    auto& layer = layers_[static_cast<size_t>(index)];
    layer.pixels.assign(static_cast<size_t>(texSize_) * static_cast<size_t>(texSize_) * 4, 0);
    if (!layer.isImage || !layer.image.image || !layer.image.image->valid()) return;

    const auto& src = layer.image;
    const auto& img = *src.image;
    const float targetSize = src.scale * static_cast<float>(texSize_);
    const float longer = static_cast<float>((std::max)(img.width, img.height));
    const float scaleX = (std::max)(1.0f, targetSize * (static_cast<float>(img.width) / longer));
    const float scaleY = (std::max)(1.0f, targetSize * (static_cast<float>(img.height) / longer));
    const float halfDiag = 0.5f * std::sqrt(scaleX * scaleX + scaleY * scaleY);

    const float cx = src.u * static_cast<float>(texSize_);
    const float cy = src.v * static_cast<float>(texSize_);
    const int minX = std::clamp(static_cast<int>(std::floor(cx - halfDiag)) - 1, 0, texSize_);
    const int minY = std::clamp(static_cast<int>(std::floor(cy - halfDiag)) - 1, 0, texSize_);
    const int maxX = std::clamp(static_cast<int>(std::ceil(cx + halfDiag)) + 1, 0, texSize_);
    const int maxY = std::clamp(static_cast<int>(std::ceil(cy + halfDiag)) + 1, 0, texSize_);
    if (minX >= maxX || minY >= maxY) return;

    const float rad = src.angleDeg * (kPi / 180.0f);
    const float cosA = std::cos(-rad);
    const float sinA = std::sin(-rad);
    const float sw = static_cast<float>(img.width);
    const float sh = static_cast<float>(img.height);
    const float tintK = std::clamp(src.tintAmount, 0.0f, 1.0f);

    auto sample = [&](int xIdx, int yIdx, int c) {
        return static_cast<float>(
            img.pixels[(static_cast<size_t>(yIdx) * static_cast<size_t>(img.width) + static_cast<size_t>(xIdx)) * 4 +
                       static_cast<size_t>(c)]);
    };

    for (int y = minY; y < maxY; ++y) {
        for (int x = minX; x < maxX; ++x) {
            const float dx = (static_cast<float>(x) + 0.5f) - cx;
            const float dy = (static_cast<float>(y) + 0.5f) - cy;
            const float lx = dx * cosA - dy * sinA;
            const float ly = dx * sinA + dy * cosA;
            float sx = (lx / scaleX + 0.5f) * (sw - 1.0f);
            float sy = (ly / scaleY + 0.5f) * (sh - 1.0f);
            if (sx < 0.0f || sy < 0.0f || sx > sw - 1.0f || sy > sh - 1.0f) continue;
            if (src.flipX) sx = (sw - 1.0f) - sx;
            if (src.flipY) sy = (sh - 1.0f) - sy;

            const int ix0 = std::clamp(static_cast<int>(std::floor(sx)), 0, img.width - 1);
            const int iy0 = std::clamp(static_cast<int>(std::floor(sy)), 0, img.height - 1);
            const int ix1 = (std::min)(ix0 + 1, img.width - 1);
            const int iy1 = (std::min)(iy0 + 1, img.height - 1);
            const float fx = sx - static_cast<float>(ix0);
            const float fy = sy - static_cast<float>(iy0);
            float rgba[4];
            for (int c = 0; c < 4; ++c) {
                const float top = sample(ix0, iy0, c) * (1.0f - fx) + sample(ix1, iy0, c) * fx;
                const float bot = sample(ix0, iy1, c) * (1.0f - fx) + sample(ix1, iy1, c) * fx;
                rgba[c] = top * (1.0f - fy) + bot * fy;
            }
            if (rgba[3] <= 0.5f) continue;
            if (tintK > 0.001f) {
                // Tint keeps the picture's shading: multiply luminance by the tint colour.
                const float lum = (0.299f * rgba[0] + 0.587f * rgba[1] + 0.114f * rgba[2]);
                for (int c = 0; c < 3; ++c) rgba[c] = rgba[c] * (1.0f - tintK) + lum * src.tint[c] * tintK;
            }
            const size_t p = (static_cast<size_t>(y) * static_cast<size_t>(texSize_) + static_cast<size_t>(x)) * 4;
            for (int c = 0; c < 4; ++c)
                layer.pixels[p + static_cast<size_t>(c)] = static_cast<uint8_t>(std::clamp(rgba[c], 0.0f, 255.0f));
        }
    }
}

void DecalStudioPage::RefreshImageLayer(int index, const PageContext& context) {
    RenderImageLayer(index);
    CompositeRect(0, 0, texSize_, texSize_);
    UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
}

void DecalStudioPage::EditImageLayer(int index, const std::function<void(ImageSource&)>& edit,
                                     const PageContext& context) {
    if (index < 0 || index >= static_cast<int>(layers_.size())) return;
    auto& layer = layers_[static_cast<size_t>(index)];
    if (!layer.isImage) return;
    // Continuous edits (a drag, a slider sweep, scrolling) collapse into one undo step.
    const double now = ImGui::GetTime();
    const bool merge = !undoStack_.empty() && undoStack_.back().kind == UndoEntry::Kind::ImageEdit &&
                       undoStack_.back().layerIndex == index &&
                       (now - undoStack_.back().time < 0.6 || ImGui::IsMouseDown(ImGuiMouseButton_Left));
    if (!merge) {
        UndoEntry entry;
        entry.kind = UndoEntry::Kind::ImageEdit;
        entry.layerIndex = index;
        entry.imageBefore = layer.image;
        PushUndo(std::move(entry));
    }
    edit(layer.image);
    layer.image.u = std::clamp(layer.image.u, 0.0f, 1.0f);
    layer.image.v = std::clamp(layer.image.v, 0.0f, 1.0f);
    layer.image.scale = std::clamp(layer.image.scale, 0.01f, 1.5f);
    while (layer.image.angleDeg > 180.0f) layer.image.angleDeg -= 360.0f;
    while (layer.image.angleDeg < -180.0f) layer.image.angleDeg += 360.0f;
    undoStack_.back().imageAfter = layer.image;
    undoStack_.back().time = now;
    RefreshImageLayer(index, context);
}

int DecalStudioPage::HitImageLayer(float u, float v) const {
    for (int i = static_cast<int>(layers_.size()) - 1; i >= 0; --i) {
        const auto& layer = layers_[static_cast<size_t>(i)];
        if (!layer.isImage || !layer.visible || !layer.image.image) continue;
        const auto& src = layer.image;
        const float longer = static_cast<float>((std::max)(src.image->width, src.image->height));
        const float hx = 0.5f * src.scale * static_cast<float>(src.image->width) / longer;
        const float hy = 0.5f * src.scale * static_cast<float>(src.image->height) / longer;
        const float rad = src.angleDeg * (kPi / 180.0f);
        const float dx = u - src.u;
        const float dy = v - src.v;
        const float lx = dx * std::cos(-rad) - dy * std::sin(-rad);
        const float ly = dx * std::sin(-rad) + dy * std::cos(-rad);
        if (std::abs(lx) <= hx && std::abs(ly) <= hy) return i;
    }
    return -1;
}

void DecalStudioPage::CreateImageLayer(float u, float v, const PageContext& context) {
    if (!pendingImage_ || !hasLoadedCar_) return;
    AddLayer();
    auto& layer = layers_[static_cast<size_t>(activeLayer_)];
    layer.isImage = true;
    layer.image = ImageSource{};
    layer.image.image = pendingImage_;
    layer.image.file = pendingImageName_;
    layer.image.u = u;
    layer.image.v = v;
    std::string stem = pendingImageName_;
    if (const auto dot = stem.find_last_of('.'); dot != std::string::npos && dot > 0) stem.resize(dot);
    layer.name = stem.empty() ? "Image" : (stem.size() > 32 ? stem.substr(0, 32) : stem);
    pendingImage_.reset();
    pendingImageName_.clear();
    secTool_ = true;
    RefreshImageLayer(activeLayer_, context);
}

void DecalStudioPage::DuplicateActiveLayer(const PageContext& context) {
    if (activeLayer_ < 0 || activeLayer_ >= static_cast<int>(layers_.size())) return;
    PaintLayer copy = layers_[static_cast<size_t>(activeLayer_)];
    copy.name += " copy";
    if (copy.isImage) {
        copy.image.u = std::clamp(copy.image.u + 0.03f, 0.0f, 1.0f);
        copy.image.v = std::clamp(copy.image.v + 0.03f, 0.0f, 1.0f);
    }
    UndoEntry entry;
    entry.kind = UndoEntry::Kind::AddLayer;
    entry.layerIndex = activeLayer_ + 1;
    entry.prevActiveLayer = activeLayer_;
    layers_.insert(layers_.begin() + activeLayer_ + 1, std::move(copy));
    activeLayer_ += 1;
    entry.nextActiveLayer = activeLayer_;
    PushUndo(std::move(entry));
    if (layers_[static_cast<size_t>(activeLayer_)].isImage) RenderImageLayer(activeLayer_);
    CompositeRect(0, 0, texSize_, texSize_);
    UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
}

void DecalStudioPage::ImagePress(float u, float v, const PageContext& context) {
    if (pendingImage_) {
        CreateImageLayer(u, v, context);
        imageDragging_ = true;
        dragOffU_ = 0.0f;
        dragOffV_ = 0.0f;
        return;
    }
    const int hit = HitImageLayer(u, v);
    if (hit >= 0) activeLayer_ = hit;
    if (!ActiveIsImage()) {
        PushToast(ToastTone::Info, Tr("Image"), Tr("Import an image first, or click one already on the car."));
        return;
    }
    const auto& src = layers_[static_cast<size_t>(activeLayer_)].image;
    if (hit == activeLayer_) {
        dragOffU_ = src.u - u;
        dragOffV_ = src.v - v;
    } else {
        dragOffU_ = 0.0f;
        dragOffV_ = 0.0f;
        EditImageLayer(activeLayer_, [&](ImageSource& s) { s.u = u; s.v = v; }, context);
    }
    imageDragging_ = true;
}

void DecalStudioPage::ImageDrag(float u, float v, const PageContext& context) {
    if (!imageDragging_ || !ActiveIsImage()) return;
    const float nu = u + dragOffU_;
    const float nv = v + dragOffV_;
    const auto& src = layers_[static_cast<size_t>(activeLayer_)].image;
    if (std::abs(nu - src.u) < 1e-5f && std::abs(nv - src.v) < 1e-5f) return;
    EditImageLayer(activeLayer_, [&](ImageSource& s) { s.u = nu; s.v = nv; }, context);
}

bool DecalStudioPage::PrepareLayerForPaint(bool erase) {
    if (!ActiveIsImage()) return true;
    if (erase) {
        PushToast(ToastTone::Info, Tr("Image layer"),
                  Tr("Image layers can't be erased. Lower its opacity or delete the layer instead."));
        return false;
    }
    // Paint goes on a fresh layer above the picture so the image stays editable.
    const int above = activeLayer_;
    AddLayer();
    if (activeLayer_ != above + 1 && activeLayer_ == static_cast<int>(layers_.size()) - 1 &&
        above + 1 < static_cast<int>(layers_.size()) - 1) {
        std::rotate(layers_.begin() + above + 1, layers_.end() - 1, layers_.end());
        activeLayer_ = above + 1;
        if (!undoStack_.empty()) {
            undoStack_.back().layerIndex = activeLayer_;
            undoStack_.back().nextActiveLayer = activeLayer_;
        }
    }
    PushToast(ToastTone::Info, Tr("New paint layer"), Tr("Painting on a new layer above the image."));
    return true;
}

void DecalStudioPage::ToolPress(float u, float v, bool fromUv, const PageContext& context) {
    switch (tool_) {
        case Tool::Eyedropper: PickColorAtUv(u, v); break;
        case Tool::Fill:
            if (PrepareLayerForPaint(false)) FloodFillAtUv(u, v, context);
            break;
        case Tool::Sticker: ImagePress(u, v, context); break;
        case Tool::Brush:
        case Tool::Eraser:
            if (PrepareLayerForPaint(tool_ == Tool::Eraser)) {
                BeginStroke();
                (fromUv ? painting2D_ : painting3D_) = true;
            }
            break;
        default: break;
    }
}

void DecalStudioPage::FloodFillAtUv(float u, float v, const PageContext& context) {
    if (layers_.empty()) return;
    const int sx = std::clamp(static_cast<int>(std::floor(u * static_cast<float>(texSize_))), 0,
                              texSize_ - 1);
    const int sy = std::clamp(static_cast<int>(std::floor(v * static_cast<float>(texSize_))), 0,
                              texSize_ - 1);

    auto& layerPix = layers_[static_cast<size_t>(activeLayer_)].pixels;
    const size_t seedP =
        (static_cast<size_t>(sy) * static_cast<size_t>(texSize_) + static_cast<size_t>(sx)) * 4;
    const uint8_t sr = layerPix[seedP + 0];
    const uint8_t sg = layerPix[seedP + 1];
    const uint8_t sb = layerPix[seedP + 2];
    const uint8_t sa = layerPix[seedP + 3];

    const uint8_t fr = FloatToByte(brushColor_[0]);
    const uint8_t fg = FloatToByte(brushColor_[1]);
    const uint8_t fb = FloatToByte(brushColor_[2]);
    const uint8_t fa = FloatToByte(brushOpacity_);
    if (std::abs(int(sr) - int(fr)) < 3 && std::abs(int(sg) - int(fg)) < 3 &&
        std::abs(int(sb) - int(fb)) < 3 && std::abs(int(sa) - int(fa)) < 3) {
        return;
    }

    UndoEntry entry;
    entry.kind = UndoEntry::Kind::Pixels;
    entry.layerIndex = activeLayer_;
    entry.minX = 0;
    entry.minY = 0;
    entry.maxX = texSize_;
    entry.maxY = texSize_;
    entry.beforePixels = layerPix;

    const bool useMask =
        maskToBody_ && maskTex_.valid() && maskTex_.width == texSize_ && maskTex_.height == texSize_;
    std::vector<uint8_t> visited(static_cast<size_t>(texSize_) * static_cast<size_t>(texSize_), 0);
    std::queue<int> q;
    q.push(sy * texSize_ + sx);
    visited[static_cast<size_t>(sy) * static_cast<size_t>(texSize_) + static_cast<size_t>(sx)] = 1;

    constexpr int kTol = 34;
    while (!q.empty()) {
        const int idx = q.front();
        q.pop();
        const int x = idx % texSize_;
        const int y = idx / texSize_;
        const size_t p = static_cast<size_t>(idx) * 4;

        if (useMask) {
            const uint8_t mw = (std::max)(maskTex_.pixels[p + 0], maskTex_.pixels[p + 1]);
            if (mw < 8) continue;
        }
        const int dr = std::abs(int(layerPix[p + 0]) - int(sr));
        const int dg = std::abs(int(layerPix[p + 1]) - int(sg));
        const int db = std::abs(int(layerPix[p + 2]) - int(sb));
        const int da = std::abs(int(layerPix[p + 3]) - int(sa));
        if (dr > kTol || dg > kTol || db > kTol || da > kTol) continue;

        layerPix[p + 0] = fr;
        layerPix[p + 1] = fg;
        layerPix[p + 2] = fb;
        layerPix[p + 3] = fa;

        const int nx[4] = {x - 1, x + 1, x, x};
        const int ny[4] = {y, y, y - 1, y + 1};
        for (int k = 0; k < 4; ++k) {
            if (nx[k] < 0 || nx[k] >= texSize_ || ny[k] < 0 || ny[k] >= texSize_) continue;
            const size_t nIdx =
                static_cast<size_t>(ny[k]) * static_cast<size_t>(texSize_) +
                static_cast<size_t>(nx[k]);
            if (!visited[nIdx]) {
                visited[nIdx] = 1;
                q.push(static_cast<int>(nIdx));
            }
        }
    }

    entry.afterPixels = layerPix;
    PushUndo(std::move(entry));
    CompositeRect(0, 0, texSize_, texSize_);
    UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
}

void DecalStudioPage::PickColorAtUv(float u, float v) {
    if (!compositeBuffer_.valid()) return;
    const int x = std::clamp(static_cast<int>(std::floor(u * static_cast<float>(texSize_))), 0,
                             texSize_ - 1);
    const int y = std::clamp(static_cast<int>(std::floor(v * static_cast<float>(texSize_))), 0,
                             texSize_ - 1);
    const size_t p =
        (static_cast<size_t>(y) * static_cast<size_t>(texSize_) + static_cast<size_t>(x)) * 4;
    brushColor_[0] = static_cast<float>(compositeBuffer_.pixels[p + 0]) / 255.0f;
    brushColor_[1] = static_cast<float>(compositeBuffer_.pixels[p + 1]) / 255.0f;
    brushColor_[2] = static_cast<float>(compositeBuffer_.pixels[p + 2]) / 255.0f;
    colorTarget_ = 2;  // Switch color wheel to Brush
    tool_ = Tool::Brush;
}

void DecalStudioPage::ImportImage() {
    std::filesystem::path chosen;
    if (!OpenFileDialogW(L"Images (*.png;*.jpg;*.jpeg;*.bmp)\0*.png;*.jpg;*.jpeg;*.bmp\0All files\0*.*\0", chosen))
        return;
    auto img = std::make_shared<backend::RgbaImage>();
    std::string error;
    if (!backend::LoadRgbaImage(chosen, *img, error)) {
        PushToast(ToastTone::Error, Tr("Couldn't open image"), error);
        return;
    }
    pendingImage_ = std::move(img);
    pendingImageName_ = Utf8FromPath(chosen.filename());
    tool_ = Tool::Sticker;
    secTool_ = true;
    PushToast(ToastTone::Success, Tr("Image ready"),
              pendingImageName_ + Tr(": click the car or the UV map to place it."));
}

void DecalStudioPage::ReplaceActiveImage(const PageContext& context) {
    if (!ActiveIsImage()) return;
    std::filesystem::path chosen;
    if (!OpenFileDialogW(L"Images (*.png;*.jpg;*.jpeg;*.bmp)\0*.png;*.jpg;*.jpeg;*.bmp\0All files\0*.*\0", chosen))
        return;
    auto img = std::make_shared<backend::RgbaImage>();
    std::string error;
    if (!backend::LoadRgbaImage(chosen, *img, error)) {
        PushToast(ToastTone::Error, Tr("Couldn't open image"), error);
        return;
    }
    const std::string file = Utf8FromPath(chosen.filename());
    std::shared_ptr<const backend::RgbaImage> shared = std::move(img);
    EditImageLayer(activeLayer_, [&](ImageSource& s) { s.image = shared; s.file = file; }, context);
}

void DecalStudioPage::StartSaveToLibrary(const PageContext& context) {
    if (actionBusy_ || !hasLoadedCar_ || !compositeBuffer_.valid()) return;
    actionBusy_ = true;
    const int bodyId = activeBodyId_;
    const std::string carName = activeCarName_;
    const std::string name = decalName_.empty() ? (carName + " Decal") : decalName_;
    int targetSkinId = 0;
    std::string targetSkinName;
    if (selectedCarOrderIdx_ >= 0 &&
        selectedCarOrderIdx_ < static_cast<int>(orderedCarIndices_.size())) {
        const int carIdx = orderedCarIndices_[static_cast<size_t>(selectedCarOrderIdx_)];
        if (carIdx >= 0 && carIdx < static_cast<int>(allCars_.size())) {
            const auto& car = allCars_[static_cast<size_t>(carIdx)];
            if (selectedSkinIdx_ > 0 && selectedSkinIdx_ - 1 < static_cast<int>(car.skins.size())) {
                targetSkinId = car.skins[static_cast<size_t>(selectedSkinIdx_ - 1)].id;
                targetSkinName = car.skins[static_cast<size_t>(selectedSkinIdx_ - 1)].name;
            }
        }
    }
    backend::RgbaImage snapshot = compositeBuffer_;

    actionTask_ = std::async(
        std::launch::async, [bodyId, carName, name, targetSkinId, targetSkinName,
                             snapshot = std::move(snapshot)]() {
            ActionResult res;
            res.isSaveLibrary = true;
            std::filesystem::path outFolder;
            std::string error;
            if (!backend::SaveDecalToLibrary(bodyId, carName, name, snapshot, outFolder, error,
                                             targetSkinId, targetSkinName)) {
                res.title = Tr("Save to Decals failed");
                res.detail = error;
                return res;
            }
            res.success = true;
            res.title = Tr("Saved to Custom Decals");
            res.detail = name + " (" + carName +
                         (targetSkinId > 0 && !targetSkinName.empty() ? (" -> " + targetSkinName) : "") +
                         ") " + Tr("added to Custom Textures -> Custom Decals.");
            return res;
        });
    (void)context;
}

void DecalStudioPage::StartExportZip(const PageContext& context) {
    if (actionBusy_ || !hasLoadedCar_ || !compositeBuffer_.valid()) return;
    std::filesystem::path outPath;
    const std::string defName = SanitizeFilename(decalName_) + ".zip";
    if (!SaveFileDialogW(L"RocketSwap Decal Pack (*.zip)\0*.zip\0", L"zip", defName, outPath)) {
        return;
    }
    actionBusy_ = true;
    const int bodyId = activeBodyId_;
    const std::string name = decalName_.empty() ? "Custom Decal" : decalName_;
    int targetSkinId = 0;
    if (selectedCarOrderIdx_ >= 0 &&
        selectedCarOrderIdx_ < static_cast<int>(orderedCarIndices_.size())) {
        const int carIdx = orderedCarIndices_[static_cast<size_t>(selectedCarOrderIdx_)];
        if (carIdx >= 0 && carIdx < static_cast<int>(allCars_.size())) {
            const auto& car = allCars_[static_cast<size_t>(carIdx)];
            if (selectedSkinIdx_ > 0 && selectedSkinIdx_ - 1 < static_cast<int>(car.skins.size())) {
                targetSkinId = car.skins[static_cast<size_t>(selectedSkinIdx_ - 1)].id;
            }
        }
    }
    backend::RgbaImage snapshot = compositeBuffer_;

    actionTask_ = std::async(
        std::launch::async, [outPath, bodyId, name, targetSkinId, snapshot = std::move(snapshot)]() {
            ActionResult res;
            res.isExportZip = true;
            std::string error;
            if (!backend::ExportDecalZip(outPath, bodyId, name, snapshot, error, targetSkinId)) {
                res.title = Tr("ZIP export failed");
                res.detail = error;
                return res;
            }
            res.success = true;
            res.title = Tr("Decal ZIP exported");
            res.detail = Utf8FromPath(outPath.filename());
            return res;
        });
    (void)context;
}

void DecalStudioPage::StartExportPng() {
    if (actionBusy_ || !hasLoadedCar_ || !compositeBuffer_.valid()) return;
    std::filesystem::path outPath;
    const std::string defName = SanitizeFilename(decalName_) + "_diffuse.png";
    if (!SaveFileDialogW(L"PNG image (*.png)\0*.png\0", L"png", defName, outPath)) {
        return;
    }
    actionBusy_ = true;
    backend::RgbaImage snapshot = compositeBuffer_;

    actionTask_ = std::async(std::launch::async, [outPath, snapshot = std::move(snapshot)]() {
        ActionResult res;
        res.isExportPng = true;
        std::string error;
        if (!backend::SaveRgbaPng(outPath, snapshot, true, error)) {
            res.title = Tr("PNG export failed");
            res.detail = error;
            return res;
        }
        res.success = true;
        res.title = Tr("Diffuse PNG exported");
        res.detail = Utf8FromPath(outPath.filename());
        return res;
    });
}

void DecalStudioPage::HandleKeyboardShortcuts() {
    if (AnyTextFieldActive() || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) return;
    const ImGuiIO& io = ImGui::GetIO();
    if (io.KeyCtrl) {
        if (ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
            if (io.KeyShift) {
                // Handled below via context? Wait until Draw passes context if needed.
            }
        }
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_V, false)) tool_ = Tool::Camera;
    else if (ImGui::IsKeyPressed(ImGuiKey_B, false)) tool_ = Tool::Brush;
    else if (ImGui::IsKeyPressed(ImGuiKey_E, false)) tool_ = Tool::Eraser;
    else if (ImGui::IsKeyPressed(ImGuiKey_G, false)) tool_ = Tool::Fill;
    else if (ImGui::IsKeyPressed(ImGuiKey_S, false)) tool_ = Tool::Sticker;
    else if (ImGui::IsKeyPressed(ImGuiKey_I, false)) tool_ = Tool::Eyedropper;
}

// ---------------------------------------------------------------------------
// Layout
//
//   Header   : title, car + stock decal pickers, undo/redo, resolution, export, save
//   Rail     : tools (icon only, tooltips with shortcuts) + current brush colour
//   Viewport : 3D / UV map / split, with view controls and a contextual hint
//   Inspector: selected tool's settings, layers, car paint, export
// ---------------------------------------------------------------------------

void DecalStudioPage::DrawHeader(ImRect& area, const PageContext& context) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    ImRect row = TakeTop(area, std::round(46.0f * scale));
    SkipTop(area, m.md);
    const float ctlH = DropdownHeight();
    auto centered = [&](ImRect slice, float h) {
        const float y = std::round(slice.GetCenter().y - h * 0.5f);
        return ImRect(slice.Min.x, y, slice.Max.x, y + h);
    };

    // ---- right side: actions, laid out right to left
    ButtonOptions saveOpts;
    saveOpts.variant = ButtonVariant::Primary;
    saveOpts.leadingIcon = icons::Icon::Check;
    saveOpts.disabled = actionBusy_ || !hasLoadedCar_;
    const char* saveLabel = actionBusy_ ? Tr("Saving...") : Tr("Save to Decals");
    const float saveW = ButtonWidth(saveLabel, saveOpts);
    if (Button("##saveLibraryBtn", centered(TakeRight(row, saveW), ButtonHeight(ButtonSize::Medium)), saveLabel,
               saveOpts)) {
        StartSaveToLibrary(context);
    }
    row.Max.x -= m.sm;

    const float iconW = IconButtonSize(ButtonSize::Medium);
    IconButtonOptions ex;
    ex.variant = ButtonVariant::Secondary;
    ex.size = ButtonSize::Medium;
    ex.disabled = actionBusy_ || !hasLoadedCar_;
    ex.tooltip = Tr("Export ZIP");
    if (IconButton("##exportZipBtn", centered(TakeRight(row, iconW), iconW), icons::Icon::Package, ex))
        StartExportZip(context);
    row.Max.x -= m.xs;
    ex.tooltip = Tr("Export PNG");
    if (IconButton("##exportPngBtn", centered(TakeRight(row, iconW), iconW), icons::Icon::Download, ex))
        StartExportPng();
    row.Max.x -= m.md;

    {
        const float resW = std::round(104.0f * scale);
        const std::vector<std::string> resItems = {"1024 px", "2048 px"};
        const int prevRes = resolutionIndex_;
        if (Dropdown("##studioRes", centered(TakeRight(row, resW), ctlH), resItems, resolutionIndex_) &&
            resolutionIndex_ != prevRes) {
            ResizeCanvas(resolutionIndex_ == 1 ? 2048 : 1024, context);
        }
    }
    row.Max.x -= m.md;

    IconButtonOptions ur;
    ur.variant = ButtonVariant::Ghost;
    ur.size = ButtonSize::Medium;
    ur.disabled = redoStack_.empty();
    ur.tooltip = Tr("Redo (Ctrl+Y)");
    if (IconButton("##studioRedo", centered(TakeRight(row, iconW), iconW), icons::Icon::Redo, ur)) Redo(context);
    row.Max.x -= m.xxs;
    ur.disabled = undoStack_.empty();
    ur.tooltip = Tr("Undo (Ctrl+Z)");
    if (IconButton("##studioUndo", centered(TakeRight(row, iconW), iconW), icons::Icon::Undo, ur)) Undo(context);
    row.Max.x -= m.lg;

    // ---- left side: title, then the vehicle pickers
    const char* title = Tr("Decal Studio");
    const float titleW = draw::TextSize(type::Role::PageTitle, title).x;
    const float reloadW = ctlH;
    const float minPickers = std::round(150.0f * scale) * 2.0f + reloadW + m.sm * 2.0f;
    const bool showTitle = row.GetWidth() - titleW - m.xl >= minPickers;
    if (showTitle) {
        draw::TextIn(dl, type::Role::PageTitle, row, c.textPrimary, title, draw::Align::Left);
        row.Min.x += titleW + m.xl;
    }

    if (carDropdownLabels_.empty()) {
        draw::TextIn(dl, type::Role::Caption, row, c.error,
                     catalogError_.empty() ? Tr("No car catalog found.") : catalogError_.c_str(), draw::Align::Left);
        return;
    }
    const float pickW = std::clamp((row.GetWidth() - reloadW - m.sm * 2.0f) * 0.5f, std::round(120.0f * scale),
                                   std::round(250.0f * scale));
    DropdownOptions carOpts;
    carOpts.searchable = true;
    carOpts.leadingIcon = icons::Icon::Cube;
    carOpts.disabled = loadingCar_;
    carOpts.maxMenuHeight = std::round(380.0f * scale);
    const int prevCar = selectedCarOrderIdx_;
    if (Dropdown("##studioCarDrop", centered(TakeLeft(row, pickW), ctlH), carDropdownLabels_, selectedCarOrderIdx_,
                 carOpts) &&
        selectedCarOrderIdx_ != prevCar) {
        selectedSkinIdx_ = 0;
        RebuildCarDropdownLists();
        StartLoadCar(context);
    }
    row.Min.x += m.sm;
    DropdownOptions skinOpts;
    skinOpts.searchable = true;
    skinOpts.leadingIcon = icons::Icon::Sticker;
    skinOpts.disabled = loadingCar_;
    skinOpts.maxMenuHeight = std::round(320.0f * scale);
    const int prevSkin = selectedSkinIdx_;
    if (Dropdown("##studioSkinDrop", centered(TakeLeft(row, pickW), ctlH), skinDropdownLabels_, selectedSkinIdx_,
                 skinOpts) &&
        selectedSkinIdx_ != prevSkin) {
        StartLoadCar(context);
    }
    row.Min.x += m.sm;
    IconButtonOptions rl;
    rl.variant = ButtonVariant::Secondary;
    rl.size = ButtonSize::Medium;
    rl.disabled = loadingCar_;
    rl.tooltip = Tr("Reload car");
    if (IconButton("##studioLoadCar", centered(TakeLeft(row, reloadW), reloadW), icons::Icon::Refresh, rl))
        StartLoadCar(context);
    row.Min.x += m.md;

    // Status next to the pickers: loading, or the reason a decal fell back.
    if (loadingCar_ || !loadWarning_.empty()) {
        const icons::Icon ic = loadingCar_ ? icons::Icon::Clock : icons::Icon::Warning;
        const ImU32 col = loadingCar_ ? c.textTertiary : c.warning;
        const std::string msg = loadingCar_ ? (std::string(Tr("Preparing ")) + loadingCarName_ + "...") : loadWarning_;
        const float iconS = std::round(14.0f * scale);
        if (row.GetWidth() > iconS + m.sm + 40.0f * scale) {
            icons::DrawCentered(dl, ic, ImVec2(row.Min.x + iconS * 0.5f, row.GetCenter().y), iconS, col);
            const std::string t = draw::Truncate(type::Role::Caption, msg.c_str(), row.GetWidth() - iconS - m.sm);
            draw::TextIn(dl, type::Role::Caption, ImRect(row.Min.x + iconS + m.sm, row.Min.y, row.Max.x, row.Max.y),
                         c.textSecondary, t.c_str(), draw::Align::Left);
            const Interaction tip = Hoverable("##studioStatusTip", row);
            Tooltip(tip, msg.c_str());
        }
    }
}

void DecalStudioPage::DrawToolRail(const ImRect& bounds, const PageContext&) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    Surface(bounds, SurfaceLevel::Raised);

    struct RailItem {
        Tool id;
        icons::Icon icon;
        const char* tip;
        const char* key;
    };
    const RailItem items[] = {
        {Tool::Camera, icons::Icon::Orbit, "Orbit - drag to rotate the car", "V"},
        {Tool::Brush, icons::Icon::Sticker, "Brush", "B"},
        {Tool::Eraser, icons::Icon::Eraser, "Eraser", "E"},
        {Tool::Fill, icons::Icon::PaintBucket, "Fill", "G"},
        {Tool::Sticker, icons::Icon::Image, "Image - import and place pictures", "S"},
        {Tool::Eyedropper, icons::Icon::Eyedropper, "Pick colour", "I"},
    };
    const float pad = m.sm;
    const float btn = bounds.GetWidth() - pad * 2.0f;
    float y = bounds.Min.y + pad;
    int idx = 0;
    for (const auto& item : items) {
        const ImRect box(bounds.Min.x + pad, y, bounds.Max.x - pad, y + btn);
        const std::string id = "##rail" + std::to_string(idx++);
        if (StudioRailTool(id.c_str(), box, item.icon, Tr(item.tip), item.key, tool_ == item.id)) {
            tool_ = item.id;
            secTool_ = true;
            if (item.id == Tool::Sticker && !pendingImage_ && !ActiveIsImage() &&
                std::none_of(layers_.begin(), layers_.end(), [](const PaintLayer& l) { return l.isImage; })) {
                ImportImage();
            }
        }
        y += btn + m.xs;
        if (item.id == Tool::Camera) {
            y += m.xs;
            draw::HDivider(dl, bounds.Min.x + pad * 1.5f, bounds.Max.x - pad * 1.5f, y, c.borderSubtle);
            y += m.sm;
        }
    }

    // Current brush colour; click to jump to the brush.
    y += m.sm;
    draw::HDivider(dl, bounds.Min.x + pad * 1.5f, bounds.Max.x - pad * 1.5f, y, c.borderSubtle);
    y += m.md;
    const float sw = std::round(26.0f * scale);
    const ImVec2 sc(bounds.GetCenter().x, y + sw * 0.5f);
    const ImRect swBox(sc.x - sw * 0.5f, sc.y - sw * 0.5f, sc.x + sw * 0.5f, sc.y + sw * 0.5f);
    const Interaction it = Interactive("##railColor", swBox);
    if (it.hovered) SetCursor(Cursor::Hand);
    dl->AddCircleFilled(sc, sw * 0.5f,
                        IM_COL32(FloatToByte(brushColor_[0]), FloatToByte(brushColor_[1]), FloatToByte(brushColor_[2]), 255),
                        28);
    dl->AddCircle(sc, sw * 0.5f + 2.0f * scale, it.hover > 0.01f ? c.accent : c.border, 28, 1.5f);
    Tooltip(it, Tr("Brush colour"));
    if (it.pressed) {
        if (tool_ != Tool::Fill) tool_ = Tool::Brush;
        secTool_ = true;
    }
}

void DecalStudioPage::DrawViewportPanel(const ImRect& bounds, const PageContext& context) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    Surface(bounds, SurfaceLevel::Inset);

    // ---- top toolbar
    ImRect inner = Inset(bounds, m.sm);
    ImRect top = TakeTop(inner, ButtonHeight(ButtonSize::Small));
    SkipTop(inner, m.sm);

    SegmentedOptions so;
    so.compact = true;
    so.icons = {icons::Icon::Cube, icons::Icon::Grid, icons::Icon::Window};
    const std::vector<std::string> modes = {Tr("3D"), Tr("UV map"), Tr("Split")};
    const float segW = SegmentedWidth(modes, so);
    {
        const float h = SegmentedHeight(so);
        ImRect seg = TakeLeft(top, segW);
        seg = ImRect(seg.Min.x, top.GetCenter().y - h * 0.5f, seg.Max.x, top.GetCenter().y + h * 0.5f);
        SegmentedControl("##studioViewMode", seg, modes, viewMode_, so);
    }

    auto rightChip = [&](const char* id, const char* label, bool on) {
        ButtonOptions o;
        o.variant = ButtonVariant::Secondary;
        o.size = ButtonSize::Small;
        o.selected = on;
        const float w = ButtonWidth(label, o);
        const bool hit = Button(id, TakeRight(top, w), label, o);
        top.Max.x -= m.xs;
        return hit;
    };
    const bool show3D = viewMode_ != 1;
    const bool showUv = viewMode_ != 0;
    if (show3D) {
        IconButtonOptions ro;
        ro.variant = ButtonVariant::Secondary;
        ro.size = ButtonSize::Small;
        ro.tooltip = Tr("Reset camera");
        if (IconButton("##vpReset", TakeRight(top, IconButtonSize(ButtonSize::Small)), icons::Icon::Refresh, ro)) {
            yaw_ = 0.65f;
            pitch_ = 0.28f;
            distance_ = 3.15f;
        }
        top.Max.x -= m.xs;
        if (rightChip("##vpSpin", Tr("Spin"), autoRotate_)) autoRotate_ = !autoRotate_;
        if (rightChip("##vpGrid", Tr("Floor"), showGrid_)) showGrid_ = !showGrid_;
        if (rightChip("##vpWheels", Tr("Wheels"), showWheels_)) showWheels_ = !showWheels_;
    }
    if (showUv) {
        if (show3D) {
            top.Max.x -= m.sm;
            draw::VDivider(dl, top.Max.x, top.Min.y + 4.0f * scale, top.Max.y - 4.0f * scale, c.borderSubtle);
            top.Max.x -= m.sm;
        }
        if (rightChip("##uvFit", Tr("Fit"), false)) {
            uvZoom_ = 1.0f;
            uvPanX_ = uvPanY_ = 0.0f;
        }
        if (rightChip("##uvWireBtn", Tr("Wireframe"), showUvWireframe_)) showUvWireframe_ = !showUvWireframe_;
        ButtonOptions go;
        go.variant = ButtonVariant::Secondary;
        go.size = ButtonSize::Small;
        go.disabled = !hasLoadedCar_;
        const float gw = ButtonWidth(Tr("Guide layer"), go);
        if (Button("##uvGuideBtn", TakeRight(top, gw), Tr("Guide layer"), go)) StampUvGuideLayer(context);
    }

    // ---- content
    if (!viewport_.HasCar()) {
        Draw3DView(inner, context);  // shows the empty / loading state
        return;
    }
    if (viewMode_ == 0) {
        Draw3DView(inner, context);
    } else if (viewMode_ == 1) {
        DrawUvView(inner, context);
    } else {
        const float half = std::floor((inner.GetWidth() - m.sm) * 0.5f);
        Draw3DView(ImRect(inner.Min.x, inner.Min.y, inner.Min.x + half, inner.Max.y), context);
        DrawUvView(ImRect(inner.Max.x - half, inner.Min.y, inner.Max.x, inner.Max.y), context);
    }

    // ---- contextual hint, bottom-left
    std::string hint;
    if (pendingImage_) {
        hint = std::string(Tr("Click where you want ")) + pendingImageName_ + Tr("  \xC2\xB7  Esc cancels");
    } else if (tool_ == Tool::Sticker && ActiveIsImage()) {
        hint = Tr("Drag to move  \xC2\xB7  Ctrl+scroll size  \xC2\xB7  Shift+scroll rotate  \xC2\xB7  Arrows nudge");
    } else if (tool_ == Tool::Sticker) {
        hint = Tr("Click an image to select it, or import one in the panel on the right");
    } else if (viewMode_ == 1) {
        hint = Tr("Scroll to zoom  \xC2\xB7  Right-drag to pan");
    } else if (tool_ == Tool::Camera) {
        hint = Tr("Drag to orbit  \xC2\xB7  Scroll to zoom");
    } else {
        hint = Tr("Right-drag or Alt+drag to orbit  \xC2\xB7  Scroll to zoom");
    }
    StudioHintPill(dl, ImVec2(inner.Min.x + m.md, inner.Max.y - m.md), inner.GetWidth() - m.md * 2.0f, hint.c_str());
}

void DecalStudioPage::Draw3DView(const ImRect& bounds, const PageContext& context) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImRect vpRect = bounds;

    if (!viewport_.HasCar()) {
        draw::Rect(dl, vpRect, c.canvasDeep, m.radiusMd);
        EmptyStateOptions empty;
        empty.icon = icons::Icon::Cube;
        if (loadingCar_) {
            empty.title = Tr("Preparing the car...");
            empty.description = loadingCarName_.c_str();
        } else if (umodelExe_.empty()) {
            empty.title = Tr("UE Viewer needed");
            empty.description =
                Tr("Download UE Viewer (umodel_64.exe) once to extract your installed Rocket League car meshes locally.");
            empty.actionLabel = downloadingUModel_ ? Tr("Downloading...") : Tr("Download UE Viewer");
        } else if (!lastLoadError_.empty()) {
            empty.title = Tr("Couldn't load this car");
            empty.description = lastLoadError_.c_str();
            empty.actionLabel = Tr("Try again");
        } else {
            empty.title = Tr("Pick a car to start");
            empty.description = Tr("Choose a car at the top of the page.");
            empty.actionLabel = orderedCarIndices_.empty() ? nullptr : Tr("Load selected car");
        }
        if (EmptyState("##studioEmptyVp", vpRect, empty)) {
            if (umodelExe_.empty()) StartDownloadUModel(context);
            else StartLoadCar(context);
        }
        return;
    }

    const int vpW = (std::max)(64, static_cast<int>(std::round(vpRect.GetWidth())));
    const int vpH = (std::max)(64, static_cast<int>(std::round(vpRect.GetHeight())));
    if (autoRotate_ && !orbiting_ && !painting3D_) yaw_ += ImGui::GetIO().DeltaTime * 0.45f;
    if (context.renderer != nullptr && context.renderer->valid()) {
        viewport_.Render(context.renderer->device(), context.renderer->context(), vpW, vpH, c.canvasDeep,
                         c.borderSubtle, c.accent, yaw_, pitch_, distance_, showWheels_, showGrid_, roughness_,
                         metalness_);
    }
    const ImTextureID vpTex = viewport_.ViewportTextureId();
    if (vpTex != 0 && vpTex != ImTextureID_Invalid) {
        dl->AddImageRounded(vpTex, vpRect.Min, vpRect.Max, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, m.radiusMd);
    }

    const ImGuiIO& io = ImGui::GetIO();
    const Interaction vpInter = Interactive("##studio3dCanvas", vpRect);
    const bool vpHovered = vpInter.hovered && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
    const bool imageEditing = tool_ == Tool::Sticker && ActiveIsImage() && !pendingImage_;

    if (vpHovered && std::abs(io.MouseWheel) > 0.01f) {
        if (imageEditing && io.KeyCtrl) {
            EditImageLayer(activeLayer_, [&](ImageSource& s) { s.scale *= (1.0f + io.MouseWheel * 0.08f); }, context);
        } else if (imageEditing && io.KeyShift) {
            EditImageLayer(activeLayer_, [&](ImageSource& s) { s.angleDeg += io.MouseWheel * 5.0f; }, context);
        } else {
            distance_ = std::clamp(distance_ * (1.0f - io.MouseWheel * 0.1f), 1.2f, 7.5f);
        }
    }

    if (vpHovered && !orbiting_ && !painting3D_ && !imageDragging_) {
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            orbiting_ = true;
            orbitButton_ = ImGuiMouseButton_Right;
        } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) {
            orbiting_ = true;
            orbitButton_ = ImGuiMouseButton_Middle;
        } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
                   (tool_ == Tool::Camera || io.KeyAlt || ImGui::IsKeyDown(ImGuiKey_Space))) {
            orbiting_ = true;
            orbitButton_ = ImGuiMouseButton_Left;
        }
    }
    if (orbiting_) {
        if (orbitButton_ < 0 || !ImGui::IsMouseDown(orbitButton_)) {
            orbiting_ = false;
            orbitButton_ = -1;
        } else {
            yaw_ -= io.MouseDelta.x * 0.0085f;
            pitch_ = std::clamp(pitch_ + io.MouseDelta.y * 0.0075f, -0.35f, 1.35f);
            SetCursor(Cursor::Hand);
        }
    }

    if ((vpHovered || painting3D_ || imageDragging_) && !orbiting_) {
        const float normX = std::clamp((io.MousePos.x - vpRect.Min.x) / static_cast<float>(vpW), 0.0f, 1.0f);
        const float normY = std::clamp((io.MousePos.y - vpRect.Min.y) / static_cast<float>(vpH), 0.0f, 1.0f);
        backend::RayHit hit;
        if (viewport_.RaycastCar(normX, normY, vpW, vpH, yaw_, pitch_, distance_, hit)) {
            hoveredUvValid_ = true;
            hoveredU_ = hit.u;
            hoveredV_ = hit.v;
            if (vpHovered && (tool_ == Tool::Brush || tool_ == Tool::Eraser)) {
                const float r = std::clamp(brushSizePx_ * 0.22f * scale, 4.0f, 36.0f);
                const ImU32 rc = tool_ == Tool::Eraser
                                     ? theme::WithAlpha(c.error, 0.9f)
                                     : IM_COL32(FloatToByte(brushColor_[0]), FloatToByte(brushColor_[1]),
                                                FloatToByte(brushColor_[2]), 220);
                dl->AddCircle(io.MousePos, r, rc, 28, 1.6f);
            } else if (vpHovered && tool_ == Tool::Sticker) {
                SetCursor(Cursor::Hand);
            }
            if (vpHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && tool_ != Tool::Camera)
                ToolPress(hit.u, hit.v, false, context);
            if (imageDragging_ && ImGui::IsMouseDown(ImGuiMouseButton_Left)) ImageDrag(hit.u, hit.v, context);
            if (painting3D_ && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                int dMinX = texSize_, dMinY = texSize_, dMaxX = 0, dMaxY = 0;
                StampBrushAtUv(hit.u, hit.v, dMinX, dMinY, dMaxX, dMaxY);
                if (dMinX < dMaxX && dMinY < dMaxY) {
                    CompositeRect(dMinX, dMinY, dMaxX, dMaxY);
                    UploadDirtyComposite(context, dMinX, dMinY, dMaxX, dMaxY);
                }
            }
        } else if (!painting3D_) {
            hoveredUvValid_ = false;
        }
    }
    if (painting3D_ && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) CommitStroke();
}

void DecalStudioPage::DrawUvView(const ImRect& bounds, const PageContext& context) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImGuiIO& io = ImGui::GetIO();

    draw::Rect(dl, bounds, c.canvasDeep, m.radiusMd);
    const float base = (std::max)(64.0f, (std::min)(bounds.GetWidth(), bounds.GetHeight()) - m.lg * 2.0f);
    const float size = base * uvZoom_;
    const ImVec2 ctr(bounds.GetCenter().x + uvPanX_ * base, bounds.GetCenter().y + uvPanY_ * base);
    const ImRect map(ctr.x - size * 0.5f, ctr.y - size * 0.5f, ctr.x + size * 0.5f, ctr.y + size * 0.5f);
    auto toUv = [&](const ImVec2& p) {
        return ImVec2((p.x - map.Min.x) / (std::max)(1.0f, map.GetWidth()),
                      (p.y - map.Min.y) / (std::max)(1.0f, map.GetHeight()));
    };
    auto toScreen = [&](float u, float v) { return ImVec2(map.Min.x + u * map.GetWidth(), map.Min.y + v * map.GetHeight()); };

    dl->PushClipRect(bounds.Min, bounds.Max, true);
    // Checkerboard-free dark plate behind the map so its edge is visible.
    dl->AddRectFilled(map.Min, map.Max, IM_COL32(24, 26, 32, 255));
    const ImTextureID paintId = viewport_.PaintTextureId();
    if (paintId != 0 && paintId != ImTextureID_Invalid) dl->AddImage(paintId, map.Min, map.Max);
    dl->AddRect(map.Min, map.Max, c.borderSubtle);

    if (showUvWireframe_ && viewport_.HasCar()) {
        const ImU32 wireCol = theme::WithAlpha(c.accent, 0.30f);
        const auto& model = viewport_.CarModel();
        for (int pIdx : viewport_.PaintPrimitiveIndices()) {
            if (pIdx < 0 || pIdx >= static_cast<int>(model.primitives.size())) continue;
            const auto& prim = model.primitives[static_cast<size_t>(pIdx)];
            const size_t triStep = prim.indices.size() > 24000 && uvZoom_ < 2.0f ? 6 : 3;
            for (size_t i = 0; i + 2 < prim.indices.size(); i += triStep) {
                const auto& v0 = prim.vertices[prim.indices[i + 0]];
                const auto& v1 = prim.vertices[prim.indices[i + 1]];
                const auto& v2 = prim.vertices[prim.indices[i + 2]];
                DrawUvTriangleLine(dl, map, v0.u, v0.v, v1.u, v1.v, wireCol);
                DrawUvTriangleLine(dl, map, v1.u, v1.v, v2.u, v2.v, wireCol);
                DrawUvTriangleLine(dl, map, v2.u, v2.v, v0.u, v0.v, wireCol);
            }
        }
    }

    // Image layer frames: all images faintly, the selected one with handles.
    for (int i = 0; i < static_cast<int>(layers_.size()); ++i) {
        const auto& layer = layers_[static_cast<size_t>(i)];
        if (!layer.isImage || !layer.visible || !layer.image.image) continue;
        const bool sel = i == activeLayer_;
        if (!sel && tool_ != Tool::Sticker) continue;
        const auto& s = layer.image;
        const float longer = static_cast<float>((std::max)(s.image->width, s.image->height));
        const float hx = 0.5f * s.scale * static_cast<float>(s.image->width) / longer * map.GetWidth();
        const float hy = 0.5f * s.scale * static_cast<float>(s.image->height) / longer * map.GetHeight();
        const float rad = s.angleDeg * (kPi / 180.0f);
        const float ca = std::cos(rad), sa = std::sin(rad);
        const ImVec2 cp = toScreen(s.u, s.v);
        auto corner = [&](float x, float y) { return ImVec2(cp.x + x * ca - y * sa, cp.y + x * sa + y * ca); };
        const ImVec2 q[4] = {corner(-hx, -hy), corner(hx, -hy), corner(hx, hy), corner(-hx, hy)};
        const ImU32 col = sel ? c.accent : theme::WithAlpha(c.textPrimary, 0.35f);
        dl->AddQuad(q[0], q[1], q[2], q[3], col, sel ? 1.75f : 1.0f);
        if (sel) {
            const float hs = std::round(3.5f * scale);
            for (const auto& p : q) {
                dl->AddRectFilled(ImVec2(p.x - hs, p.y - hs), ImVec2(p.x + hs, p.y + hs), c.surfaceRaised);
                dl->AddRect(ImVec2(p.x - hs, p.y - hs), ImVec2(p.x + hs, p.y + hs), c.accent);
            }
            dl->AddCircleFilled(cp, std::round(3.0f * scale), c.accent, 12);
        }
    }

    // Ghost of an imported image under the cursor.
    const bool overView = bounds.Contains(io.MousePos) && ImGui::IsWindowHovered() &&
                          !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
    if (pendingImage_ && overView) {
        const float longer = static_cast<float>((std::max)(pendingImage_->width, pendingImage_->height));
        const float hx = 0.5f * 0.25f * static_cast<float>(pendingImage_->width) / longer * map.GetWidth();
        const float hy = 0.5f * 0.25f * static_cast<float>(pendingImage_->height) / longer * map.GetHeight();
        dl->AddRect(ImVec2(io.MousePos.x - hx, io.MousePos.y - hy), ImVec2(io.MousePos.x + hx, io.MousePos.y + hy),
                    theme::WithAlpha(c.accent, 0.8f), 0.0f, 1.5f);
    }

    if (hoveredUvValid_ && !overView) {
        dl->AddCircle(toScreen(hoveredU_, hoveredV_), std::round(4.5f * scale), c.accent, 16, 1.6f);
    }
    dl->PopClipRect();

    // Zoom readout
    {
        char zb[24];
        std::snprintf(zb, sizeof(zb), "%d%%", static_cast<int>(std::round(uvZoom_ * 100.0f)));
        const ImVec2 ts = draw::TextSize(type::Role::Caption, zb);
        const ImRect zr(bounds.Max.x - m.md - ts.x - m.md * 2.0f, bounds.Min.y + m.md, bounds.Max.x - m.md,
                        bounds.Min.y + m.md + ts.y + m.xs * 2.0f);
        dl->AddRectFilled(zr.Min, zr.Max, IM_COL32(8, 10, 14, 190), zr.GetHeight() * 0.5f);
        draw::TextIn(dl, type::Role::Caption, zr, c.textSecondary, zb, draw::Align::Center);
    }

    // ---- interaction
    const Interaction it = Interactive("##studioUvView", bounds);
    const bool hovered = it.hovered && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
    const bool imageEditing = tool_ == Tool::Sticker && ActiveIsImage() && !pendingImage_;
    const ImVec2 cursorUv = toUv(io.MousePos);
    const bool onMap = cursorUv.x >= 0.0f && cursorUv.x <= 1.0f && cursorUv.y >= 0.0f && cursorUv.y <= 1.0f;

    if (hovered && std::abs(io.MouseWheel) > 0.01f) {
        if (imageEditing && io.KeyCtrl) {
            EditImageLayer(activeLayer_, [&](ImageSource& s) { s.scale *= (1.0f + io.MouseWheel * 0.08f); }, context);
        } else if (imageEditing && io.KeyShift) {
            EditImageLayer(activeLayer_, [&](ImageSource& s) { s.angleDeg += io.MouseWheel * 5.0f; }, context);
        } else {
            // Zoom about the cursor.
            const float newZoom = std::clamp(uvZoom_ * (1.0f + io.MouseWheel * 0.15f), 1.0f, 12.0f);
            const float newSize = base * newZoom;
            const ImVec2 keep = cursorUv;
            const float newMinX = io.MousePos.x - keep.x * newSize;
            const float newMinY = io.MousePos.y - keep.y * newSize;
            uvPanX_ = (newMinX + newSize * 0.5f - bounds.GetCenter().x) / base;
            uvPanY_ = (newMinY + newSize * 0.5f - bounds.GetCenter().y) / base;
            uvZoom_ = newZoom;
            if (uvZoom_ <= 1.0001f) uvPanX_ = uvPanY_ = 0.0f;
        }
    }
    if (hovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle) ||
                    (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && (io.KeyAlt || ImGui::IsKeyDown(ImGuiKey_Space))))) {
        uvPanning_ = true;
    }
    if (uvPanning_) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Right) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle) &&
            !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            uvPanning_ = false;
        } else {
            uvPanX_ += io.MouseDelta.x / base;
            uvPanY_ += io.MouseDelta.y / base;
            const float lim = 0.5f * uvZoom_;
            uvPanX_ = std::clamp(uvPanX_, -lim, lim);
            uvPanY_ = std::clamp(uvPanY_, -lim, lim);
            SetCursor(Cursor::Hand);
        }
        return;
    }

    if (hovered && onMap) {
        hoveredUvValid_ = true;
        hoveredU_ = cursorUv.x;
        hoveredV_ = cursorUv.y;
        if (tool_ == Tool::Sticker) SetCursor(Cursor::Hand);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && hasLoadedCar_ && tool_ != Tool::Camera)
            ToolPress(cursorUv.x, cursorUv.y, true, context);
    }
    const float cu = std::clamp(cursorUv.x, 0.0f, 1.0f);
    const float cv = std::clamp(cursorUv.y, 0.0f, 1.0f);
    if (imageDragging_ && it.held) ImageDrag(cu, cv, context);
    if (painting2D_) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            CommitStroke();
        } else {
            hoveredUvValid_ = true;
            hoveredU_ = cu;
            hoveredV_ = cv;
            int dMinX = texSize_, dMinY = texSize_, dMaxX = 0, dMaxY = 0;
            StampBrushAtUv(cu, cv, dMinX, dMinY, dMaxX, dMaxY);
            if (dMinX < dMaxX && dMinY < dMaxY) {
                CompositeRect(dMinX, dMinY, dMaxX, dMaxY);
                UploadDirtyComposite(context, dMinX, dMinY, dMaxX, dMaxY);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Inspector
// ---------------------------------------------------------------------------

void DecalStudioPage::DrawInspector(const ImRect& bounds, const PageContext& context) {
    const theme::Metrics& m = theme::M();
    Surface(bounds, SurfaceLevel::Raised);
    ImRect inner = Inset(bounds, m.md);
    ImGui::SetCursorScreenPos(inner.Min);
    if (!BeginScrollArea("##studioInspector", inner.GetSize())) {
        EndScrollArea();
        return;
    }
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float colW = (std::max)(80.0f, inner.GetWidth() - m.md);
    ImRect area(origin.x, origin.y, origin.x + colW, origin.y + 1.0e5f);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    DrawToolSection(area, colW, context);
    StudioSectionEnd(dl, area, colW);
    DrawLayersSection(area, colW, context);
    StudioSectionEnd(dl, area, colW);
    DrawPaintSection(area, colW, context);
    StudioSectionEnd(dl, area, colW);
    DrawExportSection(area, colW, context);

    ReserveTo(area.Min.y + m.lg);
    EndScrollArea();
}

void DecalStudioPage::DrawToolSection(ImRect& area, float colW, const PageContext& context) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    if (tool_ == Tool::Sticker) {
        DrawImageSection(area, colW, context);
        return;
    }

    icons::Icon icon = icons::Icon::Sticker;
    const char* title = Tr("Brush");
    switch (tool_) {
        case Tool::Camera: icon = icons::Icon::Orbit; title = Tr("Orbit"); break;
        case Tool::Eraser: icon = icons::Icon::Eraser; title = Tr("Eraser"); break;
        case Tool::Fill: icon = icons::Icon::PaintBucket; title = Tr("Fill"); break;
        case Tool::Eyedropper: icon = icons::Icon::Eyedropper; title = Tr("Pick colour"); break;
        default: break;
    }
    StudioSectionHeader("##secTool", area, icon, title, secTool_);
    if (!secTool_) return;

    auto paragraph = [&](const char* text) {
        const float h = draw::TextWrappedHeight(type::Role::Secondary, colW, text);
        draw::TextWrapped(dl, type::Role::Secondary, area.Min, colW, c.textSecondary, text);
        SkipTop(area, h + m.md);
    };

    if (tool_ == Tool::Camera) {
        paragraph(Tr("Drag on the car to rotate it and scroll to zoom. In any tool you can also orbit with "
                     "right-drag or Alt+drag."));
        ButtonOptions o;
        o.variant = ButtonVariant::Secondary;
        o.size = ButtonSize::Small;
        o.leadingIcon = icons::Icon::Refresh;
        if (Button("##secResetCam", TakeTop(area, ButtonHeight(ButtonSize::Small)), Tr("Reset camera"), o)) {
            yaw_ = 0.65f;
            pitch_ = 0.28f;
            distance_ = 3.15f;
        }
        return;
    }
    if (tool_ == Tool::Eyedropper) {
        paragraph(Tr("Click anywhere on the car or the UV map to copy that colour into the brush."));
        const ImRect chip = TakeTop(area, std::round(36.0f * scale));
        StudioColorChip("##pickChip", chip, brushColor_, Tr("Brush colour"), false);
        return;
    }

    if (tool_ == Tool::Brush || tool_ == Tool::Fill) {
        StudioFieldLabel(dl, area, Tr("Colour"));
        ColorWheel("##studioBrushWheel", TakeTop(area, std::round(150.0f * scale)), brushColor_);
        SkipTop(area, m.sm);
        ColorSwatches("##studioBrushSwatches", TakeTop(area, std::round(24.0f * scale)), brushColor_, kStudioSwatches,
                      static_cast<int>(std::size(kStudioSwatches)));
        SkipTop(area, m.md);
    }
    if (tool_ == Tool::Brush || tool_ == Tool::Eraser) {
        StudioSlider(dl, area, Tr("Size"), "##brushSize", brushSizePx_, SliderOptions{2.0f, 160.0f, 1.0f, "%.0f px", 1.0f});
        StudioSlider(dl, area, Tr("Hardness"), "##brushHardness", brushHardness_,
                     SliderOptions{0.0f, 1.0f, 0.01f, "%.0f%%", 100.0f});
    }
    StudioSlider(dl, area, tool_ == Tool::Eraser ? Tr("Strength") : Tr("Opacity"), "##brushOpacity", brushOpacity_,
                 SliderOptions{0.05f, 1.0f, 0.01f, "%.0f%%", 100.0f});
}

void DecalStudioPage::DrawImageSection(ImRect& area, float colW, const PageContext& context) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    StudioSectionHeader("##secTool", area, icons::Icon::Image, Tr("Image"), secTool_);
    if (!secTool_) return;
    const float bh = ButtonHeight(ButtonSize::Small);
    const float half = std::floor((colW - m.xs) * 0.5f);

    if (pendingImage_) {
        // Waiting for a click on the car / map.
        const float iconS = std::round(16.0f * scale);
        const std::string msg = std::string(Tr("Click the car or the UV map to place ")) + pendingImageName_ + ".";
        const float h = draw::TextWrappedHeight(type::Role::Secondary, colW - iconS - m.md * 3.0f, msg.c_str());
        const ImRect card = TakeTop(area, h + m.md * 2.0f);
        draw::Panel(dl, card, theme::WithAlpha(c.accent, 0.10f), theme::WithAlpha(c.accent, 0.5f), m.radiusMd);
        icons::Draw(dl, icons::Icon::Info, ImVec2(card.Min.x + m.md, card.Min.y + m.md), iconS, c.accent);
        draw::TextWrapped(dl, type::Role::Secondary, ImVec2(card.Min.x + m.md * 2.0f + iconS, card.Min.y + m.md),
                          colW - iconS - m.md * 3.0f, c.textPrimary, msg.c_str());
        SkipTop(area, m.sm);
        ButtonOptions o;
        o.variant = ButtonVariant::Secondary;
        o.size = ButtonSize::Small;
        if (Button("##cancelPending", TakeTop(area, bh), Tr("Cancel"), o)) {
            pendingImage_.reset();
            pendingImageName_.clear();
        }
        SkipTop(area, m.md);
    }

    {
        ImRect row = TakeTop(area, bh);
        ButtonOptions imp;
        imp.variant = ActiveIsImage() ? ButtonVariant::Secondary : ButtonVariant::Primary;
        imp.size = ButtonSize::Small;
        imp.leadingIcon = icons::Icon::Plus;
        imp.disabled = !hasLoadedCar_;
        const bool two = ActiveIsImage();
        if (Button("##importImage", two ? ImRect(row.Min.x, row.Min.y, row.Min.x + half, row.Max.y) : row,
                   Tr("Import image"), imp)) {
            ImportImage();
        }
        if (two) {
            ButtonOptions rep;
            rep.variant = ButtonVariant::Secondary;
            rep.size = ButtonSize::Small;
            rep.leadingIcon = icons::Icon::Swap;
            if (Button("##replaceImage", ImRect(row.Max.x - half, row.Min.y, row.Max.x, row.Max.y), Tr("Replace"), rep))
                ReplaceActiveImage(context);
        }
        SkipTop(area, m.md);
    }

    if (!ActiveIsImage()) {
        const char* text =
            Tr("Imported pictures become their own layer. You can move, resize, rotate, flip, tint and blend them at "
               "any time. Click a picture on the car to select it.");
        const float h = draw::TextWrappedHeight(type::Role::Secondary, colW, text);
        draw::TextWrapped(dl, type::Role::Secondary, area.Min, colW, c.textSecondary, text);
        SkipTop(area, h + m.sm);
        return;
    }

    const int idx = activeLayer_;
    auto& layer = layers_[static_cast<size_t>(idx)];
    ImageSource s = layer.image;  // edited copy; applied through EditImageLayer
    const std::string fileLine = layer.image.file.empty()
                                     ? std::string()
                                     : (layer.image.file + "  \xC2\xB7  " + std::to_string(layer.image.image->width) +
                                        "\xC3\x97" + std::to_string(layer.image.image->height));
    if (!fileLine.empty()) {
        const std::string t = draw::Truncate(type::Role::Caption, fileLine.c_str(), colW);
        draw::Text(dl, type::Role::Caption, area.Min, c.textTertiary, t.c_str());
        SkipTop(area, type::LineHeight(type::Role::Caption) + m.md);
    }

    auto apply = [&](const std::function<void(ImageSource&)>& fn) { EditImageLayer(idx, fn, context); };

    // Transform
    draw::Text(dl, type::Role::Label, area.Min, c.textSecondary, Tr("Transform"));
    SkipTop(area, type::LineHeight(type::Role::Label) + m.sm);
    float sizePct = s.scale;
    if (StudioSlider(dl, area, Tr("Size"), "##imgScale", sizePct, SliderOptions{0.01f, 1.0f, 0.005f, "%.0f%%", 100.0f}))
        apply([&](ImageSource& x) { x.scale = sizePct; });
    float ang = s.angleDeg;
    if (StudioSlider(dl, area, Tr("Rotation"), "##imgAngle", ang,
                     SliderOptions{-180.0f, 180.0f, 1.0f, "%.0f\xC2\xB0", 1.0f}))
        apply([&](ImageSource& x) { x.angleDeg = ang; });
    float px = s.u;
    if (StudioSlider(dl, area, Tr("Horizontal position"), "##imgU", px, SliderOptions{0.0f, 1.0f, 0.001f, "%.1f%%", 100.0f}))
        apply([&](ImageSource& x) { x.u = px; });
    float py = s.v;
    if (StudioSlider(dl, area, Tr("Vertical position"), "##imgV", py, SliderOptions{0.0f, 1.0f, 0.001f, "%.1f%%", 100.0f}))
        apply([&](ImageSource& x) { x.v = py; });
    {
        const float q = std::floor((colW - m.xs * 3.0f) / 4.0f);
        ImRect row = TakeTop(area, bh);
        auto cell = [&](int i) { return ImRect(row.Min.x + i * (q + m.xs), row.Min.y, row.Min.x + i * (q + m.xs) + q, row.Max.y); };
        if (StudioChip("##imgRotL", cell(0), "-90\xC2\xB0", false)) apply([](ImageSource& x) { x.angleDeg -= 90.0f; });
        if (StudioChip("##imgRotR", cell(1), "+90\xC2\xB0", false)) apply([](ImageSource& x) { x.angleDeg += 90.0f; });
        if (StudioChip("##imgFlipX", cell(2), Tr("Flip H"), s.flipX)) apply([](ImageSource& x) { x.flipX = !x.flipX; });
        if (StudioChip("##imgFlipY", cell(3), Tr("Flip V"), s.flipY)) apply([](ImageSource& x) { x.flipY = !x.flipY; });
        SkipTop(area, m.lg);
    }

    // Look
    draw::Text(dl, type::Role::Label, area.Min, c.textSecondary, Tr("Appearance"));
    SkipTop(area, type::LineHeight(type::Role::Label) + m.sm);
    if (StudioSlider(dl, area, Tr("Opacity"), "##imgOpacity", layer.opacity,
                     SliderOptions{0.0f, 1.0f, 0.01f, "%.0f%%", 100.0f})) {
        CompositeRect(0, 0, texSize_, texSize_);
        UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
    }
    StudioFieldLabel(dl, area, Tr("Blend mode"));
    {
        const std::vector<std::string> blendLabels = {Tr("Normal"), Tr("Multiply"), Tr("Screen"), Tr("Overlay")};
        const int prev = layer.blendMode;
        if (Dropdown("##imgBlend", TakeTop(area, DropdownHeight()), blendLabels, layer.blendMode) &&
            layer.blendMode != prev) {
            CompositeRect(0, 0, texSize_, texSize_);
            UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
        }
        SkipTop(area, m.md);
    }
    float tintAmt = s.tintAmount;
    if (StudioSlider(dl, area, Tr("Tint"), "##imgTintAmt", tintAmt, SliderOptions{0.0f, 1.0f, 0.01f, "%.0f%%", 100.0f}))
        apply([&](ImageSource& x) { x.tintAmount = tintAmt; });
    {
        float tint[3] = {s.tint[0], s.tint[1], s.tint[2]};
        if (ColorSwatches("##imgTintSw", TakeTop(area, std::round(22.0f * scale)), tint, kStudioSwatches,
                          static_cast<int>(std::size(kStudioSwatches)))) {
            apply([&](ImageSource& x) {
                std::copy(std::begin(tint), std::end(tint), x.tint);
                if (x.tintAmount < 0.05f) x.tintAmount = 1.0f;
            });
        }
        SkipTop(area, m.lg);
    }

    // Layer actions
    {
        ImRect row = TakeTop(area, bh);
        ButtonOptions o;
        o.variant = ButtonVariant::Secondary;
        o.size = ButtonSize::Small;
        o.leadingIcon = icons::Icon::Copy;
        if (Button("##imgDup", ImRect(row.Min.x, row.Min.y, row.Min.x + half, row.Max.y), Tr("Duplicate"), o))
            DuplicateActiveLayer(context);
        ButtonOptions d;
        d.variant = ButtonVariant::Danger;
        d.size = ButtonSize::Small;
        d.leadingIcon = icons::Icon::Trash;
        d.disabled = layers_.size() <= 1;
        if (Button("##imgDel", ImRect(row.Max.x - half, row.Min.y, row.Max.x, row.Max.y), Tr("Delete"), d))
            DeleteActiveLayer(context);
    }
}

void DecalStudioPage::DrawLayersSection(ImRect& area, float /*colW*/, const PageContext& context) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const std::string count = std::to_string(layers_.size());
    StudioSectionHeader("##secLayers", area, icons::Icon::Layers, Tr("Layers"), secLayers_, count.c_str());
    if (!secLayers_) return;

    // Actions row
    {
        const float bh = ButtonHeight(ButtonSize::Small);
        ImRect row = TakeTop(area, bh);
        ButtonOptions add;
        add.variant = ButtonVariant::Secondary;
        add.size = ButtonSize::Small;
        add.leadingIcon = icons::Icon::Plus;
        const float addW = ButtonWidth(Tr("Paint layer"), add);
        if (Button("##addLayerBtn", TakeLeft(row, addW), Tr("Paint layer"), add)) AddLayer();
        const float iconSz = IconButtonSize(ButtonSize::Small);
        IconButtonOptions io;
        io.variant = ButtonVariant::Ghost;
        io.size = ButtonSize::Small;
        io.disabled = layers_.size() <= 1;
        io.tooltip = Tr("Delete layer");
        if (IconButton("##delLayerBtn", TakeRight(row, iconSz), icons::Icon::Trash, io)) DeleteActiveLayer(context);
        row.Max.x -= m.xxs;
        io.disabled = layers_.empty() || ActiveIsImage();
        io.tooltip = Tr("Clear layer");
        if (IconButton("##clearLayerBtn", TakeRight(row, iconSz), icons::Icon::Eraser, io)) ClearActiveLayer(context);
        row.Max.x -= m.xxs;
        io.disabled = layers_.empty();
        io.tooltip = Tr("Duplicate layer");
        if (IconButton("##dupLayerBtn", TakeRight(row, iconSz), icons::Icon::Copy, io)) DuplicateActiveLayer(context);
        SkipTop(area, m.sm);
    }

    // Rows, top-most first
    const float rowH = std::round(40.0f * scale);
    int moveFrom = -1, moveTo = -1;
    for (int i = static_cast<int>(layers_.size()) - 1; i >= 0; --i) {
        auto& layer = layers_[static_cast<size_t>(i)];
        const ImRect row = TakeTop(area, rowH);
        const bool isActive = i == activeLayer_;
        const bool rowHot = row.Contains(ImGui::GetIO().MousePos) && ImGui::IsWindowHovered();
        draw::Panel(dl, row,
                    isActive ? theme::WithAlpha(c.accent, 0.14f) : (rowHot ? c.surfaceHover : c.surfaceInset),
                    isActive ? theme::WithAlpha(c.accent, 0.8f) : c.borderSubtle, m.radiusMd);
        ImRect in = Inset(row, m.xs, 0.0f);
        const float eye = IconButtonSize(ButtonSize::Small);
        IconButtonOptions eo;
        eo.variant = ButtonVariant::Ghost;
        eo.size = ButtonSize::Small;
        eo.tooltip = layer.visible ? Tr("Hide layer") : Tr("Show layer");
        const std::string visId = "##layerVis" + std::to_string(i);
        if (IconButton(visId.c_str(), LeftCenter(TakeLeft(in, eye), ImVec2(eye, eye)),
                       layer.visible ? icons::Icon::Eye : icons::Icon::EyeOff, eo)) {
            layer.visible = !layer.visible;
            CompositeRect(0, 0, texSize_, texSize_);
            UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
        }
        in.Min.x += m.xs;
        const float ti = std::round(14.0f * scale);
        icons::DrawCentered(dl, layer.isImage ? icons::Icon::Image : icons::Icon::Sticker,
                            ImVec2(in.Min.x + ti * 0.5f, in.GetCenter().y), ti,
                            layer.isImage ? c.accent : c.textTertiary);
        in.Min.x += ti + m.sm;

        if (isActive || rowHot) {
            IconButtonOptions mv;
            mv.variant = ButtonVariant::Ghost;
            mv.size = ButtonSize::Small;
            mv.disabled = i == 0;
            mv.tooltip = Tr("Move down");
            const std::string dn = "##layerDn" + std::to_string(i);
            if (IconButton(dn.c_str(), RightCenter(TakeRight(in, eye), ImVec2(eye, eye)), icons::Icon::ChevronDown, mv)) {
                moveFrom = i;
                moveTo = i - 1;
            }
            mv.disabled = i + 1 >= static_cast<int>(layers_.size());
            mv.tooltip = Tr("Move up");
            const std::string up = "##layerUp" + std::to_string(i);
            if (IconButton(up.c_str(), RightCenter(TakeRight(in, eye), ImVec2(eye, eye)), icons::Icon::ChevronUp, mv)) {
                moveFrom = i;
                moveTo = i + 1;
            }
        }
        const std::string sel = "##layerSel" + std::to_string(i);
        if (Interactive(sel.c_str(), in)) {
            activeLayer_ = i;
            if (layer.isImage) tool_ = Tool::Sticker;
        }
        const type::Role role = isActive ? type::Role::BodyStrong : type::Role::Body;
        const std::string name = draw::Truncate(role, layer.name.c_str(), in.GetWidth());
        draw::TextIn(dl, role, in, layer.visible ? c.textPrimary : c.textTertiary, name.c_str(), draw::Align::Left);
        SkipTop(area, m.xs);
    }
    if (moveFrom >= 0 && moveTo >= 0 && moveTo < static_cast<int>(layers_.size())) {
        std::swap(layers_[static_cast<size_t>(moveFrom)], layers_[static_cast<size_t>(moveTo)]);
        if (activeLayer_ == moveFrom) activeLayer_ = moveTo;
        else if (activeLayer_ == moveTo) activeLayer_ = moveFrom;
        CompositeRect(0, 0, texSize_, texSize_);
        UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
    }

    // Selected layer
    if (activeLayer_ >= 0 && activeLayer_ < static_cast<int>(layers_.size())) {
        SkipTop(area, m.sm);
        auto& active = layers_[static_cast<size_t>(activeLayer_)];
        StudioFieldLabel(dl, area, Tr("Name"));
        TextFieldOptions nameOpts;
        nameOpts.placeholder = Tr("Layer name");
        nameOpts.maxLength = 40;
        TextField("##layerNameField", TakeTop(area, SearchFieldHeight()), active.name, nameOpts);
        SkipTop(area, m.md);
        if (!active.isImage) {  // image layers show these in the Image section
            StudioFieldLabel(dl, area, Tr("Blend mode"));
            const std::vector<std::string> blendLabels = {Tr("Normal"), Tr("Multiply"), Tr("Screen"), Tr("Overlay")};
            const int prev = active.blendMode;
            if (Dropdown("##layerBlendDrop", TakeTop(area, DropdownHeight()), blendLabels, active.blendMode) &&
                active.blendMode != prev) {
                CompositeRect(0, 0, texSize_, texSize_);
                UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
            }
            SkipTop(area, m.md);
            if (StudioSlider(dl, area, Tr("Opacity"), "##layerOpacitySlider", active.opacity,
                             SliderOptions{0.0f, 1.0f, 0.01f, "%.0f%%", 100.0f})) {
                CompositeRect(0, 0, texSize_, texSize_);
                UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
            }
        }
    }

    // Clip toggle applies to every layer.
    {
        const ImVec2 ts = ToggleSize();
        ImRect row = TakeTop(area, (std::max)(ts.y, type::LineHeight(type::Role::Body)));
        const ImRect tb = RightCenter(row, ts);
        if (Toggle("##studioMaskBody", tb, maskToBody_)) {
            CompositeRect(0, 0, texSize_, texSize_);
            UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
        }
        draw::TextIn(dl, type::Role::Body, ImRect(row.Min.x, row.Min.y, tb.Min.x - m.sm, row.Max.y), c.textPrimary,
                     Tr("Keep paint on the body"), draw::Align::Left);
        const Interaction tip = Hoverable("##maskTip", ImRect(row.Min.x, row.Min.y, tb.Min.x - m.sm, row.Max.y));
        Tooltip(tip, Tr("Clips every layer to the paintable panels, so nothing spills onto windows or trim."));
        SkipTop(area, m.xs);
    }
}

void DecalStudioPage::DrawPaintSection(ImRect& area, float colW, const PageContext& context) {
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    StudioSectionHeader("##secPaint", area, icons::Icon::Palette, Tr("Car paint"), secPaint_);
    if (!secPaint_) return;

    const float half = std::floor((colW - m.xs) * 0.5f);
    const ImRect row = TakeTop(area, std::round(38.0f * scale));
    if (StudioColorChip("##paintPrimary", ImRect(row.Min.x, row.Min.y, row.Min.x + half, row.Max.y), primaryColor_,
                        Tr("Primary"), paintColorEdit_ == 0))
        paintColorEdit_ = paintColorEdit_ == 0 ? -1 : 0;
    if (StudioColorChip("##paintAccent", ImRect(row.Max.x - half, row.Min.y, row.Max.x, row.Max.y), secondaryColor_,
                        Tr("Accent"), paintColorEdit_ == 1))
        paintColorEdit_ = paintColorEdit_ == 1 ? -1 : 1;
    SkipTop(area, m.sm);
    if (paintColorEdit_ == 0 || paintColorEdit_ == 1) {
        float* rgb = paintColorEdit_ == 0 ? primaryColor_ : secondaryColor_;
        const bool a = ColorWheel("##paintWheel", TakeTop(area, std::round(140.0f * scale)), rgb);
        SkipTop(area, m.sm);
        const bool b = ColorSwatches("##paintSwatches", TakeTop(area, std::round(22.0f * scale)), rgb, kStudioSwatches,
                                     static_cast<int>(std::size(kStudioSwatches)));
        if ((a || b) && hasLoadedCar_) RebuildBaseAndComposite(context);
        SkipTop(area, m.md);
    }

    StudioFieldLabel(dl, area, Tr("Finish"));
    std::vector<std::string> finishLabels;
    for (const auto& f : kFinishPresets) finishLabels.emplace_back(Tr(f.name));
    const int prevFinish = finishPreset_;
    if (Dropdown("##studioFinishDrop", TakeTop(area, DropdownHeight()), finishLabels, finishPreset_) &&
        finishPreset_ != prevFinish && finishPreset_ < 5) {
        roughness_ = kFinishPresets[finishPreset_].roughness;
        metalness_ = kFinishPresets[finishPreset_].metalness;
    }
    SkipTop(area, m.md);
    if (StudioSlider(dl, area, Tr("Roughness"), "##studioRoughness", roughness_,
                     SliderOptions{0.05f, 1.0f, 0.01f, "%.0f%%", 100.0f}))
        finishPreset_ = 5;
    if (StudioSlider(dl, area, Tr("Metalness"), "##studioMetalness", metalness_,
                     SliderOptions{0.0f, 1.0f, 0.01f, "%.0f%%", 100.0f}))
        finishPreset_ = 5;
}

void DecalStudioPage::DrawExportSection(ImRect& area, float colW, const PageContext& context) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    StudioSectionHeader("##secExport", area, icons::Icon::Package, Tr("Save & export"), secExport_);
    if (!secExport_) return;
    StudioFieldLabel(dl, area, Tr("Decal name"));
    TextFieldOptions o;
    o.placeholder = Tr("Decal name");
    o.maxLength = 64;
    TextField("##studioDecalName", TakeTop(area, SearchFieldHeight()), decalName_, o);
    SkipTop(area, m.sm);
    const char* note = Tr("Save to Decals adds it to Custom Textures > Custom Decals. PNG and ZIP export to a file.");
    const float h = draw::TextWrappedHeight(type::Role::Caption, colW, note);
    draw::TextWrapped(dl, type::Role::Caption, area.Min, colW, c.textTertiary, note);
    SkipTop(area, h + m.md);

    const float bh = ButtonHeight(ButtonSize::Small);
    const float half = std::floor((colW - m.xs) * 0.5f);
    ImRect row = TakeTop(area, bh);
    ButtonOptions b;
    b.variant = ButtonVariant::Secondary;
    b.size = ButtonSize::Small;
    b.disabled = actionBusy_ || !hasLoadedCar_;
    b.leadingIcon = icons::Icon::Download;
    if (Button("##secExportPng", ImRect(row.Min.x, row.Min.y, row.Min.x + half, row.Max.y), Tr("Export PNG"), b))
        StartExportPng();
    b.leadingIcon = icons::Icon::Package;
    if (Button("##secExportZip", ImRect(row.Max.x - half, row.Min.y, row.Max.x, row.Max.y), Tr("Export ZIP"), b))
        StartExportZip(context);
}

void DecalStudioPage::Draw(const ImRect& content, PageContext& context) {
    EnsureInitialized(context);
    PollAsyncTasks(context);
    HandleKeyboardShortcuts();

    const ImGuiIO& io = ImGui::GetIO();
    const bool keysFree = !AnyTextFieldActive() && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
    if (keysFree && io.KeyCtrl) {
        if (ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
            if (io.KeyShift) Redo(context);
            else Undo(context);
        } else if (ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
            Redo(context);
        }
    }
    if (imageDragging_ && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) imageDragging_ = false;
    if (keysFree && !io.KeyCtrl) {
        if (pendingImage_ && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            pendingImage_.reset();
            pendingImageName_.clear();
        } else if (tool_ == Tool::Sticker && ActiveIsImage()) {
            const float step = (io.KeyShift ? 10.0f : 1.0f) / static_cast<float>(texSize_);
            float du = 0.0f, dv = 0.0f;
            if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) du -= step;
            if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) du += step;
            if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) dv -= step;
            if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) dv += step;
            if (du != 0.0f || dv != 0.0f)
                EditImageLayer(activeLayer_, [&](ImageSource& s) { s.u += du; s.v += dv; }, context);
            if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) && layers_.size() > 1) DeleteActiveLayer(context);
        }
    }

    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImRect page = Inset(content, m.xl, m.lg, m.xl, m.lg);
    DrawHeader(page, context);

    const float railW = std::round(52.0f * scale);
    const float availW = page.GetWidth();
    const ImRect rail = TakeLeft(page, railW);
    page.Min.x += m.md;
    DrawToolRail(rail, context);

    if (availW >= std::round(900.0f * scale)) {
        const float inspW = availW >= std::round(1200.0f * scale) ? std::round(330.0f * scale)
                                                                    : std::round(296.0f * scale);
        const ImRect insp = TakeRight(page, inspW);
        page.Max.x -= m.md;
        DrawViewportPanel(page, context);
        DrawInspector(insp, context);
    } else {
        const float vpH = std::clamp(page.GetHeight() * 0.55f, std::round(260.0f * scale), std::round(520.0f * scale));
        const ImRect vp = TakeTop(page, vpH);
        SkipTop(page, m.md);
        DrawViewportPanel(vp, context);
        DrawInspector(page, context);
    }
}

}  // namespace rs::ui
