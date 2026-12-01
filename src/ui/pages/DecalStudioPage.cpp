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

    loadCarTask_ = std::async(
        std::launch::async, [assetsDir, installRoot, umodel, car, skinId, targetTexSize]() {
            LoadedCarBundle out;
            std::string error;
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
    if (!bundle.success) {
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

            if (hasDecal) {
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
    if (layers_.empty()) return;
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
    }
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

void DecalStudioPage::StampStickerSingle(float u, float v) {
    if (!stickerImage_.valid() || layers_.empty()) return;
    auto& layerPix = layers_[static_cast<size_t>(activeLayer_)].pixels;

    const float targetSize = stickerScale_ * static_cast<float>(texSize_);
    const float longer = static_cast<float>((std::max)(stickerImage_.width, stickerImage_.height));
    const float scaleX = targetSize * (static_cast<float>(stickerImage_.width) / longer);
    const float scaleY = targetSize * (static_cast<float>(stickerImage_.height) / longer);
    const float halfDiag = 0.5f * std::sqrt(scaleX * scaleX + scaleY * scaleY);

    const float cx = u * static_cast<float>(texSize_);
    const float cy = v * static_cast<float>(texSize_);
    const int minX = std::clamp(static_cast<int>(std::floor(cx - halfDiag)) - 1, 0, texSize_);
    const int minY = std::clamp(static_cast<int>(std::floor(cy - halfDiag)) - 1, 0, texSize_);
    const int maxX = std::clamp(static_cast<int>(std::ceil(cx + halfDiag)) + 1, 0, texSize_);
    const int maxY = std::clamp(static_cast<int>(std::ceil(cy + halfDiag)) + 1, 0, texSize_);
    if (minX >= maxX || minY >= maxY) return;

    const float rad = stickerAngleDeg_ * (kPi / 180.0f);
    const float cosA = std::cos(-rad);
    const float sinA = std::sin(-rad);
    const float sw = static_cast<float>(stickerImage_.width);
    const float sh = static_cast<float>(stickerImage_.height);

    for (int y = minY; y < maxY; ++y) {
        for (int x = minX; x < maxX; ++x) {
            const float dx = (static_cast<float>(x) + 0.5f) - cx;
            const float dy = (static_cast<float>(y) + 0.5f) - cy;
            const float lx = dx * cosA - dy * sinA;
            const float ly = dx * sinA + dy * cosA;
            const float sx = (lx / scaleX + 0.5f) * (sw - 1.0f);
            const float sy = (ly / scaleY + 0.5f) * (sh - 1.0f);
            if (sx < 0.0f || sy < 0.0f || sx > sw - 1.0f || sy > sh - 1.0f) continue;

            const int ix0 = std::clamp(static_cast<int>(std::floor(sx)), 0, stickerImage_.width - 1);
            const int iy0 = std::clamp(static_cast<int>(std::floor(sy)), 0, stickerImage_.height - 1);
            const int ix1 = (std::min)(ix0 + 1, stickerImage_.width - 1);
            const int iy1 = (std::min)(iy0 + 1, stickerImage_.height - 1);
            const float fx = sx - static_cast<float>(ix0);
            const float fy = sy - static_cast<float>(iy0);

            auto sample = [&](int xIdx, int yIdx, int c) {
                return static_cast<float>(
                    stickerImage_.pixels[(static_cast<size_t>(yIdx) *
                                              static_cast<size_t>(stickerImage_.width) +
                                          static_cast<size_t>(xIdx)) *
                                             4 +
                                         static_cast<size_t>(c)]);
            };
            float rgba[4];
            for (int c = 0; c < 4; ++c) {
                const float top = sample(ix0, iy0, c) * (1.0f - fx) + sample(ix1, iy0, c) * fx;
                const float bot = sample(ix0, iy1, c) * (1.0f - fx) + sample(ix1, iy1, c) * fx;
                rgba[c] = top * (1.0f - fy) + bot * fy;
            }

            const float sa = (rgba[3] / 255.0f) * brushOpacity_;
            if (sa <= 0.002f) continue;

            const size_t p = (static_cast<size_t>(y) * static_cast<size_t>(texSize_) +
                              static_cast<size_t>(x)) *
                             4;
            const float ba = static_cast<float>(layerPix[p + 3]) / 255.0f;
            const float outA = sa + ba * (1.0f - sa);
            if (outA <= 0.001f) continue;
            for (int c = 0; c < 3; ++c) {
                const float dstC = static_cast<float>(layerPix[p + static_cast<size_t>(c)]);
                const float outC = (rgba[c] * sa + dstC * ba * (1.0f - sa)) / outA;
                layerPix[p + static_cast<size_t>(c)] =
                    static_cast<uint8_t>(std::clamp(outC, 0.0f, 255.0f));
            }
            layerPix[p + 3] = FloatToByte(outA);
        }
    }
}

void DecalStudioPage::StampStickerAtUv(float u, float v, const PageContext& context) {
    if (!stickerImage_.valid() || layers_.empty()) {
        PushToast(ToastTone::Warning, Tr("Sticker"),
                  Tr("Choose a sticker PNG image on the left first."));
        return;
    }

    UndoEntry entry;
    entry.kind = UndoEntry::Kind::Pixels;
    entry.layerIndex = activeLayer_;
    entry.minX = 0;
    entry.minY = 0;
    entry.maxX = texSize_;
    entry.maxY = texSize_;
    entry.beforePixels = layers_[static_cast<size_t>(activeLayer_)].pixels;

    StampStickerSingle(u, v);

    entry.afterPixels = layers_[static_cast<size_t>(activeLayer_)].pixels;
    PushUndo(std::move(entry));
    CompositeRect(0, 0, texSize_, texSize_);
    UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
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

void DecalStudioPage::OpenStickerDialog() {
    std::filesystem::path chosen;
    if (!OpenFileDialogW(L"Image files (*.png;*.jpg;*.jpeg;*.bmp)\0*.png;*.jpg;*.jpeg;*.bmp\0All files\0*.*\0",
                         chosen)) {
        return;
    }
    backend::RgbaImage img;
    std::string error;
    if (!backend::LoadRgbaImage(chosen, img, error)) {
        PushToast(ToastTone::Error, Tr("Sticker load failed"), error);
        return;
    }
    stickerImage_ = std::move(img);
    stickerName_ = Utf8FromPath(chosen.filename());
    tool_ = Tool::Sticker;
    PushToast(ToastTone::Success, Tr("Sticker loaded"), stickerName_);
}

void DecalStudioPage::StartSaveToLibrary(const PageContext& context) {
    if (actionBusy_ || !hasLoadedCar_ || !compositeBuffer_.valid()) return;
    actionBusy_ = true;
    const int bodyId = activeBodyId_;
    const std::string carName = activeCarName_;
    const std::string name = decalName_.empty() ? (carName + " Decal") : decalName_;
    backend::RgbaImage snapshot = compositeBuffer_;

    actionTask_ = std::async(
        std::launch::async, [bodyId, carName, name, snapshot = std::move(snapshot)]() {
            ActionResult res;
            res.isSaveLibrary = true;
            std::filesystem::path outFolder;
            std::string error;
            if (!backend::SaveDecalToLibrary(bodyId, carName, name, snapshot, outFolder, error)) {
                res.title = Tr("Save to Decals failed");
                res.detail = error;
                return res;
            }
            res.success = true;
            res.title = Tr("Saved to Custom Decals");
            res.detail = name + " (" + carName + ") " +
                         Tr("added to Custom Textures -> Custom Decals.");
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
    backend::RgbaImage snapshot = compositeBuffer_;

    actionTask_ = std::async(
        std::launch::async, [outPath, bodyId, name, snapshot = std::move(snapshot)]() {
            ActionResult res;
            res.isExportZip = true;
            std::string error;
            if (!backend::ExportDecalZip(outPath, bodyId, name, snapshot, error)) {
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

void DecalStudioPage::DrawHeader(ImRect& area, const PageContext& context) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float headerH = std::round(44.0f * scale);
    ImRect row = TakeTop(area, headerH);
    SkipTop(area, m.md);

    const float wideThreshold = std::round(920.0f * scale);
    const bool compactButtons = row.GetWidth() < wideThreshold;

    ButtonOptions pngOpts;
    pngOpts.variant = ButtonVariant::Secondary;
    pngOpts.size = ButtonSize::Small;
    pngOpts.leadingIcon = icons::Icon::Download;
    pngOpts.disabled = actionBusy_ || !hasLoadedCar_;
    const char* pngLabel = compactButtons ? "PNG" : Tr("Export PNG");
    const float pngW = ButtonWidth(pngLabel, pngOpts);

    ButtonOptions zipOpts = pngOpts;
    zipOpts.leadingIcon = icons::Icon::Package;
    const char* zipLabel = compactButtons ? "ZIP" : Tr("Export ZIP");
    const float zipW = ButtonWidth(zipLabel, zipOpts);

    ButtonOptions saveOpts;
    saveOpts.variant = ButtonVariant::Primary;
    saveOpts.size = ButtonSize::Small;
    saveOpts.leadingIcon = icons::Icon::Check;
    saveOpts.disabled = actionBusy_ || !hasLoadedCar_;
    const char* saveLabel = actionBusy_ ? Tr("Saving...") : Tr("Save to Decals");
    const float saveW = ButtonWidth(saveLabel, saveOpts);

    const float resDropW = std::round(98.0f * scale);
    const float iconBtnW = IconButtonSize(ButtonSize::Small);
    const float totalActionsW =
        pngW + m.xs + zipW + m.xs + saveW + m.sm + resDropW + m.sm + iconBtnW * 2.0f + m.xs;

    ImRect leftSide = row;
    ImRect rightSide = TakeRight(leftSide, (std::min)(row.GetWidth() * 0.72f, totalActionsW));

    const float titleY = leftSide.GetCenter().y - type::LineHeight(type::Role::PageTitle) * 0.5f;
    const char* title = Tr("Decal Studio");
    draw::Text(dl, type::Role::PageTitle, ImVec2(leftSide.Min.x, titleY), c.textPrimary, title);
    const float titleW = draw::TextSize(type::Role::PageTitle, title).x;

    const std::string carBadgeText =
        loadingCar_ ? (std::string(Tr("Preparing")) + " " + loadingCarName_ + "...")
                    : (hasLoadedCar_ ? activeCarName_ : Tr("No car loaded"));
    BadgeOptions badgeOpts;
    badgeOpts.tone = loadingCar_ ? BadgeTone::Warning
                                 : (hasLoadedCar_ ? BadgeTone::Accent : BadgeTone::Neutral);
    badgeOpts.dot = true;
    const float badgeX = leftSide.Min.x + titleW + m.md;
    if (badgeX + BadgeWidth(carBadgeText.c_str(), badgeOpts) <= leftSide.Max.x) {
        const float badgeY = leftSide.GetCenter().y - BadgeHeight(badgeOpts) * 0.5f;
        StatusBadge(ImVec2(badgeX, badgeY), carBadgeText.c_str(), badgeOpts);
    }

    auto centeredSlice = [&](float w) {
        ImRect slice = TakeRight(rightSide, w);
        const float h = ButtonHeight(ButtonSize::Small);
        const float y = std::round(slice.GetCenter().y - h * 0.5f);
        return ImRect(slice.Min.x, y, slice.Max.x, y + h);
    };

    if (Button("##exportPngBtn", centeredSlice(pngW), pngLabel, pngOpts)) StartExportPng();
    rightSide.Max.x -= m.xs;
    if (Button("##exportZipBtn", centeredSlice(zipW), zipLabel, zipOpts)) StartExportZip(context);
    rightSide.Max.x -= m.xs;
    if (Button("##saveLibraryBtn", centeredSlice(saveW), saveLabel, saveOpts)) {
        StartSaveToLibrary(context);
    }
    rightSide.Max.x -= m.sm;

    {
        ImRect resSlice = TakeRight(rightSide, resDropW);
        const float dh = DropdownHeight();
        const float dy = std::round(resSlice.GetCenter().y - dh * 0.5f);
        const std::vector<std::string> resItems = {"1024 px", "2048 px"};
        const int prevRes = resolutionIndex_;
        if (Dropdown("##studioRes", ImRect(resSlice.Min.x, dy, resSlice.Max.x, dy + dh), resItems,
                     resolutionIndex_)) {
            if (resolutionIndex_ != prevRes) {
                ResizeCanvas(resolutionIndex_ == 1 ? 2048 : 1024, context);
            }
        }
    }
    rightSide.Max.x -= m.sm;

    {
        IconButtonOptions redoOpts;
        redoOpts.variant = ButtonVariant::Secondary;
        redoOpts.size = ButtonSize::Small;
        redoOpts.disabled = redoStack_.empty();
        redoOpts.tooltip = Tr("Redo");
        if (IconButton("##studioRedo", centeredSlice(iconBtnW), icons::Icon::ArrowUpRight,
                       redoOpts)) {
            Redo(context);
        }
    }
    rightSide.Max.x -= m.xs;
    {
        IconButtonOptions undoOpts;
        undoOpts.variant = ButtonVariant::Secondary;
        undoOpts.size = ButtonSize::Small;
        undoOpts.disabled = undoStack_.empty();
        undoOpts.tooltip = Tr("Undo");
        if (IconButton("##studioUndo", centeredSlice(iconBtnW), icons::Icon::Refresh, undoOpts)) {
            Undo(context);
        }
    }
}

void DecalStudioPage::DrawLeftPanel(const ImRect& bounds, const PageContext& context) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();

    Surface(bounds, SurfaceLevel::Raised);
    ImRect inner = Inset(bounds, m.md);
    ImGui::SetCursorScreenPos(inner.Min);
    if (!BeginScrollArea("##studioLeftScroll", inner.GetSize())) {
        EndScrollArea();
        return;
    }

    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float colW = (std::max)(80.0f, inner.GetWidth() - m.sm);
    ImRect area(origin.x, origin.y, origin.x + colW, origin.y + 1.0e5f);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    auto overline = [&](const char* text) {
        draw::Text(dl, type::Role::Overline, area.Min, c.textTertiary, text);
        SkipTop(area, type::LineHeight(type::Role::Overline) + m.xs);
    };

    // UE Viewer setup notice if missing
    if (umodelExe_.empty()) {
        const float msgH = draw::TextWrappedHeight(
            type::Role::Secondary, colW - m.md * 2.0f,
            Tr("UE Viewer (umodel_64.exe) extracts Rocket League 3D car meshes."));
        const float boxH = msgH + ButtonHeight(ButtonSize::Small) + m.md * 3.0f;
        ImRect box = TakeTop(area, boxH);
        Surface(box, SurfaceLevel::Inset);
        ImRect boxInner = Inset(box, m.md);
        draw::TextWrapped(dl, type::Role::Secondary, boxInner.Min, boxInner.GetWidth(),
                          c.textSecondary,
                          Tr("UE Viewer (umodel_64.exe) extracts Rocket League 3D car meshes."));
        ButtonOptions dlOpts;
        dlOpts.variant = ButtonVariant::Subtle;
        dlOpts.size = ButtonSize::Small;
        dlOpts.leadingIcon = icons::Icon::Download;
        dlOpts.disabled = downloadingUModel_;
        if (Button("##downloadUModelLeft", TakeBottom(boxInner, ButtonHeight(ButtonSize::Small)),
                   downloadingUModel_ ? Tr("Downloading...") : Tr("Download UE Viewer"), dlOpts)) {
            StartDownloadUModel(context);
        }
        SkipTop(area, m.md);
    }

    // Vehicle section
    overline(Tr("VEHICLE"));
    {
        const float chipGap = m.xs;
        const float chipW = std::floor((colW - chipGap * 2.0f) / 3.0f);
        const float chipH = ButtonHeight(ButtonSize::Small);
        for (size_t row = 0; row < 2; ++row) {
            ImRect rRow = TakeTop(area, chipH);
            for (size_t col = 0; col < 3; ++col) {
                const size_t idx = row * 3 + col;
                if (idx >= kQuickCarNames.size()) break;
                ImRect cell(rRow.Min.x + static_cast<float>(col) * (chipW + chipGap), rRow.Min.y,
                            rRow.Min.x + static_cast<float>(col) * (chipW + chipGap) + chipW,
                            rRow.Max.y);
                const char* cname = kQuickCarNames[idx];
                ButtonOptions chipOpts;
                chipOpts.variant = ButtonVariant::Secondary;
                chipOpts.size = ButtonSize::Small;
                chipOpts.selected =
                    hasLoadedCar_ && LowerAscii(activeCarName_) == LowerAscii(cname);
                chipOpts.disabled = loadingCar_;
                std::string bid = std::string("##quickCar") + cname;
                if (Button(bid.c_str(), cell, cname, chipOpts)) {
                    SelectCarByName(cname, context);
                }
            }
            SkipTop(area, m.xs);
        }
    }

    if (!carDropdownLabels_.empty()) {
        DropdownOptions carOpts;
        carOpts.searchable = true;
        carOpts.leadingIcon = icons::Icon::Cube;
        carOpts.disabled = loadingCar_;
        carOpts.maxMenuHeight = std::round(340.0f * scale);
        const int prevCar = selectedCarOrderIdx_;
        if (Dropdown("##studioCarDrop", TakeTop(area, DropdownHeight()), carDropdownLabels_,
                     selectedCarOrderIdx_, carOpts) &&
            selectedCarOrderIdx_ != prevCar) {
            selectedSkinIdx_ = 0;
            RebuildCarDropdownLists();
            StartLoadCar(context);
        }
        SkipTop(area, m.sm);

        DropdownOptions skinOpts;
        skinOpts.searchable = true;
        skinOpts.disabled = loadingCar_;
        skinOpts.maxMenuHeight = std::round(280.0f * scale);
        const float loadW = ButtonWidth(Tr("Load"), ButtonOptions{ButtonVariant::Secondary, ButtonSize::Small});
        ImRect skinRow = TakeTop(area, (std::max)(DropdownHeight(), ButtonHeight(ButtonSize::Small)));
        ImRect loadRect = TakeRight(skinRow, loadW);
        skinRow.Max.x -= m.xs;
        const int prevSkin = selectedSkinIdx_;
        if (Dropdown("##studioSkinDrop", skinRow, skinDropdownLabels_, selectedSkinIdx_, skinOpts) &&
            selectedSkinIdx_ != prevSkin) {
            StartLoadCar(context);
        }
        ButtonOptions loadBtnOpts;
        loadBtnOpts.variant = ButtonVariant::Secondary;
        loadBtnOpts.size = ButtonSize::Small;
        loadBtnOpts.disabled = loadingCar_;
        if (Button("##studioLoadCar", loadRect, Tr("Load"), loadBtnOpts)) {
            StartLoadCar(context);
        }
    } else {
        draw::TextWrapped(dl, type::Role::Caption, area.Min, colW, c.error,
                          catalogError_.empty() ? Tr("No car catalog found.") : catalogError_.c_str());
        SkipTop(area, std::round(32.0f * scale));
    }

    SkipTop(area, m.md);
    draw::HDivider(dl, area.Min.x, area.Min.x + colW, area.Min.y, c.borderSubtle);
    SkipTop(area, m.md);

    // Tool selector (2 rows of 3)
    overline(Tr("TOOLS"));
    {
        struct ToolItem {
            Tool id;
            const char* label;
        };
        constexpr ToolItem items[] = {
            {Tool::Brush, "Brush"},
            {Tool::Eraser, "Eraser"},
            {Tool::Fill, "Fill"},
            {Tool::Sticker, "Sticker"},
            {Tool::Eyedropper, "Pick"},
            {Tool::Camera, "Orbit"},
        };
        const float gap = m.xs;
        const float bw = std::floor((colW - gap * 2.0f) / 3.0f);
        const float bh = ButtonHeight(ButtonSize::Small);
        for (int row = 0; row < 2; ++row) {
            ImRect rRow = TakeTop(area, bh);
            for (int col = 0; col < 3; ++col) {
                const auto& item = items[row * 3 + col];
                ImRect cell(rRow.Min.x + static_cast<float>(col) * (bw + gap), rRow.Min.y,
                            rRow.Min.x + static_cast<float>(col) * (bw + gap) + bw, rRow.Max.y);
                ButtonOptions opts;
                opts.variant = ButtonVariant::Secondary;
                opts.size = ButtonSize::Small;
                opts.selected = (tool_ == item.id);
                const std::string bid = std::string("##toolBtn") + item.label;
                if (Button(bid.c_str(), cell, Tr(item.label), opts)) {
                    tool_ = item.id;
                }
            }
            SkipTop(area, m.xs);
        }
    }

    SkipTop(area, m.sm);
    draw::HDivider(dl, area.Min.x, area.Min.x + colW, area.Min.y, c.borderSubtle);
    SkipTop(area, m.md);

    // Paint / Body Colors
    overline(Tr("COLORS"));
    {
        SegmentedOptions segOpts;
        segOpts.compact = true;
        const std::vector<std::string> targets = {Tr("Primary"), Tr("Secondary"), Tr("Brush")};
        SegmentedControl("##studioColorTarget", TakeTop(area, SegmentedHeight(segOpts)), targets,
                         colorTarget_, segOpts);
        SkipTop(area, m.sm);

        float* activeRgb = colorTarget_ == 0   ? primaryColor_
                           : colorTarget_ == 1 ? secondaryColor_
                                               : brushColor_;
        const float wheelH = std::round(156.0f * scale);
        const bool wheelChanged =
            ColorWheel("##studioColorWheel", TakeTop(area, wheelH), activeRgb);
        SkipTop(area, m.xs);
        const float swatchH = std::round(24.0f * scale);
        const bool swatchChanged = ColorSwatches(
            "##studioSwatches", TakeTop(area, swatchH), activeRgb, kStudioSwatches,
            static_cast<int>(std::size(kStudioSwatches)));
        if ((wheelChanged || swatchChanged) && colorTarget_ != 2 && hasLoadedCar_) {
            RebuildBaseAndComposite(context);
        }
    }

    SkipTop(area, m.md);
    draw::HDivider(dl, area.Min.x, area.Min.x + colW, area.Min.y, c.borderSubtle);
    SkipTop(area, m.md);

    // Material finish
    overline(Tr("FINISH"));
    {
        std::vector<std::string> finishLabels;
        finishLabels.reserve(std::size(kFinishPresets));
        for (const auto& f : kFinishPresets) finishLabels.emplace_back(Tr(f.name));
        const int prevFinish = finishPreset_;
        if (Dropdown("##studioFinishDrop", TakeTop(area, DropdownHeight()), finishLabels,
                     finishPreset_) &&
            finishPreset_ != prevFinish && finishPreset_ < 5) {
            roughness_ = kFinishPresets[finishPreset_].roughness;
            metalness_ = kFinishPresets[finishPreset_].metalness;
        }
        SkipTop(area, m.xs);

        auto sliderLabel = [&](const char* label) {
            draw::Text(dl, type::Role::Caption, area.Min, c.textSecondary, label);
            SkipTop(area, type::LineHeight(type::Role::Caption) + m.xxs);
        };

        sliderLabel(Tr("Roughness"));
        if (Slider("##studioRoughness", TakeTop(area, SliderHeight()), roughness_,
                   SliderOptions{0.05f, 1.0f, 0.01f, "%.0f%%", 100.0f})) {
            finishPreset_ = 5;
        }
        SkipTop(area, m.xs);
        sliderLabel(Tr("Metalness"));
        if (Slider("##studioMetalness", TakeTop(area, SliderHeight()), metalness_,
                   SliderOptions{0.0f, 1.0f, 0.01f, "%.0f%%", 100.0f})) {
            finishPreset_ = 5;
        }
    }

    SkipTop(area, m.md);
    draw::HDivider(dl, area.Min.x, area.Min.x + colW, area.Min.y, c.borderSubtle);
    SkipTop(area, m.md);

    // Brush / Sticker parameters
    overline(tool_ == Tool::Sticker ? Tr("STICKER") : Tr("BRUSH"));
    {
        auto sliderLabel = [&](const char* label) {
            draw::Text(dl, type::Role::Caption, area.Min, c.textSecondary, label);
            SkipTop(area, type::LineHeight(type::Role::Caption) + m.xxs);
        };

        if (tool_ == Tool::Sticker) {
            ButtonOptions pickOpts;
            pickOpts.variant = ButtonVariant::Secondary;
            pickOpts.size = ButtonSize::Small;
            pickOpts.leadingIcon = icons::Icon::Folder;
            if (Button("##chooseStickerBtn", TakeTop(area, ButtonHeight(ButtonSize::Small)),
                       stickerName_.empty() ? Tr("Choose Sticker PNG...")
                                            : stickerName_.c_str(),
                       pickOpts)) {
                OpenStickerDialog();
            }
            SkipTop(area, m.sm);
            sliderLabel(Tr("Sticker Size"));
            Slider("##stickerScale", TakeTop(area, SliderHeight()), stickerScale_,
                   SliderOptions{0.04f, 0.65f, 0.01f, "%.0f%%", 100.0f});
            SkipTop(area, m.xs);
            sliderLabel(Tr("Sticker Angle"));
            Slider("##stickerAngle", TakeTop(area, SliderHeight()), stickerAngleDeg_,
                   SliderOptions{-180.0f, 180.0f, 1.0f, "%.0f deg", 1.0f});
            SkipTop(area, m.xs);
        } else {
            sliderLabel(Tr("Size"));
            Slider("##brushSize", TakeTop(area, SliderHeight()), brushSizePx_,
                   SliderOptions{2.0f, 160.0f, 1.0f, "%.0f px", 1.0f});
            SkipTop(area, m.xs);
            sliderLabel(Tr("Hardness"));
            Slider("##brushHardness", TakeTop(area, SliderHeight()), brushHardness_,
                   SliderOptions{0.0f, 1.0f, 0.01f, "%.0f%%", 100.0f});
            SkipTop(area, m.xs);
        }
        sliderLabel(Tr("Opacity"));
        Slider("##brushOpacity", TakeTop(area, SliderHeight()), brushOpacity_,
               SliderOptions{0.05f, 1.0f, 0.01f, "%.0f%%", 100.0f});
        SkipTop(area, m.sm);

        const float cbH = std::round(22.0f * scale);
        if (CheckboxWithLabel("##studioMaskBody", TakeTop(area, cbH), Tr("Mask to paintable body"),
                              maskToBody_)) {
            CompositeRect(0, 0, texSize_, texSize_);
            UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
        }
    }

    ReserveTo(area.Min.y + m.lg);
    EndScrollArea();
}

void DecalStudioPage::DrawViewportPanel(const ImRect& bounds, const PageContext& context) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    Surface(bounds, SurfaceLevel::Inset);
    ImRect vpRect = Inset(bounds, m.borderWidth);

    if (!viewport_.HasCar()) {
        draw::Rect(dl, vpRect, c.canvasDeep, (std::max)(0.0f, m.radiusMd - m.borderWidth));
        EmptyStateOptions empty;
        empty.icon = icons::Icon::Cube;
        if (loadingCar_) {
            empty.title = Tr("Preparing 3D Vehicle...");
            empty.description = loadingCarName_.c_str();
        } else if (umodelExe_.empty()) {
            empty.title = Tr("UE Viewer Required");
            empty.description =
                Tr("Download UE Viewer (umodel_64.exe) once to extract your installed Rocket League car meshes locally.");
            empty.actionLabel =
                downloadingUModel_ ? Tr("Downloading...") : Tr("Download UE Viewer");
        } else if (!lastLoadError_.empty()) {
            empty.title = Tr("Could not load vehicle");
            empty.description = lastLoadError_.c_str();
            empty.actionLabel = Tr("Retry Load");
        } else {
            empty.title = Tr("No vehicle selected");
            empty.description = Tr("Pick a car from the left panel to start designing.");
            empty.actionLabel = orderedCarIndices_.empty() ? nullptr : Tr("Load Selected Car");
        }
        if (EmptyState("##studioEmptyVp", vpRect, empty)) {
            if (umodelExe_.empty()) {
                StartDownloadUModel(context);
            } else {
                StartLoadCar(context);
            }
        }
        return;
    }

    const int vpW = (std::max)(64, static_cast<int>(std::round(vpRect.GetWidth())));
    const int vpH = (std::max)(64, static_cast<int>(std::round(vpRect.GetHeight())));

    if (autoRotate_ && !orbiting_ && !painting3D_) {
        yaw_ += ImGui::GetIO().DeltaTime * 0.45f;
    }

    if (context.renderer != nullptr && context.renderer->valid()) {
        viewport_.Render(context.renderer->device(), context.renderer->context(), vpW, vpH,
                         c.canvasDeep, c.borderSubtle, c.accent, yaw_, pitch_, distance_,
                         showWheels_, showGrid_, roughness_, metalness_);
    }

    const ImTextureID vpTex = viewport_.ViewportTextureId();
    if (vpTex != 0 && vpTex != ImTextureID_Invalid) {
        dl->AddImageRounded(vpTex, vpRect.Min, vpRect.Max, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
                            IM_COL32_WHITE, (std::max)(0.0f, m.radiusMd - m.borderWidth));
    }

    // Reserve bottom-center toolbar hitbox so clicking toggles doesn't paint the car underneath.
    const float barPad = m.xs;
    const float btnH = ButtonHeight(ButtonSize::Small);
    ButtonOptions chipOpts;
    chipOpts.variant = ButtonVariant::Secondary;
    chipOpts.size = ButtonSize::Small;
    const float wWheels = ButtonWidth(Tr("Wheels"), chipOpts);
    const float wGrid = ButtonWidth(Tr("Grid"), chipOpts);
    const float wAuto = ButtonWidth(Tr("Spin"), chipOpts);
    const float wReset = ButtonWidth(Tr("Reset"), chipOpts);
    const float barW = wWheels + wGrid + wAuto + wReset + barPad * 5.0f;
    const float barH = btnH + barPad * 2.0f;
    const ImRect barRect(std::round(vpRect.GetCenter().x - barW * 0.5f),
                         std::round(vpRect.Max.y - m.md - barH),
                         std::round(vpRect.GetCenter().x + barW * 0.5f),
                         std::round(vpRect.Max.y - m.md));

    // Top-left & top-right subtle HUD readouts
    {
        char infoBuf[128]{};
        std::snprintf(infoBuf, sizeof(infoBuf), "%s  •  %dx%d", activeCarName_.c_str(), texSize_,
                      texSize_);
        BadgeOptions hudBadge;
        hudBadge.tone = BadgeTone::Neutral;
        StatusBadge(ImVec2(vpRect.Min.x + m.md, vpRect.Min.y + m.md), infoBuf, hudBadge);

        if (hoveredUvValid_) {
            char uvBuf[64]{};
            std::snprintf(uvBuf, sizeof(uvBuf), "UV %.3f, %.3f", hoveredU_, hoveredV_);
            BadgeOptions uvBadge;
            uvBadge.tone = BadgeTone::Accent;
            const float bw = BadgeWidth(uvBuf, uvBadge);
            StatusBadge(ImVec2(vpRect.Max.x - m.md - bw, vpRect.Min.y + m.md), uvBuf, uvBadge);
        }
    }

    // Mouse interaction inside the 3D viewport
    const ImGuiIO& io = ImGui::GetIO();
    const bool overToolbar = barRect.Contains(io.MousePos);
    const Interaction vpInter = Interactive("##studio3dCanvas", vpRect);
    const bool vpHovered = vpInter.hovered && !overToolbar &&
                           !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);

    if (vpHovered) {
        if (std::abs(io.MouseWheel) > 0.01f) {
            distance_ = std::clamp(distance_ - io.MouseWheel * 0.25f, 1.2f, 7.5f);
        }

        // Start orbit with right, middle, or left button (in Camera mode)
        if (!orbiting_ && !painting3D_) {
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                orbiting_ = true;
                orbitButton_ = ImGuiMouseButton_Right;
            } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) {
                orbiting_ = true;
                orbitButton_ = ImGuiMouseButton_Middle;
            } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && tool_ == Tool::Camera) {
                orbiting_ = true;
                orbitButton_ = ImGuiMouseButton_Left;
            }
        }
    }

    if (orbiting_) {
        if (orbitButton_ < 0 || !ImGui::IsMouseDown(orbitButton_)) {
            orbiting_ = false;
            orbitButton_ = -1;
        } else {
            yaw_ -= io.MouseDelta.x * 0.0085f;
            pitch_ = std::clamp(pitch_ + io.MouseDelta.y * 0.0075f, -0.35f, 1.35f);
        }
    }

    // Continuous 3D raycast for hover reticle and painting
    if ((vpHovered || painting3D_) && !orbiting_) {
        const float normX = std::clamp((io.MousePos.x - vpRect.Min.x) / static_cast<float>(vpW),
                                       0.0f, 1.0f);
        const float normY = std::clamp((io.MousePos.y - vpRect.Min.y) / static_cast<float>(vpH),
                                       0.0f, 1.0f);
        backend::RayHit hit;
        const bool hasHit = viewport_.RaycastCar(normX, normY, vpW, vpH, yaw_, pitch_, distance_, hit);
        if (hasHit) {
            hoveredUvValid_ = true;
            hoveredU_ = hit.u;
            hoveredV_ = hit.v;

            if (vpHovered && tool_ != Tool::Camera) {
                const float reticleR = (tool_ == Tool::Sticker)
                                           ? std::round(16.0f * scale)
                                           : std::clamp(brushSizePx_ * 0.22f * scale, 4.0f, 36.0f);
                const ImU32 reticleCol =
                    tool_ == Tool::Eraser
                        ? theme::WithAlpha(c.error, 0.9f)
                        : IM_COL32(FloatToByte(brushColor_[0]), FloatToByte(brushColor_[1]),
                                   FloatToByte(brushColor_[2]), 220);
                dl->AddCircle(io.MousePos, reticleR, reticleCol, 28, 1.6f);
            }

            if (vpHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && tool_ != Tool::Camera) {
                if (tool_ == Tool::Eyedropper) {
                    PickColorAtUv(hit.u, hit.v);
                } else if (tool_ == Tool::Fill) {
                    FloodFillAtUv(hit.u, hit.v, context);
                } else if (tool_ == Tool::Sticker) {
                    StampStickerAtUv(hit.u, hit.v, context);
                } else {
                    BeginStroke();
                    painting3D_ = true;
                }
            }

            if (painting3D_ && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                int dMinX = texSize_;
                int dMinY = texSize_;
                int dMaxX = 0;
                int dMaxY = 0;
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

    if (painting3D_ && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        CommitStroke();
    }

    // Bottom floating pill toolbar
    Surface(barRect, SurfaceLevel::Raised);
    ImRect barInner = Inset(barRect, barPad);
    ButtonOptions wOpts = chipOpts;
    wOpts.selected = showWheels_;
    if (Button("##vpWheels", TakeLeft(barInner, wWheels), Tr("Wheels"), wOpts)) {
        showWheels_ = !showWheels_;
    }
    barInner.Min.x += barPad;
    ButtonOptions gOpts = chipOpts;
    gOpts.selected = showGrid_;
    if (Button("##vpGrid", TakeLeft(barInner, wGrid), Tr("Grid"), gOpts)) {
        showGrid_ = !showGrid_;
    }
    barInner.Min.x += barPad;
    ButtonOptions aOpts = chipOpts;
    aOpts.selected = autoRotate_;
    if (Button("##vpSpin", TakeLeft(barInner, wAuto), Tr("Spin"), aOpts)) {
        autoRotate_ = !autoRotate_;
    }
    barInner.Min.x += barPad;
    if (Button("##vpReset", barInner, Tr("Reset"), chipOpts)) {
        yaw_ = 0.65f;
        pitch_ = 0.28f;
        distance_ = 3.15f;
    }
}

void DecalStudioPage::DrawRightPanel(const ImRect& bounds, const PageContext& context) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();

    Surface(bounds, SurfaceLevel::Raised);
    ImRect inner = Inset(bounds, m.md);
    ImGui::SetCursorScreenPos(inner.Min);
    if (!BeginScrollArea("##studioRightScroll", inner.GetSize())) {
        EndScrollArea();
        return;
    }

    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float colW = (std::max)(80.0f, inner.GetWidth() - m.sm);
    ImRect area(origin.x, origin.y, origin.x + colW, origin.y + 1.0e5f);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    auto overline = [&](const char* text) {
        draw::Text(dl, type::Role::Overline, area.Min, c.textTertiary, text);
        SkipTop(area, type::LineHeight(type::Role::Overline) + m.xs);
    };

    // 2D UV Map Preview + Direct Painting
    {
        ImRect hdr = TakeTop(area, (std::max)(type::LineHeight(type::Role::Overline),
                                            ButtonHeight(ButtonSize::Small)));
        ButtonOptions wireOpts;
        wireOpts.variant = ButtonVariant::Secondary;
        wireOpts.size = ButtonSize::Small;
        wireOpts.selected = showUvWireframe_;
        const float wireW = ButtonWidth("UV", wireOpts);
        ButtonOptions tplOpts;
        tplOpts.variant = ButtonVariant::Secondary;
        tplOpts.size = ButtonSize::Small;
        tplOpts.disabled = !hasLoadedCar_;
        const float tplW = ButtonWidth(Tr("UV Guide"), tplOpts);

        if (Button("##uvGuideBtn", TakeRight(hdr, tplW), Tr("UV Guide"), tplOpts)) {
            StampUvGuideLayer(context);
        }
        hdr.Max.x -= m.xs;
        if (Button("##uvWireBtn", TakeRight(hdr, wireW), "UV", wireOpts)) {
            showUvWireframe_ = !showUvWireframe_;
        }
        draw::TextIn(dl, type::Role::Overline, hdr, c.textTertiary, Tr("2D UV CANVAS"),
                     draw::Align::Left);
        SkipTop(area, m.xs);
    }

    const float uvSize = std::floor(colW);
    ImRect uvBox = TakeTop(area, uvSize);
    Surface(uvBox, SurfaceLevel::Inset);
    ImRect uvRect = Inset(uvBox, m.borderWidth);
    const ImTextureID paintId = viewport_.PaintTextureId();
    if (paintId != 0 && paintId != ImTextureID_Invalid) {
        dl->AddImageRounded(paintId, uvRect.Min, uvRect.Max, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
                            IM_COL32_WHITE, (std::max)(0.0f, m.radiusMd - m.borderWidth));
    }

    if (showUvWireframe_ && viewport_.HasCar()) {
        dl->PushClipRect(uvRect.Min, uvRect.Max, true);
        const ImU32 wireCol = theme::WithAlpha(c.accent, 0.34f);
        const auto& model = viewport_.CarModel();
        for (int pIdx : viewport_.PaintPrimitiveIndices()) {
            if (pIdx < 0 || pIdx >= static_cast<int>(model.primitives.size())) continue;
            const auto& prim = model.primitives[static_cast<size_t>(pIdx)];
            const size_t triStep = prim.indices.size() > 24000 ? 6 : 3;
            for (size_t i = 0; i + 2 < prim.indices.size(); i += triStep) {
                const auto& v0 = prim.vertices[prim.indices[i + 0]];
                const auto& v1 = prim.vertices[prim.indices[i + 1]];
                const auto& v2 = prim.vertices[prim.indices[i + 2]];
                DrawUvTriangleLine(dl, uvRect, v0.u, v0.v, v1.u, v1.v, wireCol);
                DrawUvTriangleLine(dl, uvRect, v1.u, v1.v, v2.u, v2.v, wireCol);
                DrawUvTriangleLine(dl, uvRect, v2.u, v2.v, v0.u, v0.v, wireCol);
            }
        }
        dl->PopClipRect();
    }

    // Synced UV cursor indicator (from either 3D or 2D hover)
    if (hoveredUvValid_) {
        const ImVec2 pt(uvRect.Min.x + hoveredU_ * uvRect.GetWidth(),
                        uvRect.Min.y + hoveredV_ * uvRect.GetHeight());
        dl->AddCircle(pt, std::round(4.5f * scale), c.accent, 16, 1.6f);
    }

    // 2D direct painting interaction
    const Interaction uvInter = Interactive("##studioUv2dCanvas", uvRect);
    const ImGuiIO& io = ImGui::GetIO();
    if (uvInter.hovered && hasLoadedCar_ && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
        const float u =
            std::clamp((io.MousePos.x - uvRect.Min.x) / (std::max)(1.0f, uvRect.GetWidth()), 0.0f,
                       1.0f);
        const float v =
            std::clamp((io.MousePos.y - uvRect.Min.y) / (std::max)(1.0f, uvRect.GetHeight()), 0.0f,
                       1.0f);
        hoveredUvValid_ = true;
        hoveredU_ = u;
        hoveredV_ = v;

        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            if (tool_ == Tool::Eyedropper) {
                PickColorAtUv(u, v);
            } else if (tool_ == Tool::Fill) {
                FloodFillAtUv(u, v, context);
            } else if (tool_ == Tool::Sticker) {
                StampStickerAtUv(u, v, context);
            } else if (tool_ == Tool::Brush || tool_ == Tool::Eraser) {
                BeginStroke();
                painting2D_ = true;
            }
        }
    }

    if (painting2D_) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            CommitStroke();
        } else {
            const float u =
                std::clamp((io.MousePos.x - uvRect.Min.x) / (std::max)(1.0f, uvRect.GetWidth()),
                           0.0f, 1.0f);
            const float v =
                std::clamp((io.MousePos.y - uvRect.Min.y) / (std::max)(1.0f, uvRect.GetHeight()),
                           0.0f, 1.0f);
            hoveredUvValid_ = true;
            hoveredU_ = u;
            hoveredV_ = v;
            int dMinX = texSize_;
            int dMinY = texSize_;
            int dMaxX = 0;
            int dMaxY = 0;
            StampBrushAtUv(u, v, dMinX, dMinY, dMaxX, dMaxY);
            if (dMinX < dMaxX && dMinY < dMaxY) {
                CompositeRect(dMinX, dMinY, dMaxX, dMaxY);
                UploadDirtyComposite(context, dMinX, dMinY, dMaxX, dMaxY);
            }
        }
    }

    SkipTop(area, m.md);
    draw::HDivider(dl, area.Min.x, area.Min.x + colW, area.Min.y, c.borderSubtle);
    SkipTop(area, m.md);

    // Layer stack header
    {
        const float bh = ButtonHeight(ButtonSize::Small);
        ImRect lhdr = TakeTop(area, (std::max)(type::LineHeight(type::Role::Overline), bh));
        ButtonOptions addOpts;
        addOpts.variant = ButtonVariant::Subtle;
        addOpts.size = ButtonSize::Small;
        addOpts.leadingIcon = icons::Icon::Plus;
        const float addW = ButtonWidth(Tr("Layer"), addOpts);

        IconButtonOptions clearOpts;
        clearOpts.variant = ButtonVariant::Ghost;
        clearOpts.size = ButtonSize::Small;
        clearOpts.tooltip = Tr("Clear layer");

        IconButtonOptions delOpts;
        delOpts.variant = ButtonVariant::Ghost;
        delOpts.size = ButtonSize::Small;
        delOpts.disabled = layers_.size() <= 1;
        delOpts.tooltip = Tr("Delete layer");

        const float iconSz = IconButtonSize(ButtonSize::Small);
        if (IconButton("##delLayerBtn", TakeRight(lhdr, iconSz), icons::Icon::Trash, delOpts)) {
            DeleteActiveLayer(context);
        }
        lhdr.Max.x -= m.xxs;
        if (IconButton("##clearLayerBtn", TakeRight(lhdr, iconSz), icons::Icon::Refresh,
                       clearOpts)) {
            ClearActiveLayer(context);
        }
        lhdr.Max.x -= m.xs;
        if (Button("##addLayerBtn", TakeRight(lhdr, addW), Tr("Layer"), addOpts)) {
            AddLayer();
        }
        draw::TextIn(dl, type::Role::Overline, lhdr, c.textTertiary, Tr("LAYERS"),
                     draw::Align::Left);
        SkipTop(area, m.xs);
    }

    // Layer rows (drawn top-most layer first)
    const float rowH = std::round(36.0f * scale);
    int moveFrom = -1;
    int moveTo = -1;
    for (int i = static_cast<int>(layers_.size()) - 1; i >= 0; --i) {
        auto& layer = layers_[static_cast<size_t>(i)];
        ImRect row = TakeTop(area, rowH);
        const bool isActive = (i == activeLayer_);
        draw::Panel(dl, row, isActive ? theme::WithAlpha(c.accent, 0.14f) : c.surfaceInset,
                    isActive ? c.accent : c.borderSubtle, m.radiusSm);

        ImRect rowInner = Inset(row, m.xs, 0.0f);
        const float cbSz = CheckboxSize();
        ImRect cbBox = TakeLeft(rowInner, cbSz);
        const std::string cbId = "##layerVis" + std::to_string(i);
        if (Checkbox(cbId.c_str(), cbBox, layer.visible)) {
            CompositeRect(0, 0, texSize_, texSize_);
            UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
        }
        rowInner.Min.x += m.xs;

        const float moveBtnW = IconButtonSize(ButtonSize::Small);
        IconButtonOptions mvOpts;
        mvOpts.variant = ButtonVariant::Ghost;
        mvOpts.size = ButtonSize::Small;
        mvOpts.disabled = (i == 0);
        mvOpts.tooltip = Tr("Move down");
        const std::string dnId = "##layerDn" + std::to_string(i);
        if (IconButton(dnId.c_str(), TakeRight(rowInner, moveBtnW), icons::Icon::ChevronDown,
                       mvOpts)) {
            moveFrom = i;
            moveTo = i - 1;
        }
        mvOpts.disabled = (i + 1 >= static_cast<int>(layers_.size()));
        mvOpts.tooltip = Tr("Move up");
        const std::string upId = "##layerUp" + std::to_string(i);
        if (IconButton(upId.c_str(), TakeRight(rowInner, moveBtnW), icons::Icon::ChevronUp,
                       mvOpts)) {
            moveFrom = i;
            moveTo = i + 1;
        }

        const std::string selId = "##layerSel" + std::to_string(i);
        if (Interactive(selId.c_str(), rowInner)) {
            activeLayer_ = i;
        }
        draw::TextIn(dl, isActive ? type::Role::BodyStrong : type::Role::Body, rowInner,
                     c.textPrimary, layer.name.c_str(), draw::Align::Left);
        SkipTop(area, m.xs);
    }

    if (moveFrom >= 0 && moveTo >= 0 && moveFrom < static_cast<int>(layers_.size()) &&
        moveTo < static_cast<int>(layers_.size())) {
        std::swap(layers_[static_cast<size_t>(moveFrom)], layers_[static_cast<size_t>(moveTo)]);
        if (activeLayer_ == moveFrom) activeLayer_ = moveTo;
        else if (activeLayer_ == moveTo) activeLayer_ = moveFrom;
        CompositeRect(0, 0, texSize_, texSize_);
        UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
    }

    // Active layer properties
    if (!layers_.empty() && activeLayer_ >= 0 && activeLayer_ < static_cast<int>(layers_.size())) {
        SkipTop(area, m.xs);
        auto& active = layers_[static_cast<size_t>(activeLayer_)];
        TextFieldOptions nameOpts;
        nameOpts.placeholder = Tr("Layer name");
        nameOpts.maxLength = 40;
        TextField("##layerNameField", TakeTop(area, SearchFieldHeight()), active.name, nameOpts);
        SkipTop(area, m.xs);

        const std::vector<std::string> blendLabels = {
            Tr("Normal"), Tr("Multiply"), Tr("Screen"), Tr("Overlay"),
        };
        const int prevBlend = active.blendMode;
        if (Dropdown("##layerBlendDrop", TakeTop(area, DropdownHeight()), blendLabels,
                     active.blendMode) &&
            active.blendMode != prevBlend) {
            CompositeRect(0, 0, texSize_, texSize_);
            UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
        }
        SkipTop(area, m.xs);
        draw::Text(dl, type::Role::Caption, area.Min, c.textSecondary, Tr("Layer Opacity"));
        SkipTop(area, type::LineHeight(type::Role::Caption) + m.xxs);
        if (Slider("##layerOpacitySlider", TakeTop(area, SliderHeight()), active.opacity,
                   SliderOptions{0.0f, 1.0f, 0.01f, "%.0f%%", 100.0f})) {
            CompositeRect(0, 0, texSize_, texSize_);
            UploadDirtyComposite(context, 0, 0, texSize_, texSize_);
        }
    }

    SkipTop(area, m.md);
    draw::HDivider(dl, area.Min.x, area.Min.x + colW, area.Min.y, c.borderSubtle);
    SkipTop(area, m.md);

    // Export / pack metadata
    overline(Tr("EXPORT"));
    TextFieldOptions decalNameOpts;
    decalNameOpts.placeholder = Tr("Decal pack name");
    decalNameOpts.maxLength = 64;
    TextField("##studioDecalName", TakeTop(area, SearchFieldHeight()), decalName_, decalNameOpts);
    SkipTop(area, m.xs);
    const char* exportNote =
        Tr("Save adds your decal directly to Custom Textures -> Custom Decals.");
    const float noteH = draw::TextWrappedHeight(type::Role::Caption, colW, exportNote);
    draw::TextWrapped(dl, type::Role::Caption, area.Min, colW, c.textTertiary, exportNote);
    SkipTop(area, noteH + m.xs);

    ReserveTo(area.Min.y + m.lg);
    EndScrollArea();
}

void DecalStudioPage::Draw(const ImRect& content, PageContext& context) {
    EnsureInitialized(context);
    PollAsyncTasks(context);
    HandleKeyboardShortcuts();

    if (!AnyTextFieldActive() && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) &&
        ImGui::GetIO().KeyCtrl) {
        if (ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
            if (ImGui::GetIO().KeyShift) Redo(context);
            else Undo(context);
        } else if (ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
            Redo(context);
        }
    }

    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImRect pageRect = Inset(content, m.xl, m.lg, m.xl, m.lg);

    DrawHeader(pageRect, context);

    const float availW = pageRect.GetWidth();
    const float availH = pageRect.GetHeight();

    if (availW >= std::round(880.0f * scale) && availH >= std::round(360.0f * scale)) {
        const float leftW =
            availW >= std::round(1120.0f * scale) ? std::round(268.0f * scale)
                                                  : std::round(236.0f * scale);
        const float rightW =
            availW >= std::round(1120.0f * scale) ? std::round(284.0f * scale)
                                                  : std::round(248.0f * scale);
        const ImRect leftRect = TakeLeft(pageRect, leftW);
        pageRect.Min.x += m.md;
        const ImRect rightRect = TakeRight(pageRect, rightW);
        pageRect.Max.x -= m.md;
        const ImRect centerRect = pageRect;

        DrawLeftPanel(leftRect, context);
        DrawViewportPanel(centerRect, context);
        DrawRightPanel(rightRect, context);
    } else {
        // Narrow/compact fallback layout stacked vertically
        const float vpH = std::clamp(availH * 0.45f, std::round(240.0f * scale),
                                     std::round(420.0f * scale));
        ImRect topVp = TakeTop(pageRect, vpH);
        SkipTop(pageRect, m.md);
        DrawViewportPanel(topVp, context);

        const float halfW = (std::max)(100.0f, std::floor((pageRect.GetWidth() - m.md) * 0.5f));
        ImRect leftRect = TakeLeft(pageRect, halfW);
        pageRect.Min.x += m.md;
        DrawLeftPanel(leftRect, context);
        DrawRightPanel(pageRect, context);
    }
}

}  // namespace rs::ui
