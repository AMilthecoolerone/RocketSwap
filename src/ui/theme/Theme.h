// Design tokens for the RocketSwap shell.
//
// Nothing in src/ui/pages or src/ui/components is allowed to hardcode a colour,
// a radius or a spacing step. Everything reads from the active Theme so a
// palette or density change is a single-line edit here.
#pragma once

#include <imgui.h>

#include <array>
#include <string>
#include <vector>

namespace rs::theme {

inline constexpr unsigned int kWorkspaceAccent = 0xB4A1E5;

// ---------------------------------------------------------------------------
// Colour helpers
// ---------------------------------------------------------------------------

ImU32 Hex(unsigned int rgb, float alpha = 1.0f);
ImU32 WithAlpha(ImU32 color, float alpha);
ImU32 Mix(ImU32 a, ImU32 b, float t);
// Composites `over` (using its own alpha) onto the opaque colour `base`.
ImU32 Flatten(ImU32 base, ImU32 over);
ImVec4 ToVec4(ImU32 color);
ImU32 FromVec4(const ImVec4& color);
float RelativeLuminance(ImU32 color);

// ---------------------------------------------------------------------------
// Palette
// ---------------------------------------------------------------------------

struct Palette {
    // Structural surfaces, darkest to lightest.
    ImU32 canvasDeep;     // window edge, sidebar
    ImU32 canvas;         // page background
    ImU32 surface;        // panels and grouped rows
    ImU32 surfaceHover;
    ImU32 surfaceActive;
    ImU32 surfaceRaised;  // inputs, menus, floating layers
    ImU32 surfaceInset;   // wells, previews, empty slots

    // Hairlines.
    ImU32 borderSubtle;
    ImU32 border;
    ImU32 borderStrong;

    // Type.
    ImU32 textPrimary;
    ImU32 textSecondary;
    ImU32 textTertiary;
    ImU32 textDisabled;

    // Accent.
    ImU32 accent;
    ImU32 accentHover;
    ImU32 accentActive;
    ImU32 accentSubtle;   // tinted fill behind accent content
    ImU32 accentBorder;
    ImU32 onAccent;       // legible foreground on an accent fill

    // Navigation.
    ImU32 navHover;
    ImU32 navSelected;
    ImU32 navIndicator;

    // Status.
    ImU32 success, successSubtle, successBorder;
    ImU32 warning, warningSubtle, warningBorder;
    ImU32 error, errorSubtle, errorBorder;
    ImU32 info, infoSubtle, infoBorder;

    // Utility.
    ImU32 focusRing;
    ImU32 scrim;
    ImU32 shadow;
    ImU32 scrollbar;
    ImU32 scrollbarHover;
    ImU32 skeleton;
};

// ---------------------------------------------------------------------------
// Geometry
//
// Stored at 1x and multiplied by the display scale when the theme is built,
// so page code can use the members directly as pixel values.
// ---------------------------------------------------------------------------

struct Metrics {
    // Spacing scale (4pt grid, with a 2 and a 6 for tight optical fixes).
    float xxs = 2.0f;
    float xs = 4.0f;
    float sm = 6.0f;
    float md = 8.0f;
    float lg = 12.0f;
    float xl = 16.0f;
    float xxl = 20.0f;
    float x3l = 24.0f;
    float x4l = 32.0f;
    float x5l = 40.0f;
    float x6l = 56.0f;

    // Corner radii.
    float radiusXs = 3.0f;
    float radiusSm = 5.0f;
    float radiusMd = 7.0f;
    float radiusLg = 9.0f;
    float radiusXl = 14.0f;
    float radiusPill = 999.0f;

    // Shell.
    float sidebarWidth = 216.0f;
    float sidebarCollapsedWidth = 56.0f;
    float topBarHeight = 36.0f;
    float pagePadX = 32.0f;
    float pagePadY = 28.0f;
    // Reading measure for prose and settings rows.
    float pageMaxWidth = 1180.0f;
    // Grid pages get a wider column: a catalogue benefits from more columns,
    // where a settings row would only push its control further from its label.
    float pageWideMaxWidth = 1560.0f;

    // Controls.
    float controlSm = 28.0f;
    float controlMd = 36.0f;
    float controlLg = 42.0f;
    float rowHeight = 50.0f;
    float navItemHeight = 32.0f;
    float iconSm = 14.0f;
    float iconMd = 16.0f;
    float iconLg = 18.0f;
    float borderWidth = 1.0f;
    float focusRingWidth = 2.0f;

    void ApplyScale(float scale);
};

// ---------------------------------------------------------------------------
// Motion
//
// Durations are expressed as exponential-smoothing rates: higher is snappier.
// Everything the user sees settles well under 200ms.
// ---------------------------------------------------------------------------

struct Motion {
    float hover = 14.0f;
    float press = 24.0f;
    float selection = 11.5f;
    float layer = 14.0f;   // menus, modals, toasts
    float page = 11.0f;
    bool reduced = false;  // honours the "reduce motion" preference
};

// ---------------------------------------------------------------------------
// Named theme variants
// ---------------------------------------------------------------------------

enum class Surface {
    Midnight,
    Charcoal,
    Graphite,
    Blackout,
    Arctic,
    Cobalt,
    CyanCircuit,
    Slate,
    Ocean,
    Storm,
    Ice,
    Abyss,
    Carbon,
    NeonCyan,
    Harbor,
    Steel,
    Glacier,
    DeepSpace,
    MidnightTeal,
    Gunmetal,
    COUNT_,
};

struct AccentOption {
    const char* id;
    const char* label;
    unsigned int rgb;
};

const std::vector<AccentOption>& AccentOptions();
const AccentOption& AccentById(const std::string& id);

struct SurfaceOption {
    Surface value;
    const char* id;
    const char* label;
    unsigned int accent;
};

const std::vector<SurfaceOption>& SurfaceOptions();
unsigned int AccentForSurface(Surface surface);

// ---------------------------------------------------------------------------
// Theme
// ---------------------------------------------------------------------------

class Theme {
public:
    // Rebuilds the palette from a surface variant + accent, then rescales
    // metrics for the given display scale.
    void Rebuild(Surface surface, unsigned int accentRgb, float displayScale);

    const Palette& colors() const { return palette_; }
    const Metrics& metrics() const { return metrics_; }
    Motion& motion() { return motion_; }
    const Motion& motion() const { return motion_; }

    float scale() const { return scale_; }
    Surface surface() const { return surfaceVariant_; }
    unsigned int accentRgb() const { return accentRgb_; }

    // Rounds a value to whole physical pixels; keeps hairlines crisp.
    float Snap(float value) const;

private:
    Palette palette_{};
    Metrics metrics_{};
    Motion motion_{};
    Surface surfaceVariant_ = Surface::Charcoal;
    unsigned int accentRgb_ = kWorkspaceAccent;
    float scale_ = 1.0f;
};

// Process-wide active theme. Single-window application, single theme.
Theme& Active();

// Shorthand used throughout the UI layer.
inline const Palette& C() { return Active().colors(); }
inline const Metrics& M() { return Active().metrics(); }

}  // namespace rs::theme
