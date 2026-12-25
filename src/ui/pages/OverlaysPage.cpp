#include "ui/pages/OverlaysPage.h"
#include "ui/pages/ProfilePicturePanel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <windows.h>
#include <commdlg.h>
#include <wincodec.h>
#include <xinput.h>


#include "backend/Types.h"
#include "backend/NativeAvatar.h"
#include "backend/ControllerInput.h"
#include "backend/WorkshopSlots.h"
#include "ui/components/Button.h"
#include "ui/components/Dropdown.h"
#include "ui/components/PageHeader.h"
#include "ui/components/Panel.h"
#include "ui/components/Slider.h"
#include "ui/components/SegmentedControl.h"
#include "ui/components/Tabs.h"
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

// Ball speed reads in a warm orange; MMR uses the app accent.
constexpr ImU32 kSpeedAccent = IM_COL32(255, 138, 79, 255);
constexpr ImU32 kUpColor = IM_COL32(74, 222, 128, 255);

struct ProfilePictureConfig {
    bool enabled = false;
    std::filesystem::path image;
    float scale = 1.0f;
    float displayScale = 1.0f;
    int keyboardScoreboardVk = VK_TAB;
    int controllerScoreboardButton = XINPUT_GAMEPAD_BACK;
};

std::filesystem::path ProfileFolder() {
    wchar_t local[32768]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, static_cast<DWORD>(std::size(local))))
        return {};
    return std::filesystem::path(local) / L"RocketSwapRS" / L"Profiles";
}

std::string Utf8(const std::wstring& value) {
    if (value.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
                                         nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<std::size_t>(std::max(0, size)), '\0');
    if (size > 0) WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
                                      result.data(), size, nullptr, nullptr);
    return result;
}

ProfilePictureConfig LoadProfilePicture() {
    ProfilePictureConfig config;
    const auto native = backend::LoadNativeAvatar();
    config.enabled = native.enabled; config.image = native.image;
    std::ifstream in(ProfileFolder() / L"interface.tsv", std::ios::binary);
    if (!in) in.open(ProfileFolder() / L"avatar.tsv", std::ios::binary);
    std::string line;
    if (!std::getline(in, line)) return config;
    std::vector<std::string> fields;
    std::size_t offset = 0;
    while (true) {
        const std::size_t tab = line.find('\t', offset);
        fields.push_back(line.substr(offset, tab == std::string::npos ? tab : tab - offset));
        if (tab == std::string::npos) break;
        offset = tab + 1;
    }
    if (fields.size() < 3) return config;
    if (fields.size() >= 4) {
        try { config.scale = std::clamp(std::stof(fields[3]), 0.5f, 1.0f); } catch (...) {}
    }
    if (fields.size() >= 7) {
        try { config.displayScale = std::clamp(std::stof(fields[6]), 0.9f, 1.0f); } catch (...) {}
    }
    if (fields.size() >= 8) {
        try { config.keyboardScoreboardVk = std::clamp(std::stoi(fields[7]), 1, 255); } catch (...) {}
    }
    if (fields.size() >= 9) {
        try {
            const int button = std::stoi(fields[8]);
            if (button > 0 && button <= 0xffff) config.controllerScoreboardButton = button;
        } catch (...) {}
    }
    if (fields.size() < 7 && std::abs(config.scale - 0.75f) < 0.001f) config.scale = 1.0f;
    return config;
}

bool SaveProfilePicture(const ProfilePictureConfig& config, std::string& error) {
    const auto folder = ProfileFolder();
    if (folder.empty()) { error = "Local app-data folder is unavailable."; return false; }
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    if (ec) { error = "Could not create the local profile-picture folder."; return false; }
    const auto temporary = folder / L"interface.tsv.tmp";
    const auto saved = folder / L"interface.tsv";
    std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
    out << "0\tlocal\t\t" << config.scale << "\t1\t1\t" << config.displayScale << '\t'
        << config.keyboardScoreboardVk << '\t' << config.controllerScoreboardButton << '\n';
    out.close();
    if (!out || !MoveFileExW(temporary.c_str(), saved.c_str(),
                            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::filesystem::remove(temporary, ec);
        error = "Could not save the local profile-picture settings. Your previous picture was kept.";
        return false;
    }
    return backend::SaveNativeAvatar({config.enabled, config.image}, error);
}

bool ChooseProfilePicture(ProfilePictureConfig& config, std::string& error) {
    wchar_t selected[32768]{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = GetActiveWindow();
    dialog.lpstrFile = selected;
    dialog.nMaxFile = static_cast<DWORD>(std::size(selected));
    dialog.lpstrFilter = L"Profile pictures (*.png;*.jpg;*.jpeg;*.webp)\0*.png;*.jpg;*.jpeg;*.webp\0All files\0*.*\0";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&dialog)) return false;
    const std::filesystem::path source(selected);
    std::wstring extension = source.extension().wstring();
    std::transform(extension.begin(), extension.end(), extension.begin(), ::towlower);
    if (extension != L".png" && extension != L".jpg" && extension != L".jpeg" &&
        extension != L".webp") {
        error = "Choose a PNG, JPG, or WebP image.";
        return false;
    }
    const auto folder = ProfileFolder();
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    const HRESULT comStatus = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    const bool readable = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr,
        CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(factory->CreateDecoderFromFilename(source.c_str(), nullptr, GENERIC_READ,
            WICDecodeMetadataCacheOnLoad, &decoder)) && SUCCEEDED(decoder->GetFrame(0, &frame));
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (factory) factory->Release();
    if (SUCCEEDED(comStatus)) CoUninitialize();
    if (!readable) {
        error = "Windows could not decode this image. Export it as PNG or JPG and upload it again. [RS-P01]";
        return false;
    }
    const auto oldImage = config.image;
    const auto destination = folder /
        (L"profile-picture-" + std::to_wstring(GetTickCount64()) + extension);
    std::filesystem::copy_file(source, destination,
                               std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) { error = "Could not copy the selected image into RocketSwap."; return false; }
    auto updated = config;
    updated.image = destination;
    updated.enabled = true;
    if (!SaveProfilePicture(updated, error)) {
        std::filesystem::remove(destination, ec);
        return false;
    }
    config = updated;
    if (!oldImage.empty() && oldImage != destination && oldImage.parent_path() == folder)
        std::filesystem::remove(oldImage, ec);
    return true;
}

