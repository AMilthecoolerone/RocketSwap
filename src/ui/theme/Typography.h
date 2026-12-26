// Type scale.
//
// Every string drawn by the application picks one of the named roles below.
// Sizes, weights and tracking live here and nowhere else, which is what keeps
// vertical rhythm consistent across ten independently written pages.
#pragma once

#include <imgui.h>

#include <string>

namespace rs::type {

enum class Role {
    // Display — Inter Display, optically sized for large settings.
    Display,      // hero numbers, launch headline
    PageTitle,    // the one h1 per page
    Numeric,      // stat readouts
    NumericLarge,

    // Interface — Inter Text.
    SectionTitle, // panel / group headings
    CardTitle,    // titles inside cards and rows
    Body,
    BodyStrong,
    Label,        // form labels, table headers, nav
    Secondary,    // supporting copy
    Caption,      // metadata, helper text
    Overline,     // uppercase eyebrow labels
    Button,
    ButtonSmall,
    NavItem,
    Badge,
    ReadingBody,  // larger copy for informational pages

    COUNT_
};

struct Style {
    ImFont* font = nullptr;
    float size = 13.0f;      // unscaled; ImGui applies the DPI factor
    float tracking = 0.0f;   // extra px between glyphs at 1x
    float lineHeight = 1.45f;
    bool uppercase = false;
};

// Loads Inter from <assets>/fonts, falling back to the system UI font when the
// bundled files are unavailable. Returns false and fills `error` if no usable
// font could be loaded at all.
bool LoadFonts(const std::string& assetsDir, std::string* error,
               const std::string& customFontPath = {});

bool ReloadFonts(const std::string& assetsDir, const std::string& customFontPath,
                 std::string* error = nullptr);

const Style& Get(Role role);

// Height of one line of text in this role, in scaled pixels.
float LineHeight(Role role);

// Ascent-to-baseline offset used to centre text in a box, in scaled pixels.
float CapHeightOffset(Role role);

// Measures a string in the given role, including tracking.
ImVec2 Measure(Role role, const char* text, const char* end = nullptr);

// RAII font push. Prefer this over calling ImGui::PushFont directly.
class Scoped {
public:
    explicit Scoped(Role role);
    ~Scoped();
    Scoped(const Scoped&) = delete;
    Scoped& operator=(const Scoped&) = delete;
};

}  // namespace rs::type
