#include "ui/theme/Typography.h"

#include <imgui.h>

#include <array>
#include <filesystem>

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

ImFont* LoadFace(const std::filesystem::path& file, float rasterizerMultiply) {
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) {
        return nullptr;
    }
    ImFontConfig cfg;
    cfg.SizePixels = 0.0f;  // dynamic: rasterised on demand at the pushed size
    cfg.OversampleH = 3;
    cfg.OversampleV = 1;
    // Inter's stems are thin at UI sizes; a touch of gain keeps small text
    // legible on dark surfaces without looking bolded.
    cfg.RasterizerMultiply = rasterizerMultiply;
    const std::string utf8 = file.u8string().empty()
                                 ? file.string()
                                 : std::string(reinterpret_cast<const char*>(file.u8string().c_str()));
    return ImGui::GetIO().Fonts->AddFontFromFileTTF(utf8.c_str(), 0.0f, &cfg);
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

bool LoadFonts(const std::string& assetsDir, std::string* error) {
    const std::filesystem::path fonts = std::filesystem::path(assetsDir) / "fonts";

    g_faces.regular = LoadFace(fonts / "Inter-Regular.ttf", 1.06f);
    g_faces.medium = LoadFace(fonts / "Inter-Medium.ttf", 1.03f);
    g_faces.semibold = LoadFace(fonts / "Inter-SemiBold.ttf", 1.0f);
    g_faces.display = LoadFace(fonts / "InterDisplay-SemiBold.ttf", 1.0f);

    if (g_faces.regular == nullptr) {
        // Bundled fonts are missing: fall back to the Windows UI font so the
        // application still starts and stays legible.
        const std::filesystem::path system = "C:/Windows/Fonts";
        g_faces.regular = LoadFace(system / "segoeui.ttf", 1.0f);
        g_faces.medium = LoadFace(system / "seguisb.ttf", 1.0f);
        g_faces.semibold = LoadFace(system / "seguisb.ttf", 1.0f);
        g_faces.display = LoadFace(system / "segoeuib.ttf", 1.0f);
    }

    if (g_faces.regular == nullptr) {
        if (error != nullptr) {
            *error = "No usable UI font was found. Expected Inter in \"" +
                     fonts.string() + "\".";
        }
        return false;
    }

    // Collapse any face that failed to load onto the next best one.
    if (g_faces.medium == nullptr) g_faces.medium = g_faces.regular;
    if (g_faces.semibold == nullptr) g_faces.semibold = g_faces.medium;
    if (g_faces.display == nullptr) g_faces.display = g_faces.semibold;

    //      role                face                size  track  leading
    Define(Role::Display,       g_faces.display,    27.0f, -0.44f, 1.20f);
    Define(Role::PageTitle,     g_faces.display,    26.0f, -0.36f, 1.22f);
    Define(Role::Numeric,       g_faces.display,    24.0f, -0.40f, 1.15f);
    Define(Role::NumericLarge,  g_faces.display,    34.0f, -0.70f, 1.10f);

    Define(Role::SectionTitle,  g_faces.semibold,   14.5f, -0.14f, 1.32f);
    Define(Role::CardTitle,     g_faces.semibold,   13.0f,  0.00f, 1.35f);
    Define(Role::Body,          g_faces.regular,    13.0f,  0.00f, 1.55f);
    Define(Role::BodyStrong,    g_faces.medium,     13.0f,  0.00f, 1.55f);
    Define(Role::Label,         g_faces.medium,     12.0f,  0.00f, 1.40f);
    Define(Role::Secondary,     g_faces.regular,    12.0f,  0.00f, 1.50f);
    Define(Role::Caption,       g_faces.regular,    11.0f,  0.05f, 1.45f);
    Define(Role::Overline,      g_faces.semibold,    9.5f,  0.72f, 1.30f, /*uppercase=*/true);
    Define(Role::Button,        g_faces.semibold,   13.5f,  0.00f, 1.20f);
    Define(Role::ButtonSmall,   g_faces.medium,     12.0f,  0.00f, 1.20f);
    Define(Role::NavItem,       g_faces.medium,     12.5f,  0.00f, 1.20f);
    Define(Role::Badge,         g_faces.medium,     11.0f,  0.10f, 1.20f);

    return true;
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