float ProfileCardHeight() {
    const theme::Metrics& m = theme::M();
    return m.lg * 2.f + 40.f * theme::Active().scale() + m.md + 96.f * theme::Active().scale();
}

std::string KeyLabel(int vk) {
    switch (vk) {
        case VK_LBUTTON: return "Mouse 1";
        case VK_RBUTTON: return "Mouse 2";
        case VK_MBUTTON: return "Mouse 3";
        case VK_XBUTTON1: return "Mouse 4";
        case VK_XBUTTON2: return "Mouse 5";
        case VK_TAB: return "Tab";
        case VK_ESCAPE: return "Escape";
        case VK_SPACE: return "Space";
        case VK_SHIFT: return "Shift";
        case VK_CONTROL: return "Ctrl";
        case VK_MENU: return "Alt";
        default: break;
    }
    const UINT scan = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
    wchar_t name[64]{};
    if (scan != 0 && GetKeyNameTextW(static_cast<LONG>(scan << 16), name,
                                     static_cast<int>(std::size(name))) > 0)
        return Utf8(name);
    return "Key " + std::to_string(vk);
}

std::string ControllerButtonLabel(int button) {
    if (button >= 0x400 && button < 0x420) return "Gamepad button " + std::to_string(button - 0x400 + 1);
    if (button == 0x500) return "Left trigger";
    if (button == 0x501) return "Right trigger";
    switch (button) {
        case XINPUT_GAMEPAD_DPAD_UP: return "D-pad up";
        case XINPUT_GAMEPAD_DPAD_DOWN: return "D-pad down";
        case XINPUT_GAMEPAD_DPAD_LEFT: return "D-pad left";
        case XINPUT_GAMEPAD_DPAD_RIGHT: return "D-pad right";
        case XINPUT_GAMEPAD_START: return "Menu / Start";
        case XINPUT_GAMEPAD_BACK: return "View / Back";
        case XINPUT_GAMEPAD_LEFT_THUMB: return "Left stick";
        case XINPUT_GAMEPAD_RIGHT_THUMB: return "Right stick";
        case XINPUT_GAMEPAD_LEFT_SHOULDER: return "Left bumper";
        case XINPUT_GAMEPAD_RIGHT_SHOULDER: return "Right bumper";
        case XINPUT_GAMEPAD_A: return "A";
        case XINPUT_GAMEPAD_B: return "B";
        case XINPUT_GAMEPAD_X: return "X";
        case XINPUT_GAMEPAD_Y: return "Y";
        default: return "Controller button";
    }
}

