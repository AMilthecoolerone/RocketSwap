#include "ui/theme/Typography.h"

#include <imgui.h>

#include <array>
#include <filesystem>
#include <windows.h>
#include <shlobj.h>

namespace rs::type {
namespace {

std::array<Style, static_cast<size_t>(Role::COUNT_)> g_styles{};

struct FaceSet {
    ImFont* regular = nullptr;
    ImFont* medium = nullptr;
    ImFont* semibold = nullptr;
    ImFont* display = nullptr;
};

FaceSet g_faces;

ImFont* LoadFace(const std::filesystem::path& file, float rasterizerMultiply,
                 bool mergeMode = false) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec)) {
        return nullptr;
    }
    ImFontConfig cfg;
    cfg.SizePixels = 0.0f;  // dynamic: rasterised on demand at the pushed size
    cfg.OversampleH = 3;
    cfg.OversampleV = 1;
    cfg.MergeMode = mergeMode;
    // Inter's stems are thin at UI sizes; a touch of gain keeps small text
    // legible on dark surfaces without looking bolded.
    cfg.RasterizerMultiply = rasterizerMultiply;
    const std::string utf8 = file.u8string().empty()
                                 ? file.string()
                                 : std::string(reinterpret_cast<const char*>(file.u8string().c_str()));
    return ImGui::GetIO().Fonts->AddFontFromFileTTF(utf8.c_str(), 0.0f, &cfg);
}

std::filesystem::path WindowsFontsFolder() {
    PWSTR known = nullptr;
    const HRESULT result = SHGetKnownFolderPath(FOLDERID_Fonts, KF_FLAG_DEFAULT, nullptr, &known);
    const std::filesystem::path folder = SUCCEEDED(result) && known ? known : L"";
    CoTaskMemFree(known);
    if (!folder.empty()) return folder;

    wchar_t windows[32768]{};
    const UINT length = GetWindowsDirectoryW(windows, static_cast<UINT>(std::size(windows)));
    return length && length < std::size(windows)
        ? std::filesystem::path(windows) / L"Fonts" : std::filesystem::path{};
}

FaceSet LoadFaces(const std::filesystem::path& bundled, const std::filesystem::path& system) {
    const auto face = [&](const char* portable, const char* fallback) {
        if (auto* font = LoadFace(bundled / portable, 1.0f)) return font;
        return system.empty() ? nullptr : LoadFace(system / fallback, 1.0f);
    };
    FaceSet faces;
    faces.regular = face("Inter-Regular.ttf", "segoeui.ttf");
    faces.medium = face("Inter-Medium.ttf", "segoeui.ttf");
    faces.semibold = face("Inter-SemiBold.ttf", "seguisb.ttf");
    faces.display = face("InterDisplay-SemiBold.ttf", "seguisb.ttf");
    // The embedded font keeps login and the UI usable even if neither the
    // Windows fonts nor the portable font files are available.
    if (!faces.regular) faces.regular = ImGui::GetIO().Fonts->AddFontDefault();
    if (!faces.medium) faces.medium = faces.regular;
    if (!faces.semibold) faces.semibold = faces.medium;
    if (!faces.display) faces.display = faces.semibold;
    return faces;
}

void Define(Role role, ImFont* font, float size, float tracking, float lineHeight,
            bool uppercase = false) {
    Style& style = g_styles[static_cast<size_t>(role)];
    style.font = font;
    style.size = size;
    style.tracking = tracking;
    style.lineHeight = lineHeight;
    style.uppercase = uppercase;
}

}  // namespace

