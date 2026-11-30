#include "ui/core/Draw.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

#include "ui/theme/Theme.h"

namespace rs::ui::draw {
namespace {

// Inter sits slightly low when centred on the full em box; nudging by this
// fraction of the size centres the cap height instead, which is what the eye
// actually reads as "vertically centred".
constexpr float kOpticalCenterFactor = 0.055f;

float FontScale() {
    const ImGuiStyle& style = ImGui::GetStyle();
    return style.FontScaleDpi * style.FontScaleMain;
}

std::string Uppercase(const char* text, const char* end) {
    std::string out(text, end != nullptr ? end : text + strlen(text));
    for (char& c : out) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return out;
}

// Draws one glyph at a time so a tracking value can be inserted between them.
// Only used by the handful of roles that specify tracking.
void DrawTracked(ImDrawList* dl, const type::Style& style, ImVec2 pos, ImU32 color,
                 const char* text, const char* end) {
    const float tracking = style.tracking * FontScale();
    const char* c = text;
    while (c < end) {
        const char* next = c + 1;
        while (next < end && (*next & 0xC0) == 0x80) {
            ++next;  // stay on UTF-8 code point boundaries
        }
        dl->AddText(pos, color, c, next);
        pos.x += ImGui::CalcTextSize(c, next).x + tracking;
        c = next;
    }
}

}  // namespace

// ---------------------------------------------------------------------------
// Surfaces
// ---------------------------------------------------------------------------

void Rect(ImDrawList* dl, const ImRect& r, ImU32 fill, float rounding, ImDrawFlags corners) {
    if ((fill & IM_COL32_A_MASK) == 0 || r.Max.x <= r.Min.x || r.Max.y <= r.Min.y) {
        return;
    }
    dl->AddRectFilled(r.Min, r.Max, fill, rounding, corners);
}

void RectOutline(ImDrawList* dl, const ImRect& r, ImU32 color, float rounding, float thickness,
                 ImDrawFlags corners) {
    if ((color & IM_COL32_A_MASK) == 0 || r.Max.x <= r.Min.x || r.Max.y <= r.Min.y) {
        return;
    }
    if (thickness <= 0.0f) {
        thickness = theme::M().borderWidth;
    }
    // Inset by half the stroke so the hairline lands inside the box and stays
    // crisp instead of straddling the pixel edge.
    thickness = std::min(thickness, std::min(r.GetWidth(), r.GetHeight()));
    const float half = thickness * 0.5f;
    const float innerRounding = std::max(0.0f, rounding - half);
    // AddRect adds its own pixel inset. PathRect keeps the stroke concentric
    // with the filled surface instead of shrinking its corners a second time.
    dl->PathRect(ImVec2(r.Min.x + half, r.Min.y + half),
                 ImVec2(r.Max.x - half, r.Max.y - half), innerRounding, corners);
    dl->PathStroke(color, thickness, ImDrawFlags_Closed);
}

void Panel(ImDrawList* dl, const ImRect& r, ImU32 fill, ImU32 border, float rounding) {
    Rect(dl, r, fill, rounding);
    RectOutline(dl, r, border, rounding);
}

void Shadow(ImDrawList* dl, const ImRect& r, float rounding, float spread, float opacity,
            const ImVec2& offset) {
    if (spread <= 0.0f || opacity <= 0.0f) {
        return;
    }
    constexpr int kLayers = 10;
    const ImU32 base = theme::C().shadow;
    for (int i = kLayers; i >= 1; --i) {
        const float t = static_cast<float>(i) / kLayers;
        const float grow = spread * t;
        // Quadratic falloff reads as a soft gaussian once the layers composite.
        const float alpha = 0.085f * (1.0f - t) * (1.0f - t) * opacity + 0.012f * opacity;
        dl->AddRectFilled(ImVec2(r.Min.x - grow + offset.x, r.Min.y - grow + offset.y),
                          ImVec2(r.Max.x + grow + offset.x, r.Max.y + grow + offset.y),
                          theme::WithAlpha(base, alpha), rounding + grow);
    }
}

void FocusRing(ImDrawList* dl, const ImRect& r, float rounding, float alpha) {
    if (alpha <= 0.001f) {
        return;
    }
    const float width = theme::M().focusRingWidth;
    const float gap = std::max(1.0f, std::floor(theme::Active().scale()));
    const ImRect ring(r.Min.x - gap - width * 0.5f, r.Min.y - gap - width * 0.5f,
                      r.Max.x + gap + width * 0.5f, r.Max.y + gap + width * 0.5f);
    dl->AddRect(ring.Min, ring.Max, theme::WithAlpha(theme::C().focusRing, alpha),
                rounding + gap + width * 0.5f, width, ImDrawFlags_RoundCornersAll);
}

void HDivider(ImDrawList* dl, float x0, float x1, float y, ImU32 color) {
    const float thickness = theme::M().borderWidth;
    const float top = std::round(y);
    dl->AddRectFilled(ImVec2(x0, top), ImVec2(x1, top + thickness), color);
}

void VDivider(ImDrawList* dl, float x, float y0, float y1, ImU32 color) {
    const float thickness = theme::M().borderWidth;
    const float left = std::round(x);
    dl->AddRectFilled(ImVec2(left, y0), ImVec2(left + thickness, y1), color);
}

// ---------------------------------------------------------------------------
// Text
// ---------------------------------------------------------------------------

ImVec2 TextSize(type::Role role, const char* text, const char* end) {
    if (text == nullptr) {
        return ImVec2(0.0f, 0.0f);
    }
    const type::Style& style = type::Get(role);
    if (style.uppercase) {
        const std::string upper = Uppercase(text, end);
        return type::Measure(role, upper.c_str());
    }
    return type::Measure(role, text, end);
}

void Text(ImDrawList* dl, type::Role role, const ImVec2& pos, ImU32 color, const char* text,
          const char* end) {
    if (text == nullptr || *text == '\0' || (color & IM_COL32_A_MASK) == 0) {
        return;
    }
    const type::Style& style = type::Get(role);
    type::Scoped scoped(role);

    std::string upper;
    if (style.uppercase) {
        upper = Uppercase(text, end);
        text = upper.c_str();
        end = text + upper.size();
    } else if (end == nullptr) {
        end = text + strlen(text);
    }

    const ImVec2 snapped(std::round(pos.x), std::round(pos.y));
    if (style.tracking != 0.0f) {
        DrawTracked(dl, style, snapped, color, text, end);
    } else {
        dl->AddText(snapped, color, text, end);
    }
}

float TextBaselineY(type::Role role, const ImRect& box) {
    const float size = type::Get(role).size * FontScale();
    return box.GetCenter().y - size * (0.5f + kOpticalCenterFactor);
}

std::string Truncate(type::Role role, const char* text, float maxWidth) {
    if (text == nullptr) {
        return {};
    }
    // Half a pixel of slack: callers routinely size a box from this very
    // measurement and rounding must not trigger a spurious ellipsis.
    if (TextSize(role, text).x <= maxWidth + 0.5f) {
        return text;
    }
    const std::string source = text;
    const float ellipsisWidth = TextSize(role, "\xE2\x80\xA6").x;  // U+2026
    if (maxWidth < ellipsisWidth) return {};
    const float budget = maxWidth - ellipsisWidth;

    size_t keep = 0;
    for (size_t i = 1; i <= source.size(); ++i) {
        if (i < source.size() && (source[i] & 0xC0) == 0x80) {
            continue;  // don't measure mid-code-point
        }
        if (TextSize(role, source.c_str(), source.c_str() + i).x > budget) {
            break;
        }
        keep = i;
    }
    // Trim a dangling space so "Name …" doesn't read as "Name  …".
    while (keep > 0 && source[keep - 1] == ' ') {
        --keep;
    }
    return source.substr(0, keep) + "\xE2\x80\xA6";
}

void TextIn(ImDrawList* dl, type::Role role, const ImRect& box, ImU32 color, const char* text,
            Align align, bool verticalCenter, bool ellipsis) {
    if (text == nullptr || *text == '\0' || box.GetWidth() <= 0.0f) {
        return;
    }
    const float available = box.GetWidth();
    std::string display;
    if (ellipsis) {
        display = Truncate(role, text, available);
        text = display.c_str();
    }

    const ImVec2 size = TextSize(role, text);
    float x = box.Min.x;
    if (align == Align::Center) {
        x = box.GetCenter().x - size.x * 0.5f;
    } else if (align == Align::Right) {
        x = box.Max.x - size.x;
    }
    const float y = verticalCenter ? TextBaselineY(role, box) : box.Min.y;
    Text(dl, role, ImVec2(x, y), color, text);
}

float TextWrapped(ImDrawList* dl, type::Role role, const ImVec2& pos, float wrapWidth,
                  ImU32 color, const char* text) {
    if (text == nullptr || *text == '\0' || wrapWidth <= 1.0f) {
        return 0.0f;
    }
    const type::Style& style = type::Get(role);
    type::Scoped scoped(role);

    const float lineHeight = std::round(style.size * FontScale() * style.lineHeight);
    ImVec2 cursor(std::round(pos.x), std::round(pos.y));

    const char* line = text;
    while (*line != '\0') {
        const char* wrap = ImGui::GetFont()->CalcWordWrapPosition(ImGui::GetFontSize(), line,
                                                                 line + strlen(line), wrapWidth);
        if (wrap == line) {
            ++wrap;  // a single glyph wider than the column: force progress
        }
        if (dl != nullptr && (color & IM_COL32_A_MASK) != 0) {
            dl->AddText(cursor, color, line, wrap);
        }
        cursor.y += lineHeight;
        line = wrap;
        while (*line == ' ' || *line == '\n') {
            ++line;
        }
    }
    return cursor.y - std::round(pos.y);
}

float TextWrappedHeight(type::Role role, float wrapWidth, const char* text) {
    return TextWrapped(nullptr, role, ImVec2(0.0f, 0.0f), wrapWidth, 0, text);
}

// ---------------------------------------------------------------------------
// Images
// ---------------------------------------------------------------------------

void ImageContain(ImDrawList* dl, ImTextureID texture, const ImVec2& textureSize,
                  const ImRect& box, ImU32 tint, float padding) {
    if (texture == ImTextureID_Invalid || textureSize.x <= 0.0f || textureSize.y <= 0.0f) {
        return;
    }
    const float availableW = box.GetWidth() - padding * 2.0f;
    const float availableH = box.GetHeight() - padding * 2.0f;
    if (availableW <= 0.0f || availableH <= 0.0f) {
        return;
    }
    const float scale = std::min(availableW / textureSize.x, availableH / textureSize.y);
    const ImVec2 drawn(textureSize.x * scale, textureSize.y * scale);
    const ImVec2 center = box.GetCenter();
    const ImVec2 min(std::round(center.x - drawn.x * 0.5f), std::round(center.y - drawn.y * 0.5f));
    dl->AddImage(texture, min, ImVec2(min.x + drawn.x, min.y + drawn.y), ImVec2(0.0f, 0.0f),
                 ImVec2(1.0f, 1.0f), tint);
}

void ImageCover(ImDrawList* dl, ImTextureID texture, const ImVec2& textureSize, const ImRect& box,
                float rounding, ImU32 tint, ImDrawFlags corners) {
    if (texture == ImTextureID_Invalid || textureSize.x <= 0.0f || textureSize.y <= 0.0f) {
        return;
    }
    const float boxAspect = box.GetWidth() / std::max(1.0f, box.GetHeight());
    const float texAspect = textureSize.x / textureSize.y;

    ImVec2 uv0(0.0f, 0.0f);
    ImVec2 uv1(1.0f, 1.0f);
    if (texAspect > boxAspect) {
        const float visible = boxAspect / texAspect;
        uv0.x = (1.0f - visible) * 0.5f;
        uv1.x = uv0.x + visible;
    } else {
        const float visible = texAspect / boxAspect;
        uv0.y = (1.0f - visible) * 0.5f;
        uv1.y = uv0.y + visible;
    }
    if (rounding > 0.0f) {
        dl->AddImageRounded(texture, box.Min, box.Max, uv0, uv1, tint, rounding, corners);
    } else {
        dl->AddImage(texture, box.Min, box.Max, uv0, uv1, tint);
    }
}

}  // namespace rs::ui::draw