void DrawProfilePictureCard(const ImRect& card, PageContext& context) {
    const auto& c = theme::C();
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ProfilePictureConfig config = LoadProfilePicture();
    Surface(card);
    ImRect body = Inset(card, m.xl, m.lg);
    ImRect header = TakeTop(body, std::round(40.0f * scale));
    bool enabled = config.enabled;
    if (Toggle("##profilePictureEnabled", RightCenter(header, ToggleSize()), enabled)) {
        if (config.image.empty()) {
            PushToast(ToastTone::Error, "Custom profile picture", "Upload an image first.");
        } else {
            config.enabled = enabled;
            std::string error;
            if (!SaveProfilePicture(config, error))
                PushToast(ToastTone::Error, "Custom profile picture", error.c_str());
        }
    }
    ImRect title(header.Min.x, header.Min.y, header.Max.x - ToggleSize().x - m.xl,
                 header.Max.y);
    draw::TextIn(dl, type::Role::CardTitle,
                  ImRect(title.Min.x, title.Min.y, title.Max.x, title.GetCenter().y),
                  c.textPrimary, "Profile picture", draw::Align::Left);
    draw::TextIn(dl, type::Role::Caption,
                 ImRect(title.Min.x, title.GetCenter().y, title.Max.x, title.Max.y),
                  c.textTertiary, "Restart through RocketSwap to apply.",
                  draw::Align::Left);
    SkipTop(body, m.md);

    const ImRect avatarPanel = TakeTop(body, std::round(96.0f * scale));
    const float previewSide = std::round(80.0f * scale);
    const ImRect preview(avatarPanel.Min.x,
                         avatarPanel.GetCenter().y - previewSide * 0.5f,
                         avatarPanel.Min.x + previewSide,
                         avatarPanel.GetCenter().y + previewSide * 0.5f);
    draw::Rect(dl, preview, c.surfaceRaised, m.radiusSm);
    if (!config.image.empty() && context.textures) {
        const auto texture = context.textures->Get(Utf8(config.image.wstring()));
        if (texture.valid()) draw::ImageCover(dl, texture.id, texture.size, preview, m.radiusSm);
        else icons::DrawCentered(dl, icons::Icon::User, preview.GetCenter(), m.iconLg, c.textDisabled);
    } else {
        icons::DrawCentered(dl, icons::Icon::User, preview.GetCenter(), m.iconLg, c.textDisabled);
    }
    draw::RectOutline(dl, preview, c.borderSubtle, m.radiusSm, 1.0f);

    ImRect panelMain(preview.Max.x + m.xl, preview.Min.y,
                     avatarPanel.Max.x, preview.Max.y);
    ButtonOptions upload; upload.variant = ButtonVariant::Secondary;
    const char* uploadText = config.image.empty() ? "Choose image" : "Change image";
    const float uploadW = ButtonWidth(uploadText, upload);
    const float uploadY = panelMain.GetCenter().y - ButtonHeight(upload.size) * .5f;
    ImRect uploadBox(panelMain.Min.x, uploadY,
                     panelMain.Min.x + uploadW, uploadY + ButtonHeight(upload.size));
    if (Button("##uploadProfilePicture", uploadBox, uploadText, upload)) {
        std::string error;
        if (ChooseProfilePicture(config, error))
            PushToast(ToastTone::Success, "Avatars", "Picture saved. Restart Rocket League through RocketSwap to apply it.");
        else if (!error.empty()) PushToast(ToastTone::Error, "Avatars", error.c_str());
    }
    if (!config.image.empty()) {
        ButtonOptions remove; remove.variant = ButtonVariant::Ghost;
        const float removeW = ButtonWidth("Remove", remove);
        ImRect removeBox(uploadBox.Max.x + m.sm, uploadBox.Min.y,
                         uploadBox.Max.x + m.sm + removeW, uploadBox.Max.y);
        if (Button("##removeProfilePicture", removeBox, "Remove", remove)) {
            const auto oldImage = config.image;
            config.enabled = false;
            config.image.clear();
            std::string error;
            if (SaveProfilePicture(config, error)) {
                std::error_code ec;
                if (oldImage.parent_path() == ProfileFolder()) std::filesystem::remove(oldImage, ec);
                PushToast(ToastTone::Success, "Avatars", "Picture removed. Restart Rocket League to restore the default.");
            } else PushToast(ToastTone::Error, "Avatars", error.c_str());
        }
    }

}

// Intrinsic overlay footprint at scale 1.0 in reference (1080p) pixels — the
// same proportions the in-game window uses, so the preview reads true.
ImVec2 OverlayBaseSize(backend::OverlayKind kind) {
    if (kind == backend::OverlayKind::MagicRank || kind == backend::OverlayKind::PeakMmr)
        return ImVec2(76.0f, 76.0f);
    return kind == backend::OverlayKind::BallSpeed ? ImVec2(160.0f, 70.0f)
         : kind == backend::OverlayKind::Mmr ? ImVec2(292.0f, 138.0f)
                                             : ImVec2(304.0f, 84.0f);
}

float ScreenHeightFor(float cardWidth) {
    const theme::Metrics& m = theme::M();
    return std::min(std::round(190.0f * theme::Active().scale()),
                    std::round((cardWidth - 2.0f * m.xl) * 9.0f / 16.0f));
}

// Compact height for the simple settings rows below; kept in lockstep with
// DrawOverlayCard.
float CardHeight(backend::OverlayKind kind, float cardWidth) {
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    const float headerH = std::round(40.0f * scale);
    (void)cardWidth;
    const float rows = kind == backend::OverlayKind::PeakMmr ? 5.0f : 4.0f;
    return m.lg + headerH + m.md + rows * m.rowHeight + m.lg;
}

// A faint pitch, drawn behind the overlay previews so their positioning reads.
void DrawMockScreen(ImDrawList* dl, const ImRect& screen) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    draw::Rect(dl, screen, c.canvasDeep, m.radiusMd);
    draw::RectOutline(dl, screen, c.borderSubtle, m.radiusMd);
    const ImU32 pitch = theme::WithAlpha(c.textDisabled, 0.16f);
    dl->PushClipRect(screen.Min, screen.Max, true);
    dl->AddLine(ImVec2(screen.GetCenter().x, screen.Min.y + m.lg),
                ImVec2(screen.GetCenter().x, screen.Max.y - m.lg), pitch, 1.0f);
    dl->AddCircle(screen.GetCenter(), screen.GetHeight() * 0.2f, pitch, 40, 1.0f);
    draw::RectOutline(dl, Inset(screen, m.lg), pitch, m.radiusSm);
    dl->PopClipRect();
}

// ---- boxless overlay previews (mirror the HTML overlays) -------------------