bool LoadFonts(const std::string& assetsDir, std::string* error,
               const std::string& customFontPath) {
    const std::filesystem::path fonts = std::filesystem::u8path(assetsDir) / "fonts";
    const std::filesystem::path system = WindowsFontsFolder();
    if (!customFontPath.empty()) {
        const std::filesystem::path custom = std::filesystem::u8path(customFontPath);
        ImFont* customFace = LoadFace(custom, 1.0f);
        if (customFace == nullptr) {
            if (error != nullptr) {
                *error = "Could not load the selected font file.";
            }
            return false;
        }
        // Merge bundled Inter (or Segoe UI) as a fallback so glyphs missing from
        // the custom font (such as accented European characters) still render.
        if (!LoadFace(fonts / "Inter-Regular.ttf", 1.0f, /*mergeMode=*/true) && !system.empty()) {
            LoadFace(system / "segoeui.ttf", 1.0f, /*mergeMode=*/true);
        }
        g_faces = FaceSet{customFace, customFace, customFace, customFace};
    } else {
        g_faces = LoadFaces(fonts, system);
    }

    if (g_faces.regular == nullptr) {
        if (error != nullptr) {
            *error = "The UI font could not be initialized.";
        }
        return false;
    }

    //      role                face                size  track  leading
    Define(Role::Display,       g_faces.display,    40.0f, -0.78f, 1.12f);
    Define(Role::PageTitle,     g_faces.display,    31.0f, -0.48f, 1.18f);
    Define(Role::Numeric,       g_faces.display,    24.0f, -0.40f, 1.15f);
    Define(Role::NumericLarge,  g_faces.display,    34.0f, -0.70f, 1.10f);

    Define(Role::SectionTitle,  g_faces.semibold,   16.0f, -0.18f, 1.30f);
    Define(Role::CardTitle,     g_faces.semibold,   13.0f,  0.00f, 1.35f);
    Define(Role::Body,          g_faces.regular,    13.5f,  0.00f, 1.55f);
    Define(Role::ReadingBody,   g_faces.regular,    15.5f,  0.00f, 1.65f);
    Define(Role::BodyStrong,    g_faces.medium,     13.5f,  0.00f, 1.55f);
    Define(Role::Label,         g_faces.medium,     12.5f,  0.00f, 1.40f);
    Define(Role::Secondary,     g_faces.regular,    12.5f,  0.00f, 1.50f);
    Define(Role::Caption,       g_faces.regular,    11.5f,  0.05f, 1.45f);
    Define(Role::Overline,      g_faces.semibold,    9.5f,  0.72f, 1.30f, /*uppercase=*/true);
    Define(Role::Button,        g_faces.semibold,   12.5f,  0.00f, 1.20f);
    Define(Role::ButtonSmall,   g_faces.medium,     12.0f,  0.00f, 1.20f);
    Define(Role::NavItem,       g_faces.medium,     13.0f,  0.00f, 1.20f);
    Define(Role::Badge,         g_faces.medium,     11.0f,  0.10f, 1.20f);

    return true;
}

bool ReloadFonts(const std::string& assetsDir, const std::string& customFontPath,
                 std::string* error) {
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    if (atlas == nullptr) return false;
    atlas->Clear();
    return LoadFonts(assetsDir, error, customFontPath);
}

const Style& Get(Role role) {
    return g_styles[static_cast<size_t>(role)];
}

float LineHeight(Role role) {
    const Style& style = Get(role);
    const float scale = ImGui::GetStyle().FontScaleDpi * ImGui::GetStyle().FontScaleMain;
    return style.size * scale * style.lineHeight;
}

float CapHeightOffset(Role role) {
    const Style& style = Get(role);
    const float scale = ImGui::GetStyle().FontScaleDpi * ImGui::GetStyle().FontScaleMain;
    return style.size * scale;
}

ImVec2 Measure(Role role, const char* text, const char* end) {
    Scoped scoped(role);
    ImVec2 size = ImGui::CalcTextSize(text, end);
    const Style& style = Get(role);
    if (style.tracking != 0.0f && text != nullptr) {
        const char* stop = end != nullptr ? end : text + strlen(text);
        int glyphs = 0;
        for (const char* c = text; c < stop; ++c) {
            if ((*c & 0xC0) != 0x80) {
                ++glyphs;
            }
        }
        const float scale = ImGui::GetStyle().FontScaleDpi * ImGui::GetStyle().FontScaleMain;
        size.x += style.tracking * scale * static_cast<float>(glyphs > 0 ? glyphs - 1 : 0);
    }
    return size;
}

Scoped::Scoped(Role role) {
    const Style& style = Get(role);
    ImGui::PushFont(style.font, style.size);
}

Scoped::~Scoped() {
    ImGui::PopFont();
}

}  // namespace rs::type