void DrawMmrPreview(ImDrawList* dl, const ImRect& r, float alpha) {
    const theme::Palette& c = theme::C();
    const float scale = theme::Active().scale();
    const ImU32 primary = theme::WithAlpha(c.textPrimary, alpha);
    const ImU32 secondary = theme::WithAlpha(c.textSecondary, alpha * 0.95f);
    const ImU32 accent = theme::WithAlpha(c.accent, alpha);
    const ImU32 up = theme::WithAlpha(kUpColor, alpha);

    // Rank diamond.
    const float d = std::min(r.GetHeight() * 0.66f, 36.0f * scale);
    const ImVec2 cen(r.Min.x + d * 0.5f, r.GetCenter().y);
    const ImVec2 t(cen.x, cen.y - d * 0.5f), rt(cen.x + d * 0.5f, cen.y), b(cen.x, cen.y + d * 0.5f),
        lf(cen.x - d * 0.5f, cen.y);
    dl->AddQuadFilled(t, rt, b, lf, theme::WithAlpha(c.accent, alpha * 0.18f));
    dl->AddQuad(t, rt, b, lf, accent, 1.5f);
    const float im = d * 0.5f;
    dl->AddQuad(ImVec2(cen.x, cen.y - im * 0.5f), ImVec2(cen.x + im * 0.5f, cen.y),
                ImVec2(cen.x, cen.y + im * 0.5f), ImVec2(cen.x - im * 0.5f, cen.y), accent, 1.2f);

    const float tx = cen.x + d * 0.5f + 10.0f * scale;
    ImRect line1(tx, r.Min.y, r.Max.x, r.GetCenter().y);
    ImRect line2(tx, r.GetCenter().y, r.Max.x, r.Max.y);
    draw::TextIn(dl, type::Role::BodyStrong, line1, primary, "Champion I - Div II", draw::Align::Left);
    draw::TextIn(dl, type::Role::Caption, line2, secondary, "1123 MMR    -    2v2", draw::Align::Left);
    draw::TextIn(dl, type::Role::BodyStrong, line2, up, "+8", draw::Align::Right);
}

void DrawBallSpeedPreview(ImDrawList* dl, const ImRect& r, float alpha) {
    const theme::Palette& c = theme::C();
    const float scale = theme::Active().scale();
    const ImU32 primary = theme::WithAlpha(c.textPrimary, alpha);
    const ImU32 accent = theme::WithAlpha(kSpeedAccent, alpha);
    const char* num = "72";
    const char* unit = "km/h";
    const ImVec2 ns = draw::TextSize(type::Role::Numeric, num);
    const ImVec2 us = draw::TextSize(type::Role::Label, unit);
    const float gap = 6.0f * scale;
    const float sx = r.GetCenter().x - (ns.x + gap + us.x) * 0.5f;
    const float top = r.GetCenter().y - ns.y * 0.5f;
    draw::Text(dl, type::Role::Numeric, ImVec2(sx, top), primary, num);
    draw::Text(dl, type::Role::Label,
               ImVec2(sx + ns.x + gap, top + ns.y - us.y - 2.0f * scale), accent, unit);
}

void DrawMagicRankPreview(ImDrawList* dl, const ImRect& r, float alpha) {
    const theme::Palette& c = theme::C();
    const ImVec2 center = r.GetCenter();
    const float side = std::min(r.GetWidth(), r.GetHeight()) * 0.84f;
    const float half = side * 0.5f;
    const ImU32 edge = theme::WithAlpha(IM_COL32(113, 184, 255, 255), alpha);
    const ImU32 fill = theme::WithAlpha(IM_COL32(18, 35, 61, 255), alpha * 0.94f);
    const ImVec2 points[] = {
        {center.x, center.y - half}, {center.x + half * 0.76f, center.y - half * 0.56f},
        {center.x + half * 0.62f, center.y + half * 0.52f}, {center.x, center.y + half},
        {center.x - half * 0.62f, center.y + half * 0.52f},
        {center.x - half * 0.76f, center.y - half * 0.56f},
    };
    dl->AddConvexPolyFilled(points, 6, fill);
    dl->AddPolyline(points, 6, edge, 1.6f, ImDrawFlags_Closed);
    draw::TextIn(dl, type::Role::BodyStrong,
                 ImRect(center.x - half, center.y - half, center.x + half, center.y + half),
                 theme::WithAlpha(c.textPrimary, alpha), "C1", draw::Align::Center);
    const float barX = center.x + half * 0.88f;
    for (int i = 0; i < 4; ++i) {
        const ImRect bar(barX, center.y - 13.0f + i * 8.0f, barX + 9.0f,
                         center.y - 10.0f + i * 8.0f);
        draw::Rect(dl, bar, i >= 2 ? edge : theme::WithAlpha(c.textDisabled, alpha * 0.7f), 1.0f);
    }
}

}  // namespace

void OverlaysPage::DrawOverlayCard(const ImRect& card, backend::OverlayConfig& overlay, int index) {
    const theme::Palette& c = theme::C();
    const theme::Metrics& m = theme::M();
    const float scale = theme::Active().scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    Surface(card);
    ImRect body = Inset(card, m.xl, m.lg);

    // Keep each overlay to one calm settings row. The in-game HUD itself is
    // the preview; this page is only for the controls that shape it.
    ImRect header = TakeTop(body, std::round(40.0f * scale));
    // Keep the switch in the header so each overlay can be disabled without
    // affecting the other overlay windows. Reserve its width before laying out
    // the title so long names/subtitles never run underneath the control.
    bool enabled = overlay.enabled;
    char enabledId[48];
    std::snprintf(enabledId, sizeof(enabledId), "##overlayEnabled%d", index);
    if (Toggle(enabledId, header, enabled)) overlay.enabled = enabled;
    const ImVec2 toggleSize = ToggleSize();
    ImRect nameCol(header.Min.x, header.Min.y,
                   header.Max.x - toggleSize.x - m.xl, header.Max.y);
    const float nameH = type::LineHeight(type::Role::CardTitle);
    const float subH = type::LineHeight(type::Role::Caption);
    float ny = std::round(header.GetCenter().y - (nameH + subH) * 0.5f);
    draw::TextIn(dl, type::Role::CardTitle, ImRect(nameCol.Min.x, ny, nameCol.Max.x, ny + nameH),
                 c.textPrimary, overlay.name.c_str(), draw::Align::Left, false);
    draw::TextIn(dl, type::Role::Caption,
                 ImRect(nameCol.Min.x, ny + nameH, nameCol.Max.x, ny + nameH + subH), c.textTertiary,
                 overlay.summary.c_str(), draw::Align::Left);

    SkipTop(body, m.md);
    // --- inline controls ----------------------------------------------------
    const float controlW = std::min(body.GetWidth()*0.43f,std::round(300.0f * scale));
    ImRect row = TakeTop(body, m.rowHeight);
    const bool nativeNameplate = overlay.kind == backend::OverlayKind::PeakMmr;
    if (nativeNameplate) {
        const float dropdownWidth = std::round(230.0f * scale);
        Dropdown("##nameplateMode", ListRow(row, "Show beside names",
                 "Peak is the highest MMR seen by RocketSwap", dropdownWidth),
                 {"Current MMR", "Highest seen MMR", "Current + highest seen"}, overlay.nameplateMode);
        row = TakeTop(body, m.rowHeight);
        Dropdown("##nameplatePeakScope", ListRow(row, "Peak source",
                 "Use this playlist or the highest seen in any ranked playlist",
                 dropdownWidth), {"Match playlist", "All ranked playlists"},
                 overlay.nameplatePeakScope);
        SliderOptions mmrOpacity;
        mmrOpacity.min = 0.2f; mmrOpacity.max = 1.0f; mmrOpacity.step = 0.05f;
        mmrOpacity.format = "%.0f%%"; mmrOpacity.displayScale = 100.0f;
        row = TakeTop(body, m.rowHeight);
        Slider("##scoreboardMmrOpacity", ListRow(row, "Opacity", nullptr, controlW),
               overlay.opacity, mmrOpacity);
        SliderOptions mmrSize;
        mmrSize.min = 0.6f; mmrSize.max = 1.8f; mmrSize.step = 0.05f;
        mmrSize.format = "%.2fx";
        row = TakeTop(body, m.rowHeight);
        Slider("##scoreboardMmrSize", ListRow(row, "Size", nullptr, controlW),
               overlay.scale, mmrSize);
        row = TakeTop(body, m.rowHeight);
        draw::TextIn(dl, type::Role::Caption, row, c.textTertiary,
                     "Highest seen starts when RocketSwap first checks a player's rating.");
        return;
    }
    SliderOptions opacity;
    opacity.min = 0.2f;
    opacity.max = 1.0f;
    opacity.step = 0.05f;
    opacity.format = "%.0f%%";
    opacity.displayScale = 100.0f;
    opacity.disabled = nativeNameplate;
    char opId[48];
    std::snprintf(opId, sizeof(opId), "##ovOpacity%d", index);
    Slider(opId, ListRow(row, "Opacity", nativeNameplate ? "Uses Rocket League's text styling" : nullptr, controlW), overlay.opacity, opacity);

    row = TakeTop(body, m.rowHeight);
    SliderOptions size;
    size.min = 0.6f;
    size.max = 1.8f;
    size.step = 0.05f;
    size.format = "%.2fx";
    size.displayScale = 1.0f;
    size.disabled = nativeNameplate;
    char scId[48];
    std::snprintf(scId, sizeof(scId), "##ovScale%d", index);
    Slider(scId, ListRow(row, "Size", nativeNameplate ? "Fits the native player-name field" : nullptr, controlW), overlay.scale, size);

    const bool fixedPlacement = overlay.kind == backend::OverlayKind::MagicRank ||
                                overlay.kind == backend::OverlayKind::PeakMmr ||
                                overlay.kind == backend::OverlayKind::PlayerPlatforms;
    SliderOptions position;
    position.min = 0.0f;
    position.max = 1.0f;
    position.step = 0.01f;
    position.format = "%.0f%%";
    position.displayScale = 100.0f;
    position.disabled = fixedPlacement;

    row = TakeTop(body, m.rowHeight);
    char xId[48];
    std::snprintf(xId, sizeof(xId), "##ovPosX%d", index);
    Slider(xId, ListRow(row, "Horizontal", fixedPlacement ? "Locked to the native scoreboard" : "Left to right", controlW),
           overlay.posX, position);

    row = TakeTop(body, m.rowHeight);
    char yId[48];
    std::snprintf(yId, sizeof(yId), "##ovPosY%d", index);
    Slider(yId, ListRow(row, "Vertical", fixedPlacement ? "Locked to the native scoreboard" : "Top to bottom", controlW),
           overlay.posY, position);

    (void)index;
}

void DrawProfilePictures(const ImRect& content, PageContext& context) {
    const auto& m = theme::M();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##profilePictureScroll", content.GetSize())) { EndScrollArea(); return; }
    const auto area = MiscToolColumn(content.GetWidth());
    const float height = ProfileCardHeight();
    DrawProfilePictureCard(RectFrom(area.Min, ImVec2(area.GetWidth(), height)), context);
    ReserveSpace(ImVec2(area.GetWidth(), height + m.xl));
    EndScrollArea();
}

void OverlaysPage::DrawWorkshopMenuTab(const ImRect& area, PageContext& context) {
    const theme::Metrics& m = theme::M();
    const theme::Palette& c = theme::C();
    const float uiScale = theme::Active().scale();

    ImGui::SetCursorScreenPos(area.Min);
    if (!BeginScrollArea("##workshopMenuScroll", area.GetSize())) {
        EndScrollArea();
        return;
    }

    ImRect column = PageColumn(area.GetWidth());
    const ImVec2 origin = column.Min;
    const float width = column.GetWidth();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    static bool loaded = false;
    static backend::WorkshopOverlaySettings settings{};
    static bool capturingHotkey = false;
    static ULONGLONG captureAfter = 0;
    if (!loaded) {
        settings = backend::workshop::LoadWorkshopOverlaySettings();
        loaded = true;
    }

    auto saveSettings = [&]() {
        std::string error;
        if (!backend::workshop::SaveWorkshopOverlaySettings(settings, error)) {
            PushToast(ToastTone::Error, "Could not save overlay settings", error);
        }
    };

    const float headingH = SectionHeadingHeight(
        "In-game Workshop menu",
        "Open a floating overlay over Rocket League (Borderless or Windowed) to switch between "
        "pre-installed Workshop maps and launch them in Freeplay.",
        width);
    SectionHeading(TakeTop(column, headingH), "In-game Workshop menu",
                   "Open a floating overlay over Rocket League (Borderless or Windowed) to switch "
                   "between pre-installed Workshop maps and launch them in Freeplay.");
    SkipTop(column, m.lg);

    const float toggleW = ToggleSize().x;
    const float buttonW = 190.0f * uiScale;
    const float sliderW = 220.0f * uiScale;
    const float h1 = ListRowHeight(
        "Allows the Workshop switcher overlay to open over Rocket League.",
        width - toggleW - m.xl * 2.0f);
    const float h2 = ListRowHeight(
        "Press this key while Rocket League is focused to toggle the in-game map menu.",
        width - buttonW - m.xl * 2.0f);
    const float h3 = ListRowHeight(
        "Also toggle the menu from a connected controller with LB + RB + Back.",
        width - toggleW - m.xl * 2.0f);
    const float h4 = ListRowHeight(
        "Background opacity of the floating Workshop card.",
        width - sliderW - m.xl * 2.0f);
    const float cardH = m.lg * 2.0f + h1 + h2 + h3 + h4 + 3.0f;

    const ImRect card = TakeTop(column, cardH);
    Surface(card);
    ImRect inner = Inset(card, m.xl, m.lg);

    {
        ImRect ctrl = ListRow(TakeTop(inner, h1), "Enable in-game Workshop menu",
                              "Allows the Workshop switcher overlay to open over Rocket League.",
                              toggleW);
        if (Toggle("##wsOverlayEnabled", ctrl, settings.enabled)) {
            saveSettings();
        }
    }
    RowDivider(TakeTop(inner, 1.0f));
    {
        const ImRect row = TakeTop(inner, h2);
        const ImRect ctrl = ListRow(
            row, "Overlay hotkey",
            "Press this key while Rocket League is focused to toggle the in-game map menu.",
            buttonW, !settings.enabled, ButtonHeight(ButtonSize::Small));
        const std::string keyName = capturingHotkey
                                        ? "Press a key..."
                                        : backend::workshop::WorkshopHotkeyLabel(settings.toggleVk);
        ButtonOptions btnOpt;
        btnOpt.variant = capturingHotkey ? ButtonVariant::Primary : ButtonVariant::Secondary;
        btnOpt.size = ButtonSize::Small;
        btnOpt.disabled = !settings.enabled;
        if (Button("##wsOverlayHotkey", ctrl, keyName.c_str(), btnOpt)) {
            capturingHotkey = !capturingHotkey;
            captureAfter = GetTickCount64() + 220;
        }
        if (capturingHotkey && GetTickCount64() >= captureAfter) {
            if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) {
                capturingHotkey = false;
            } else {
                for (int vk = 0x08; vk <= 0xFE; ++vk) {
                    if (vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON ||
                        vk == VK_ESCAPE || vk == VK_SHIFT || vk == VK_LSHIFT ||
                        vk == VK_RSHIFT || vk == VK_CONTROL || vk == VK_LCONTROL ||
                        vk == VK_RCONTROL || vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU ||
                        vk == VK_LWIN || vk == VK_RWIN) {
                        continue;
                    }
                    if (GetAsyncKeyState(vk) & 0x8000) {
                        settings.toggleVk = vk;
                        capturingHotkey = false;
                        saveSettings();
                        break;
                    }
                }
            }
        }
    }
    RowDivider(TakeTop(inner, 1.0f));
    {
        ImRect ctrl = ListRow(
            TakeTop(inner, h3), "Controller chord (LB + RB + Back)",
            "Also toggle the menu from a connected controller with LB + RB + Back.", toggleW,
            !settings.enabled);
        if (Toggle("##wsOverlayChord", ctrl, settings.controllerChordEnabled,
                   {.disabled = !settings.enabled})) {
            saveSettings();
        }
    }
    RowDivider(TakeTop(inner, 1.0f));
    {
        ImRect ctrl = ListRow(TakeTop(inner, h4), "Overlay opacity",
                              "Background opacity of the floating Workshop card.", sliderW,
                              !settings.enabled, SliderHeight());
        SliderOptions sliderOpt;
        sliderOpt.min = 0.70f;
        sliderOpt.max = 1.00f;
        sliderOpt.step = 0.01f;
        sliderOpt.displayScale = 100.0f;
        sliderOpt.disabled = !settings.enabled;
        if (Slider("##wsOverlayOpacity", ctrl, settings.opacity, sliderOpt)) {
            saveSettings();
        }
    }

    SkipTop(column, m.lg);
    std::filesystem::path cooked;
    if (context.services.game) {
        const auto status = context.services.game->Status();
        if (!status.installPath.empty()) {
            cooked = std::filesystem::u8path(status.installPath) / L"TAGame" / L"CookedPCConsole";
        }
    }
    const auto slots = backend::workshop::LoadInstalledSlots(cooked);
    const std::string slotSummary =
        std::to_string(slots.size()) +
        (slots.size() == 1 ? " pre-installed map ready in the overlay. "
                           : " pre-installed maps ready in the overlay. ") +
        "Rocket League must use Borderless or Windowed display mode so the overlay can appear on top.";
    const float noteH = draw::TextWrappedHeight(type::Role::Caption, width - m.xl * 2.0f, slotSummary.c_str()) + m.lg * 2.0f;
    const ImRect noteRect = TakeTop(column, noteH);
    Surface(noteRect, SurfaceLevel::Inset);
    draw::TextWrapped(dl, type::Role::Caption, ImVec2(noteRect.Min.x + m.xl, noteRect.Min.y + m.lg),
                      noteRect.GetWidth() - m.xl * 2.0f, c.textSecondary, slotSummary.c_str());

    ReserveSpace(ImVec2(width, (noteRect.Max.y - origin.y) + PageBottomPadding()));
    EndScrollArea();
}

void OverlaysPage::Draw(const ImRect& content, PageContext& context) {
    const theme::Metrics& m = theme::M();

    ImRect area = PageContentRect(content, theme::M().pageWideMaxWidth);
    const float width = area.GetWidth();

    {
        const ImRect header =
            TakeTop(area, PageHeaderHeight(app::PageDescription(app::PageId::Overlays), width));
        PageHeader(header, "Overlays", app::PageDescription(app::PageId::Overlays));
    }

    const std::vector<TabItem> tabs = {{"Match HUD", -1}, {"Input overlay", -1},
                                       {"Interface", -1}, {"Workshop menu", -1}};
    if (context.requestedSection >= 0) selectedTab_ = context.requestedSection;
    Tabs("##overlayCategories", TakeTop(area, TabsHeight()), tabs, selectedTab_);
    SkipTop(area, m.xl);

    area.Max.y = content.Max.y - m.pagePadY;
    if (selectedTab_ == 1) {
        inputOverlay_.DrawEmbedded(area, context);
        return;
    }
    if (selectedTab_ == 3) {
        DrawWorkshopMenuTab(area, context);
        return;
    }
    ImGui::SetCursorScreenPos(area.Min);
    const char* scrollId = selectedTab_ == 2 ? "##interfaceScroll" : "##matchHudScroll";
    if (!BeginScrollArea(scrollId, area.GetSize())) {
        EndScrollArea();
        return;
    }
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float cardWidth = area.GetWidth() - m.xl;

    std::vector<backend::OverlayConfig>& overlays = context.services.overlays->Overlays();
    float y = origin.y;
    if (selectedTab_ == 2) {
        const float uiScale = theme::Active().scale();
        const float cardHeight = std::round(350.0f * uiScale);
        const ImRect settings(origin.x, y, origin.x + cardWidth, y + cardHeight);
        Surface(settings);
        ImRect settingsBody = Inset(settings, m.xl, m.lg);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        draw::TextIn(dl, type::Role::CardTitle, TakeTop(settingsBody, m.controlSm),
                     theme::C().textPrimary, "Rocket League interface");
        draw::TextIn(dl, type::Role::Caption, TakeTop(settingsBody, m.controlSm),
                     theme::C().textTertiary,
                     "Match these values to Rocket League Settings > Interface for scoreboard placement.");
        ProfilePictureConfig placement = LoadProfilePicture();
        bool changed = false;
        SliderOptions interfaceScale;
        interfaceScale.min = 0.5f;
        interfaceScale.max = 1.0f;
        interfaceScale.step = 0.01f;
        interfaceScale.format = "%.0f%%";
        interfaceScale.displayScale = 100.0f;
        changed |= Slider("##matchInterfaceScale",
                          ListRow(TakeTop(settingsBody, m.rowHeight), "Interface Scale", nullptr,
                                  220.0f * uiScale), placement.scale, interfaceScale);
        SliderOptions displayScale;
        displayScale.min = 0.9f;
        displayScale.max = 1.0f;
        displayScale.step = 0.01f;
        displayScale.format = "%.0f%%";
        displayScale.displayScale = 100.0f;
        changed |= Slider("##matchDisplayScale",
                          ListRow(TakeTop(settingsBody, m.rowHeight), "Display Scale", nullptr,
                                  220.0f * uiScale), placement.displayScale, displayScale);
        static bool capturingMatchKey = false;
        static ULONGLONG matchKeyCaptureAfter = 0;
        ButtonOptions keyButton;
        keyButton.variant = capturingMatchKey ? ButtonVariant::Subtle : ButtonVariant::Secondary;
        const std::string keyLabel = capturingMatchKey
            ? "Press a key..." : KeyLabel(placement.keyboardScoreboardVk);
        if (Button("##matchScoreboardKey",
                   ListRow(TakeTop(settingsBody, m.rowHeight), "Scoreboard key",
                           "Use the key bound to Rocket League's scoreboard", 220.0f * uiScale),
                   keyLabel.c_str(), keyButton)) {
            capturingMatchKey = true;
            matchKeyCaptureAfter = GetTickCount64() + 250;
        }
        if (capturingMatchKey && GetTickCount64() >= matchKeyCaptureAfter) {
            if ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0) {
                capturingMatchKey = false;
            } else {
                for (int vk = 1; vk <= 255; ++vk) {
                    if (vk == VK_LBUTTON || vk == VK_ESCAPE) continue;
                    if ((GetAsyncKeyState(vk) & 0x8000) == 0) continue;
                    placement.keyboardScoreboardVk = vk;
                    capturingMatchKey = false;
                    changed = true;
                    break;
                }
            }
        }
        static const std::vector<int> gamepadValues = {32, 256, 512, 0x408, 0x40d, 1, 2, 4, 8};
        static const std::vector<std::string> gamepadLabels = {
            "Xbox View / Back", "Left bumper", "Right bumper",
            "PlayStation Share / Create (9)", "PlayStation touchpad (14)",
            "D-pad up", "D-pad down", "D-pad left", "D-pad right"};
        int selectedGamepad = -1;
        for (int i = 0; i < static_cast<int>(gamepadValues.size()); ++i)
            if (placement.controllerScoreboardButton == gamepadValues[i]) selectedGamepad = i;
        if (Dropdown("##matchScoreboardPreset",
                     ListRow(TakeTop(settingsBody, m.rowHeight), "Controller scoreboard button",
                             "Choose the button bound to Rocket League's scoreboard", 260.0f * uiScale),
                     gamepadLabels, selectedGamepad)) {
            placement.controllerScoreboardButton = gamepadValues[selectedGamepad];
            changed = true;
        }
        static bool capturingMatchController = false;
        static ULONGLONG matchControllerCaptureAfter = 0;
        static std::vector<int> previousMatchButtons;
        bool controllerConnected = false;
        const auto pressed = backend::ControllerButtons(&controllerConnected);
        ButtonOptions controllerButton;
        controllerButton.variant = capturingMatchController
            ? ButtonVariant::Subtle : ButtonVariant::Secondary;
        const std::string controllerLabel = capturingMatchController
            ? "Press a button..." : ControllerButtonLabel(placement.controllerScoreboardButton);
        if (Button("##matchScoreboardController",
                   ListRow(TakeTop(settingsBody, m.rowHeight), "Record controller button",
                           controllerConnected ? "Press the scoreboard button; Escape cancels" :
                                                 "Connect a controller or select one above",
                           220.0f * uiScale), controllerLabel.c_str(), controllerButton)) {
            capturingMatchController = true;
            matchControllerCaptureAfter = GetTickCount64() + 250;
            previousMatchButtons = pressed;
        }
        if (capturingMatchController) {
            if ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) ||
                GetTickCount64() > matchControllerCaptureAfter + 15000) {
                capturingMatchController = false;
            } else if (GetTickCount64() >= matchControllerCaptureAfter) {
                for (int button : pressed) {
                    if (std::find(previousMatchButtons.begin(), previousMatchButtons.end(), button) !=
                        previousMatchButtons.end()) continue;
                    placement.controllerScoreboardButton = button;
                    capturingMatchController = false;
                    changed = true;
                    break;
                }
            }
            previousMatchButtons = pressed;
        }
        if (changed) {
            std::string error;
            if (!SaveProfilePicture(placement, error))
                PushToast(ToastTone::Error, "Scoreboard placement", error.c_str());
        }
        y += cardHeight + m.lg;
        ReserveSpace(ImVec2(cardWidth, y - origin.y));
        EndScrollArea();
        return;
    }
    for (size_t i = 0; i < overlays.size(); ++i) {
        const float cardH = CardHeight(overlays[i].kind, cardWidth);
        ImGui::PushID(static_cast<int>(i));
        DrawOverlayCard(ImRect(origin.x,y,origin.x+cardWidth,y+cardH),overlays[i],static_cast<int>(i));
        ImGui::PopID();
        y += cardH + m.lg;
    }
    // Save selections made this frame, including a mode change immediately
    // before the user leaves the page or closes the app.
    context.services.overlays->Overlays();
    ReserveSpace(ImVec2(cardWidth,y-origin.y));
    EndScrollArea();
}

}  // namespace rs::ui
