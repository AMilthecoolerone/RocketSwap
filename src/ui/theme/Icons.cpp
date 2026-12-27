#include "ui/theme/Icons.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <unordered_map>
#include <vector>

namespace rs::icons {
namespace {

constexpr float kDesignSize = 24.0f;
constexpr int kCurveSegments = 14;

struct SubPath {
    std::vector<ImVec2> points;
    bool closed = false;
};

struct Glyph {
    std::vector<SubPath> subPaths;
};

// ---------------------------------------------------------------------------
// Minimal SVG path parser
//
// Supports the subset the icon set uses: M/m L/l H/h V/v C/c S/s Q/q T/t A/a Z.
// Curves are flattened to polylines at the fixed resolution above, which is
// ample for a 24px design grid rendered up to ~48px.
// ---------------------------------------------------------------------------

class PathParser {
public:
    explicit PathParser(const char* data, float arcStep = 3.14159265358979f / 8.0f)
        : cursor_(data), arcStep_(arcStep) {}

    Glyph Parse() {
        char command = 0;
        while (SkipSeparators(), *cursor_ != '\0') {
            if (std::isalpha(static_cast<unsigned char>(*cursor_)) != 0) {
                command = *cursor_++;
            } else if (command == 'M') {
                command = 'L';  // implicit lineto after a moveto
            } else if (command == 'm') {
                command = 'l';
            } else if (command == 0) {
                break;  // malformed data: bail rather than spin
            }
            if (!Execute(command)) {
                break;
            }
        }
        Flush();
        return std::move(glyph_);
    }

private:
    bool Execute(char command) {
        switch (command) {
            case 'M': MoveTo(ReadPoint(false)); return true;
            case 'm': MoveTo(ReadPoint(true)); return true;
            case 'L': LineTo(ReadPoint(false)); return true;
            case 'l': LineTo(ReadPoint(true)); return true;
            case 'H': LineTo(ImVec2(ReadNumber(), current_.y)); return true;
            case 'h': LineTo(ImVec2(current_.x + ReadNumber(), current_.y)); return true;
            case 'V': LineTo(ImVec2(current_.x, ReadNumber())); return true;
            case 'v': LineTo(ImVec2(current_.x, current_.y + ReadNumber())); return true;
            case 'C': case 'c': {
                const bool rel = command == 'c';
                const ImVec2 c1 = ReadPoint(rel);
                const ImVec2 c2 = ReadPoint(rel);
                const ImVec2 end = ReadPoint(rel);
                CubicTo(c1, c2, end);
                return true;
            }
            case 'S': case 's': {
                const bool rel = command == 's';
                const ImVec2 c1 = Reflected();
                const ImVec2 c2 = ReadPoint(rel);
                const ImVec2 end = ReadPoint(rel);
                CubicTo(c1, c2, end);
                return true;
            }
            case 'Q': case 'q': {
                const bool rel = command == 'q';
                const ImVec2 c = ReadPoint(rel);
                const ImVec2 end = ReadPoint(rel);
                QuadraticTo(c, end);
                return true;
            }
            case 'T': case 't': {
                const ImVec2 c = ReflectedQuadratic();
                const ImVec2 end = ReadPoint(command == 't');
                QuadraticTo(c, end);
                return true;
            }
            case 'A': case 'a': {
                const bool rel = command == 'a';
                const float rx = ReadNumber();
                const float ry = ReadNumber();
                const float rotation = ReadNumber();
                const bool largeArc = ReadFlag();
                const bool sweep = ReadFlag();
                const ImVec2 end = ReadPoint(rel);
                ArcTo(rx, ry, rotation, largeArc, sweep, end);
                return true;
            }
            case 'Z': case 'z':
                CloseSubPath();
                return true;
            default:
                return false;
        }
    }

    // -- geometry ---------------------------------------------------------

    void MoveTo(const ImVec2& point) {
        Flush();
        current_ = point;
        subPathStart_ = point;
        active_.points.push_back(point);
        lastCubicControl_ = point;
        lastQuadControl_ = point;
    }

    void LineTo(const ImVec2& point) {
        EnsureStarted();
        active_.points.push_back(point);
        current_ = point;
        lastCubicControl_ = point;
        lastQuadControl_ = point;
    }

    void CubicTo(const ImVec2& c1, const ImVec2& c2, const ImVec2& end) {
        EnsureStarted();
        const ImVec2 p0 = current_;
        for (int i = 1; i <= kCurveSegments; ++i) {
            const float t = static_cast<float>(i) / kCurveSegments;
            const float u = 1.0f - t;
            const float w0 = u * u * u;
            const float w1 = 3.0f * u * u * t;
            const float w2 = 3.0f * u * t * t;
            const float w3 = t * t * t;
            active_.points.push_back(ImVec2(w0 * p0.x + w1 * c1.x + w2 * c2.x + w3 * end.x,
                                            w0 * p0.y + w1 * c1.y + w2 * c2.y + w3 * end.y));
        }
        current_ = end;
        lastCubicControl_ = c2;
        lastQuadControl_ = end;
    }

    void QuadraticTo(const ImVec2& c, const ImVec2& end) {
        EnsureStarted();
        const ImVec2 p0 = current_;
        for (int i = 1; i <= kCurveSegments; ++i) {
            const float t = static_cast<float>(i) / kCurveSegments;
            const float u = 1.0f - t;
            active_.points.push_back(ImVec2(u * u * p0.x + 2.0f * u * t * c.x + t * t * end.x,
                                            u * u * p0.y + 2.0f * u * t * c.y + t * t * end.y));
        }
        current_ = end;
        lastQuadControl_ = c;
        lastCubicControl_ = end;
    }

    // Endpoint -> centre parameterisation, per SVG 1.1 appendix F.6.5.
    void ArcTo(float rx, float ry, float rotationDeg, bool largeArc, bool sweep,
               const ImVec2& end) {
        EnsureStarted();
        const ImVec2 start = current_;
        if (rx == 0.0f || ry == 0.0f) {
            LineTo(end);
            return;
        }
        rx = std::fabs(rx);
        ry = std::fabs(ry);

        const float phi = rotationDeg * 3.14159265358979f / 180.0f;
        const float cosPhi = std::cos(phi);
        const float sinPhi = std::sin(phi);

        const float dx2 = (start.x - end.x) * 0.5f;
        const float dy2 = (start.y - end.y) * 0.5f;
        const float x1p = cosPhi * dx2 + sinPhi * dy2;
        const float y1p = -sinPhi * dx2 + cosPhi * dy2;

        // Scale the radii up if they are too small to span the chord.
        const float lambda = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
        if (lambda > 1.0f) {
            const float s = std::sqrt(lambda);
            rx *= s;
            ry *= s;
        }

        const float rxSq = rx * rx;
        const float rySq = ry * ry;
        const float numerator =
            std::max(0.0f, rxSq * rySq - rxSq * y1p * y1p - rySq * x1p * x1p);
        const float denominator = rxSq * y1p * y1p + rySq * x1p * x1p;
        float coefficient = denominator > 0.0f ? std::sqrt(numerator / denominator) : 0.0f;
        if (largeArc == sweep) {
            coefficient = -coefficient;
        }

        const float cxp = coefficient * rx * y1p / ry;
        const float cyp = -coefficient * ry * x1p / rx;
        const ImVec2 center(cosPhi * cxp - sinPhi * cyp + (start.x + end.x) * 0.5f,
                            sinPhi * cxp + cosPhi * cyp + (start.y + end.y) * 0.5f);

        const auto angle = [](float ux, float uy, float vx, float vy) {
            const float dot = ux * vx + uy * vy;
            const float len = std::sqrt((ux * ux + uy * uy) * (vx * vx + vy * vy));
            float a = len > 0.0f ? std::acos(std::clamp(dot / len, -1.0f, 1.0f)) : 0.0f;
            if (ux * vy - uy * vx < 0.0f) {
                a = -a;
            }
            return a;
        };

        const float ux = (x1p - cxp) / rx;
        const float uy = (y1p - cyp) / ry;
        const float vx = (-x1p - cxp) / rx;
        const float vy = (-y1p - cyp) / ry;

        const float startAngle = angle(1.0f, 0.0f, ux, uy);
        float sweepAngle = angle(ux, uy, vx, vy);
        if (!sweep && sweepAngle > 0.0f) {
            sweepAngle -= 2.0f * 3.14159265358979f;
        } else if (sweep && sweepAngle < 0.0f) {
            sweepAngle += 2.0f * 3.14159265358979f;
        }

        const int segments = std::max(
            2, static_cast<int>(std::ceil(std::fabs(sweepAngle) / arcStep_)));
        for (int i = 1; i <= segments; ++i) {
            const float t = startAngle + sweepAngle * (static_cast<float>(i) / segments);
            const float ct = std::cos(t);
            const float st = std::sin(t);
            active_.points.push_back(
                ImVec2(center.x + rx * ct * cosPhi - ry * st * sinPhi,
                       center.y + rx * ct * sinPhi + ry * st * cosPhi));
        }
        current_ = end;
        lastCubicControl_ = end;
        lastQuadControl_ = end;
    }

    void CloseSubPath() {
        while (active_.points.size() > 1) {
            const ImVec2& a = active_.points.front();
            const ImVec2& b = active_.points.back();
            const float dx = b.x - a.x;
            const float dy = b.y - a.y;
            if (dx * dx + dy * dy < 1e-4f) {
                active_.points.pop_back();
            } else {
                break;
            }
        }
        if (!active_.points.empty()) {
            active_.closed = true;
            glyph_.subPaths.push_back(std::move(active_));
            active_ = SubPath{};
        }
        current_ = subPathStart_;
    }

    void EnsureStarted() {
        if (active_.points.empty()) {
            active_.points.push_back(current_);
        }
    }

    void Flush() {
        if (active_.points.size() > 1) {
            glyph_.subPaths.push_back(std::move(active_));
        }
        active_ = SubPath{};
    }

    ImVec2 Reflected() const {
        return ImVec2(2.0f * current_.x - lastCubicControl_.x,
                      2.0f * current_.y - lastCubicControl_.y);
    }

    ImVec2 ReflectedQuadratic() const {
        return ImVec2(2.0f * current_.x - lastQuadControl_.x,
                      2.0f * current_.y - lastQuadControl_.y);
    }

    // -- tokenising -------------------------------------------------------

    void SkipSeparators() {
        while (*cursor_ == ' ' || *cursor_ == ',' || *cursor_ == '\t' || *cursor_ == '\n' ||
               *cursor_ == '\r') {
            ++cursor_;
        }
    }

    float ReadNumber() {
        SkipSeparators();
        char* endPtr = nullptr;
        const float value = std::strtof(cursor_, &endPtr);
        if (endPtr == cursor_) {
            ++cursor_;  // never stall on unparseable input
            return 0.0f;
        }
        cursor_ = endPtr;
        return value;
    }

    // Arc flags may be written without separators ("0 1 1-3 0"), so they are
    // read one character at a time rather than as full numbers.
    bool ReadFlag() {
        SkipSeparators();
        const bool value = *cursor_ == '1';
        if (*cursor_ == '0' || *cursor_ == '1') {
            ++cursor_;
        }
        return value;
    }

    ImVec2 ReadPoint(bool relative) {
        const float x = ReadNumber();
        const float y = ReadNumber();
        return relative ? ImVec2(current_.x + x, current_.y + y) : ImVec2(x, y);
    }

    const char* cursor_;
    float arcStep_;
    Glyph glyph_;
    SubPath active_;
    ImVec2 current_{0.0f, 0.0f};
    ImVec2 subPathStart_{0.0f, 0.0f};
    ImVec2 lastCubicControl_{0.0f, 0.0f};
    ImVec2 lastQuadControl_{0.0f, 0.0f};
};

// ---------------------------------------------------------------------------
// Path data — a single 24x24 outline grid, 1.5 stroke, round terminals.
// ---------------------------------------------------------------------------

const char* PathData(Icon icon) {
    switch (icon) {
        // -- navigation --------------------------------------------------
        case Icon::Dashboard:
            return "M2.25 12 11.204 3.045c.44-.439 1.152-.439 1.591 0L21.75 12"
                   "M4.5 9.75v10.125c0 .621.504 1.125 1.125 1.125H9.75v-4.875c0-.621.504-1.125 "
                   "1.125-1.125h2.25c.621 0 1.125.504 1.125 1.125V21h4.125c.621 0 1.125-.504 "
                   "1.125-1.125V9.75M8.25 21h8.25";
        case Icon::Swap:
        case Icon::Refresh:
            return "M16.023 9.348h4.992v-.001M2.985 19.644v-4.992m0 0h4.992m-4.993 0 3.181 "
                   "3.183a8.25 8.25 0 0 0 13.803-3.7M4.031 9.865a8.25 8.25 0 0 1 "
                   "13.803-3.7l3.181 3.182m0-4.991v4.99";
        case Icon::Equip:
            return "M10.5 6h9.75M10.5 6a1.5 1.5 0 1 1-3 0m3 0a1.5 1.5 0 1 0-3 0"
                   "M3.75 6H7.5m3 12h9.75m-9.75 0a1.5 1.5 0 0 1-3 0m3 0a1.5 1.5 0 0 0-3 0"
                   "m-3.75 0H7.5m9-6h3.75m-3.75 0a1.5 1.5 0 0 1-3 0m3 0a1.5 1.5 0 0 0-3 0"
                   "m-9.75 0h9.75";
        case Icon::Titles:
            return "M9.568 3H5.25A2.25 2.25 0 0 0 3 5.25v4.318c0 .597.237 1.17.659 1.591l9.581 "
                   "9.581c.699.699 1.78.872 2.607.33a18.095 18.095 0 0 0 "
                   "5.223-5.223c.542-.827.369-1.908-.33-2.607L11.16 3.66A2.25 2.25 0 0 0 9.568 3Z"
                   "M7.65 6.75a.9.9 0 1 1-1.8 0 .9.9 0 0 1 1.8 0Z";
        case Icon::Workshop:
            return "M9 6.75V15m6-6v8.25m.503 3.498 4.875-2.437c.381-.19.622-.58.622-1.006V4.82c0"
                   "-.836-.88-1.38-1.628-1.006l-3.869 1.934c-.317.159-.69.159-1.006 0L9.503 "
                   "3.252a1.125 1.125 0 0 0-1.006 0L3.622 5.689C3.24 5.88 3 6.27 3 6.695V19.18c0 "
                   ".836.88 1.38 1.628 1.006l3.869-1.934c.317-.159.69-.159 1.006 0l4.994 "
                   "2.497c.317.158.69.158 1.006 0Z";
        case Icon::Tracker:
            return "M3.75 3v16.5A1.5 1.5 0 0 0 5.25 21h15.75M7.5 15.75l3.75-4.5 3 2.75 4.5-6.25";
        case Icon::Overlays:
            return "M12 3 3.75 7.125 12 11.25l8.25-4.125L12 3ZM3.75 12 12 16.125 20.25 12"
                   "M3.75 16.875 12 21l8.25-4.125";
        case Icon::Users:
            // Two people: a friend list.
            return "M15.5 20v-1.5a3.5 3.5 0 0 0-3.5-3.5H6.5A3.5 3.5 0 0 0 3 18.5V20"
                   "M12.75 8a3.5 3.5 0 1 1-7 0 3.5 3.5 0 0 1 7 0Z"
                   "M21 20v-1.5a3.5 3.5 0 0 0-2.75-3.42"
                   "M15.25 4.6a3.5 3.5 0 0 1 0 6.8";
        case Icon::Sticker:
            // Paintbrush: designing a decal.
            return "M18.5 3.5a2.12 2.12 0 0 1 3 3L13 15l-3-3 8.5-8.5Z"
                   "M10 12c-2.2 0-4 1.8-4 4 0 1.5-1 2.5-2.5 3 1.2.9 2.6 1.5 4.2 1.5 3.1 0 5.3-2.3 5.3-5.5";
        case Icon::Undo:
            return "M9 14L4 9l5-5"
                   "M4 9h10.5a5.5 5.5 0 0 1 0 11H11";
        case Icon::Redo:
            return "M15 14l5-5-5-5"
                   "M20 9H9.5a5.5 5.5 0 0 0 0 11H13";
        case Icon::Eraser:
            return "M20 20H7.5L3.3 15.8a1.5 1.5 0 0 1 0-2.1L13.2 3.8a1.5 1.5 0 0 1 2.1 0l4.9 4.9a1.5 1.5 0 0 1 0 2.1L10.5 20"
                   "M8.5 8.5l7 7";
        case Icon::PaintBucket:
            return "M19 11L11 3 2.6 11.4a2 2 0 0 0 0 2.8l5.2 5.2a2 2 0 0 0 2.8 0Z"
                   "M5 2l5 5"
                   "M2 13h15"
                   "M22 20a2 2 0 1 1-4 0c0-1.6 1.7-2.4 2-4 .3 1.6 2 2.4 2 4Z";
        case Icon::Eyedropper:
            return "M2 22l1-1h3l9-9"
                   "M3 21v-3l9-9"
                   "M15 6l3.4-3.4a2.1 2.1 0 1 1 3 3L18 9l.4.4a2.1 2.1 0 1 1-3 3l-3.8-3.8a2.1 2.1 0 1 1 3-3l.4.4Z";
        case Icon::Orbit:
            return "M2.5 12a9.5 3.75 0 1 0 19 0 9.5 3.75 0 1 0-19 0Z"
                   "M15 12a3 3 0 1 1-6 0 3 3 0 0 1 6 0Z";
        case Icon::Image:
            return "M5 3h14a2 2 0 0 1 2 2v14a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2Z"
                   "M10.5 9a1.5 1.5 0 1 1-3 0 1.5 1.5 0 0 1 3 0Z"
                   "M21 15l-5-5L5 21";
        case Icon::Layers:
            return "M12 2.5L2.5 7.25 12 12l9.5-4.75L12 2.5Z"
                   "M2.5 16.75L12 21.5l9.5-4.75"
                   "M2.5 12L12 16.75 21.5 12";
        case Icon::EyeOff:
            return "M3 3l18 18"
                   "M10.6 5.85A9.6 9.6 0 0 1 12 5.75c5.8 0 9.5 6.25 9.5 6.25a17 17 0 0 1-2.6 3.3"
                   "M6.6 6.65C4 8.4 2.5 12 2.5 12S6.2 18.25 12 18.25c1.8 0 3.4-.6 4.8-1.5"
                   "M9.9 9.9a3 3 0 0 0 4.2 4.2";
        case Icon::Robot:
            // Bot head with antenna.
            return "M6.5 7.5h11A2.5 2.5 0 0 1 20 10v7a2.5 2.5 0 0 1-2.5 2.5h-11A2.5 2.5 0 0 1 4 17v-7A2.5 2.5 0 0 1 6.5 7.5Z"
                   "M12 4.25V7.5"
                   "M12.9 3.35a.9.9 0 1 1-1.8 0 .9.9 0 0 1 1.8 0Z"
                   "M2 12.5v2.5M22 12.5v2.5"
                   "M9 12v2M15 12v2";
        case Icon::Gift:
            return "M4 8h16v4H4V8ZM5.5 12v8.5h13V12M12 8v12.5"
                   "M12 8C11 4.5 8.5 3 7.25 4.25C6 5.5 7.5 8 12 8M12 8C13 4.5 15.5 3 16.75 4.25C18 5.5 16.5 8 12 8";
        case Icon::Heart:
            return "M20.84 4.61C18.89 2.66 15.73 2.66 13.78 4.61L12 6.39L10.22 4.61"
                   "C8.27 2.66 5.11 2.66 3.16 4.61C1.21 6.56 1.21 9.72 3.16 11.67"
                   "L12 20.51L20.84 11.67C22.79 9.72 22.79 6.56 20.84 4.61Z";
        case Icon::Misc:
            return "M13 12a1 1 0 1 1-2 0 1 1 0 1 1 2 0Z"
                   "M20 12a1 1 0 1 1-2 0 1 1 0 1 1 2 0Z"
                   "M6 12a1 1 0 1 1-2 0 1 1 0 1 1 2 0Z";
        case Icon::Presets:
            return "M13.0607 8.11097 14.4749 9.52518C17.2086 12.2589 17.2086 16.691 "
                   "14.4749 19.4247L14.1214 19.7782C11.3877 22.5119 6.95555 22.5119 "
                   "4.22188 19.7782 1.48821 17.0446 1.48821 12.6124 4.22188 9.87874L5.6361 "
                   "11.293C3.68348 13.2456 3.68348 16.4114 5.6361 18.364 7.58872 20.3166 "
                   "10.7545 20.3166 12.7072 18.364L13.0607 18.0105C15.0133 16.0578 "
                   "15.0133 12.892 13.0607 10.9394L11.6465 9.52518 13.0607 8.11097Z"
                   "M19.7782 14.1214 18.364 12.7072C20.3166 10.7545 20.3166 7.58872 "
                   "18.364 5.6361 16.4114 3.68348 13.2456 3.68348 11.293 5.6361L10.9394 "
                   "5.98965C8.98678 7.94227 8.98678 11.1081 10.9394 13.0607L12.3536 "
                   "14.4749 10.9394 15.8891 9.52518 14.4749C6.79151 11.7413 6.79151 "
                   "7.30911 9.52518 4.57544L9.87874 4.22188C12.6124 1.48821 17.0446 "
                   "1.48821 19.7782 4.22188 22.5119 6.95555 22.5119 11.3877 19.7782 14.1214Z";
        case Icon::Grid:
            return "M5.25 4h3.5a1.25 1.25 0 0 1 1.25 1.25v3.5a1.25 1.25 0 0 1-1.25 1.25h-3.5a1.25 "
                   "1.25 0 0 1-1.25-1.25v-3.5A1.25 1.25 0 0 1 5.25 4Z"
                   "M15.25 4h3.5a1.25 1.25 0 0 1 1.25 1.25v3.5a1.25 1.25 0 0 1-1.25 1.25h-3.5a1.25 "
                   "1.25 0 0 1-1.25-1.25v-3.5A1.25 1.25 0 0 1 15.25 4Z"
                   "M5.25 14h3.5a1.25 1.25 0 0 1 1.25 1.25v3.5a1.25 1.25 0 0 1-1.25 1.25h-3.5a1.25 "
                   "1.25 0 0 1-1.25-1.25v-3.5A1.25 1.25 0 0 1 5.25 14Z"
                   "M15.25 14h3.5a1.25 1.25 0 0 1 1.25 1.25v3.5a1.25 1.25 0 0 1-1.25 "
                   "1.25h-3.5a1.25 1.25 0 0 1-1.25-1.25v-3.5A1.25 1.25 0 0 1 15.25 14Z";
        case Icon::Launch:
            return "M5.25 5.653c0-.856.917-1.398 1.667-.986l11.54 6.347a1.125 1.125 0 0 1 0 "
                   "1.972l-11.54 6.347a1.125 1.125 0 0 1-1.667-.986V5.653Z";
        case Icon::Settings:
            return "M10.343 3.94c.09-.542.56-.94 1.11-.94h1.093c.55 0 1.02.398 1.11.94l.149.894c"
                   ".07.424.384.764.78.93.398.164.855.142 1.205-.108l.737-.527a1.125 1.125 0 0 1 "
                   "1.45.12l.773.774c.39.389.44 1.002.12 1.45l-.527.737c-.25.35-.272.806-.107 "
                   "1.204.165.397.505.71.93.78l.893.15c.543.09.94.559.94 "
                   "1.109v1.094c0 .55-.397 1.02-.94 1.11l-.894.149c-.424.07-.764.383-.929.78-.165"
                   ".398-.143.854.107 1.204l.527.738c.32.447.269 1.06-.12 1.45l-.774.773a1.125 "
                   "1.125 0 0 1-1.449.12l-.738-.527c-.35-.25-.806-.272-1.203-.107-.398.165-.71"
                   ".505-.781.929l-.149.894c-.09.542-.56.94-1.11.94h-1.094c-.55 0-1.019-.398-1.11"
                   "-.94l-.148-.894c-.071-.424-.384-.764-.781-.93-.398-.164-.854-.142-1.204.108l"
                   "-.738.527c-.447.32-1.06.269-1.45-.12l-.773-.774a1.125 1.125 0 0 1-.12-1.45l"
                   ".527-.737c.25-.35.272-.806.108-1.204-.165-.397-.506-.71-.93-.78l-.894-.15c"
                   "-.542-.09-.94-.56-.94-1.109v-1.094c0-.55.398-1.02.94-1.11l.894-.149c.424-.07"
                   ".765-.383.93-.78.165-.398.143-.854-.108-1.204l-.526-.738a1.125 1.125 0 0 1 "
                   ".12-1.45l.773-.773a1.125 1.125 0 0 1 1.45-.12l.737.527c.35.25.807.272 "
                   "1.204.107.397-.165.71-.505.78-.929l.15-.894ZM15 12a3 3 0 1 1-6 0 3 3 0 0 1 6 0Z";
        case Icon::ConsoleNav:
            return "M8.25 9.75 10.5 12l-2.25 2.25m3.75 0h3.75M3.75 6.75v10.5A2.25 2.25 0 0 0 "
                   "6 19.5h12a2.25 2.25 0 0 0 2.25-2.25V6.75A2.25 2.25 0 0 0 18 4.5H6a2.25 "
                   "2.25 0 0 0-2.25 2.25Z";

        // -- chrome + controls -------------------------------------------
        case Icon::Search:
            return "M17 10.75a6.25 6.25 0 1 1-12.5 0 6.25 6.25 0 0 1 12.5 0ZM15.4 15.4l4.85 4.85";
        case Icon::ChevronDown: return "M5.5 9 12 15.5 18.5 9";
        case Icon::ChevronUp: return "M5.5 15 12 8.5 18.5 15";
        case Icon::ChevronLeft: return "M15 5.5 8.5 12 15 18.5";
        case Icon::ChevronRight: return "M9 5.5 15.5 12 9 18.5";
        case Icon::Check: return "M4.75 12.5 9.5 17.25 19.25 6.75";
        case Icon::Close: return "M6 6l12 12M18 6 6 18";
        case Icon::Plus: return "M12 5v14M5 12h14";
        case Icon::Minus: return "M5 12h14";
        case Icon::Filter:
            return "M3.75 5h16.5l-6.4 7.6v5.65l-3.7 2.1V12.6L3.75 5Z";
        case Icon::Sliders:
            return "M3 8h4M11 8h10M3 16h10M17 16h4M11 8a2 2 0 1 1-4 0 2 2 0 0 1 4 0Z"
                   "M19 16a2 2 0 1 1-4 0 2 2 0 0 1 4 0Z";
        case Icon::List:
            return "M8.5 6.5h11.5M8.5 12H20M8.5 17.5H20"
                   "M5 5.65a.85.85 0 1 1 0 1.7.85.85 0 0 1 0-1.7Z"
                   "M5 11.15a.85.85 0 1 1 0 1.7.85.85 0 0 1 0-1.7Z"
                   "M5 16.65a.85.85 0 1 1 0 1.7.85.85 0 0 1 0-1.7Z";
        case Icon::DotsHorizontal:
            return "M6 10.9a1.1 1.1 0 1 1 0 2.2 1.1 1.1 0 0 1 0-2.2Z"
                   "M12 10.9a1.1 1.1 0 1 1 0 2.2 1.1 1.1 0 0 1 0-2.2Z"
                   "M18 10.9a1.1 1.1 0 1 1 0 2.2 1.1 1.1 0 0 1 0-2.2Z";
        case Icon::ArrowRight: return "M4.5 12h14.5M13.25 6.25 19 12l-5.75 5.75";
        case Icon::ArrowUpRight: return "M7.25 16.75 16.75 7.25M9.5 7.25h7.25v7.25";
        case Icon::ArrowDownRight: return "M7.25 7.25 16.75 16.75M16.75 9.5v7.25H9.5";

        // -- status -------------------------------------------------------
        case Icon::Info:
            return "M12 21a9 9 0 1 0 0-18 9 9 0 0 0 0 18ZM12 11.25v5.25"
                   "M12 7.35a.9.9 0 1 1 0 1.8.9.9 0 0 1 0-1.8Z";
        case Icon::Warning:
            return "M12 9.25v4.25M10.36 4.1 2.6 17.5a1.9 1.9 0 0 0 1.64 2.9h15.52a1.9 1.9 0 0 0 "
                   "1.64-2.9L13.64 4.1a1.9 1.9 0 0 0-3.28 0Z"
                   "M12 16.15a.9.9 0 1 1 0 1.8.9.9 0 0 1 0-1.8Z";
        case Icon::ErrorCircle:
            return "M12 21a9 9 0 1 0 0-18 9 9 0 0 0 0 18ZM9.25 9.25l5.5 5.5M14.75 9.25l-5.5 5.5";
        case Icon::CheckCircle:
            return "M12 21a9 9 0 1 0 0-18 9 9 0 0 0 0 18ZM8.4 12.2l2.5 2.5 4.7-5.5";

        // -- actions + objects -------------------------------------------
        case Icon::ExternalLink:
            return "M13.5 5.5H19v5.5M19 5.5l-8 8M16.5 13.75V18A1.75 1.75 0 0 1 14.75 "
                   "19.75H6A1.75 1.75 0 0 1 4.25 18V9.25A1.75 1.75 0 0 1 6 7.5h4.25";
        case Icon::Download:
            return "M12 3.75v11.25M7.75 11 12 15.25 16.25 11M4.5 19.75h15";
        case Icon::Trash:
            return "M4.5 6.75h15M9.75 6.75V5.5A1.5 1.5 0 0 1 11.25 4h1.5a1.5 1.5 0 0 1 1.5 "
                   "1.5v1.25M6.75 6.75l.72 11.6A1.75 1.75 0 0 0 9.2 20h5.6a1.75 1.75 0 0 0 "
                   "1.73-1.65l.72-11.6M10.25 10.25v6M13.75 10.25v6";
        case Icon::Star:
            return "M12 3.75 14.6 9.1l5.9.86-4.27 4.16 1.01 5.88L12 17.23l-5.24 2.77 "
                   "1.01-5.88L3.5 9.96l5.9-.86L12 3.75Z";
        case Icon::Eye:
            return "M2.5 12S6.2 5.75 12 5.75 21.5 12 21.5 12 17.8 18.25 12 18.25 2.5 12 2.5 12Z"
                   "M15 12a3 3 0 1 1-6 0 3 3 0 0 1 6 0Z";
        case Icon::Folder:
            return "M3.5 7.25A1.75 1.75 0 0 1 5.25 5.5h3.1c.46 0 .9.18 1.24.5l1.4 1.35h7.76a1.75 "
                   "1.75 0 0 1 1.75 1.75v8.65a1.75 1.75 0 0 1-1.75 1.75H5.25a1.75 1.75 0 0 "
                   "1-1.75-1.75V7.25Z";
        case Icon::Copy:
            return "M8.5 8.5V5.75A1.75 1.75 0 0 1 10.25 4h8A1.75 1.75 0 0 1 20 5.75v8A1.75 1.75 "
                   "0 0 1 18.25 15.5H15.5M5.75 8.5h8a1.75 1.75 0 0 1 1.75 1.75v8A1.75 1.75 0 0 1 "
                   "13.75 20h-8A1.75 1.75 0 0 1 4 18.25v-8A1.75 1.75 0 0 1 5.75 8.5Z";
        case Icon::Link:
            return "M10 13.75a3.6 3.6 0 0 0 5.25.36l2.9-2.9a3.6 3.6 0 0 0-5.09-5.09l-1.44 1.44"
                   "M14 10.25a3.6 3.6 0 0 0-5.25-.36l-2.9 2.9a3.6 3.6 0 0 0 5.09 5.09l1.44-1.44";
        case Icon::Palette:
            return "M12 21a9 9 0 0 1 0-18c4.97 0 9 3.58 9 8 0 2.21-1.79 4-4 4h-1.6a1.9 1.9 0 0 0 "
                   "-1.43 3.15A1.9 1.9 0 0 1 12 21Z"
                   "M8 9.35a.95.95 0 1 1 0 1.9.95.95 0 0 1 0-1.9Z"
                   "M12.25 6.6a.95.95 0 1 1 0 1.9.95.95 0 0 1 0-1.9Z"
                   "M16.6 9.35a.95.95 0 1 1 0 1.9.95.95 0 0 1 0-1.9Z";
        case Icon::Globe:
            return "M12 21a9 9 0 1 0 0-18 9 9 0 0 0 0 18ZM3.4 9.25h17.2M3.4 14.75h17.2"
                   "M12 3c-2.6 2.4-4 5.5-4 9s1.4 6.6 4 9c2.6-2.4 4-5.5 4-9s-1.4-6.6-4-9Z";
        case Icon::Clock:
            return "M12 21a9 9 0 1 0 0-18 9 9 0 0 0 0 18ZM12 7.5V12l3.1 1.8";
        case Icon::Bolt:
            return "M13.25 2.75 5.5 13.5h6l-.75 7.75L18.5 10.5h-6l.75-7.75Z";
        case Icon::Lock:
            return "M7.25 10.5V8a4.75 4.75 0 0 1 9.5 0v2.5M5.75 10.5h12.5a1.5 1.5 0 0 1 1.5 "
                   "1.5v7.25a1.5 1.5 0 0 1-1.5 1.5H5.75a1.5 1.5 0 0 1-1.5-1.5V12a1.5 1.5 0 0 1 "
                   "1.5-1.5Z";
        case Icon::Shield:
            return "M12 3.25 4.75 5.9v5.85c0 4.2 3 7.45 7.25 8.75 4.25-1.3 7.25-4.55 "
                   "7.25-8.75V5.9L12 3.25Z";
        case Icon::Bell:
            return "M14.857 17.082a23.848 23.848 0 0 0 5.454-1.31A8.967 8.967 0 0 1 "
                   "18 9.75V9A6 6 0 0 0 6 9v.75a8.967 8.967 0 0 1-2.312 6.022c1.733.64 "
                   "3.56 1.085 5.455 1.31m5.714 0a24.255 24.255 0 0 1-5.714 0m5.714 0a3 "
                   "3 0 1 1-5.714 0M3.124 7.5A8.969 8.969 0 0 1 5.292 3m13.416 0a8.969 "
                   "8.969 0 0 1 2.168 4.5";
        case Icon::User:
            return "M19 21v-2a4 4 0 0 0-4-4H9a4 4 0 0 0-4 4v2"
                   "M16 7a4 4 0 1 1-8 0 4 4 0 0 1 8 0";
        case Icon::Cube:
            return "M12 3.25 20 7.5v9L12 20.75 4 16.5v-9l8-4.25ZM4 7.5l8 4.25 8-4.25M12 11.75v9";
        case Icon::Package:
            return "M12 3l8 4.5v9L12 21l-8-4.5v-9L12 3"
                   "M12 12l8-4.5M12 12v9M12 12 4 7.5M16 5.25l-8 4.5";
        case Icon::Sparkle:
            return "M12 3.25 13.95 8.3 19 10.25 13.95 12.2 12 17.25 10.05 12.2 5 10.25 10.05 "
                   "8.3 12 3.25ZM18 15.25l.85 2.15 2.15.85-2.15.85L18 21.25l-.85-2.15L15 "
                   "18.25l2.15-.85L18 15.25Z";
        case Icon::Pause: return "M9.5 5.5v13M14.5 5.5v13";
        case Icon::Window:
            return "M3.5 6.25A1.75 1.75 0 0 1 5.25 4.5h13.5a1.75 1.75 0 0 1 1.75 1.75v11.5a1.75 "
                   "1.75 0 0 1-1.75 1.75H5.25a1.75 1.75 0 0 1-1.75-1.75V6.25ZM3.5 9h17";
        case Icon::Moon:
            return "M20.5 14.4A8.75 8.75 0 0 1 9.6 3.5a8.75 8.75 0 1 0 10.9 10.9Z";

        // -- domain -------------------------------------------------------
        case Icon::Gamepad:
            // Exact mirrored controller silhouette used by the original
            // RocketSwap navigation, translated into the 24px SVG space.
            return "M12 9.21C14.07 9.21 15.42 9.48 16.05 10.29"
                   "C16.77 11.19 17.04 12.81 16.32 14.07"
                   "C15.87 14.88 14.88 14.97 14.34 14.21"
                   "C13.89 13.53 13.08 13.17 12 13.17"
                   "C10.92 13.17 10.11 13.53 9.66 14.21"
                   "C9.12 14.97 8.13 14.88 7.68 14.07"
                   "C6.96 12.81 7.23 11.19 7.95 10.29"
                   "C8.58 9.48 9.93 9.21 12 9.21Z"
                   "M8.72 11.64H10.61M9.67 10.69V12.58"
                   "M13.35 10.65A.61.61 0 1 1 13.35 11.87A.61.61 0 1 1 13.35 10.65Z"
                   "M14.52 11.82A.61.61 0 1 1 14.52 13.04A.61.61 0 1 1 14.52 11.82Z";
        case Icon::Keyboard:
            return "M3.75 7h16.5a1.25 1.25 0 0 1 1.25 1.25v7.5A1.25 1.25 0 0 1 20.25 17H3.75A1.25 "
                   "1.25 0 0 1 2.5 15.75v-7.5A1.25 1.25 0 0 1 3.75 7ZM8.5 14h7"
                   "M6.5 9.9a.7.7 0 1 1 0 1.4.7.7 0 0 1 0-1.4Z"
                   "M9.5 9.9a.7.7 0 1 1 0 1.4.7.7 0 0 1 0-1.4Z"
                   "M12.5 9.9a.7.7 0 1 1 0 1.4.7.7 0 0 1 0-1.4Z"
                   "M15.5 9.9a.7.7 0 1 1 0 1.4.7.7 0 0 1 0-1.4Z"
                   "M18 9.9a.7.7 0 1 1 0 1.4.7.7 0 0 1 0-1.4Z";
        case Icon::Speedometer:
            return "M4.6 17.25a8.75 8.75 0 1 1 14.8 0M12 12.75l4-4.25"
                   "M12 11.05a1.2 1.2 0 1 1 0 2.4 1.2 1.2 0 0 1 0-2.4Z";
        case Icon::Cpu:
            return "M8.75 8.75h6.5v6.5h-6.5v-6.5ZM6.5 5.5h11a1 1 0 0 1 1 1v11a1 1 0 0 1-1 "
                   "1h-11a1 1 0 0 1-1-1v-11a1 1 0 0 1 1-1ZM9.5 5.5V3M14.5 5.5V3M9.5 21v-2.5"
                   "M14.5 21v-2.5M5.5 9.5H3M5.5 14.5H3M21 9.5h-2.5M21 14.5h-2.5";
        case Icon::Trophy:
            return "M8 4.75h8v4.75a4 4 0 0 1-8 0V4.75ZM8 6.5H5.5v1.25A2.75 2.75 0 0 0 8.25 10.5"
                   "M16 6.5h2.5v1.25a2.75 2.75 0 0 1-2.75 2.75M12 13.5V17M9.25 19.75h5.5M10.5 17h3";

        // -- window chrome (drawn on the same grid for stroke consistency) -
        case Icon::WindowMinimize: return "M6 12h12";
        case Icon::WindowMaximize:
            return "M7 5.75h10A1.25 1.25 0 0 1 18.25 7v10A1.25 1.25 0 0 1 17 18.25H7A1.25 1.25 0 "
                   "0 1 5.75 17V7A1.25 1.25 0 0 1 7 5.75Z";
        case Icon::WindowRestore:
            return "M8.75 8.25V6.5A1.25 1.25 0 0 1 10 5.25h7.25A1.25 1.25 0 0 1 18.5 6.5v7.25A1.25 "
                   "1.25 0 0 1 17.25 15h-1.75M6.75 8.75h7.5A1.25 1.25 0 0 1 15.5 10v7.5a1.25 1.25 "
                   "0 0 1-1.25 1.25h-7.5A1.25 1.25 0 0 1 5.5 17.5V10a1.25 1.25 0 0 1 1.25-1.25Z";
        case Icon::WindowClose: return "M6.75 6.75 17.25 17.25M17.25 6.75 6.75 17.25";
        case Icon::Clipboard:
            return "M9 5H7a2 2 0 0 0-2 2v12a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2V7a2 2 0 0 0-2-2h-2"
                   "M9 5a2 2 0 0 1 2-2h2a2 2 0 0 1 2 2a2 2 0 0 1-2 2h-2a2 2 0 0 1-2-2Z";
        case Icon::Wrench:
            return "M14.7 6.3a1 1 0 0 0 0 1.4l1.6 1.6a1 1 0 0 0 1.4 0l3.1-3.1a5.5 5.5 0 0 1-7.4 7.4"
                   "l-6.6 6.6a2 2 0 1 1-2.8-2.8l6.6-6.6a5.5 5.5 0 0 1 7.4-7.4l-3.3 2.9Z";
        case Icon::Discord:
            return "M8.5 7.2c-1.8.5-3.2 1.3-4.3 2.3-.9 2.4-1.3 5-1.2 7.5 1.4 1.1 3 1.8 4.7 2.2l.9-1.5c-.6-.2-1.2-.5-1.7-.8"
                   "M15.5 7.2c1.8.5 3.2 1.3 4.3 2.3.9 2.4 1.3 5 1.2 7.5-1.4 1.1-3 1.8-4.7 2.2l-.9-1.5c.6-.2 1.2-.5 1.7-.8"
                   "M8.5 7.2a12 12 0 0 1 7 0M7.2 16.9a12.5 12.5 0 0 0 9.6 0"
                   "M9.2 12.3a1.2 1.2 0 1 1 0 2.4 1.2 1.2 0 0 1 0-2.4Z"
                   "M14.8 12.3a1.2 1.2 0 1 1 0 2.4 1.2 1.2 0 0 1 0-2.4Z";

        case Icon::None:
        case Icon::COUNT_:
        default:
            return nullptr;
    }
}

const Glyph* Lookup(Icon icon) {
    static std::unordered_map<int, Glyph> cache;
    const int key = static_cast<int>(icon);
    const auto it = cache.find(key);
    if (it != cache.end()) {
        return &it->second;
    }
    const char* data = PathData(icon);
    if (data == nullptr) {
        return nullptr;
    }
    PathParser parser(data, 3.14159265358979f / 8.0f);
    return &cache.emplace(key, parser.Parse()).first->second;
}

}  // namespace

void Draw(ImDrawList* drawList, Icon icon, const ImVec2& topLeft, float size, ImU32 color,
          float thickness) {
    if (drawList == nullptr || icon == Icon::None) {
        return;
    }
    if (icon == Icon::WindowMinimize || icon == Icon::WindowMaximize ||
        icon == Icon::WindowRestore || icon == Icon::WindowClose) {
        const float side = std::max(8.0f, std::round(size * 0.625f));
        const float weight = std::max(1.0f, std::round(thickness > 0.0f ? thickness : 1.0f));
        const float x = std::round(topLeft.x + (size - side) * 0.5f);
        const float y = std::round(topLeft.y + (size - side) * 0.5f);
        if (icon == Icon::WindowMinimize) {
            const float cy = std::round(y + (side - weight) * 0.5f);
            drawList->AddRectFilled(ImVec2(x, cy), ImVec2(x + side, cy + weight), color);
        } else if (icon == Icon::WindowMaximize) {
            drawList->AddRectFilled(ImVec2(x, y), ImVec2(x + side, y + weight), color);
            drawList->AddRectFilled(ImVec2(x, y + side - weight), ImVec2(x + side, y + side), color);
            drawList->AddRectFilled(ImVec2(x, y + weight), ImVec2(x + weight, y + side - weight), color);
            drawList->AddRectFilled(ImVec2(x + side - weight, y + weight),
                                    ImVec2(x + side, y + side - weight), color);
        } else if (icon == Icon::WindowRestore) {
            const float gap = std::max(2.0f, std::round(side * 0.22f));
            const float box = side - gap;
            // Back top-right window frame
            const float bx = x + gap;
            const float by = y;
            drawList->AddRectFilled(ImVec2(bx, by), ImVec2(bx + box, by + weight), color);
            drawList->AddRectFilled(ImVec2(bx + box - weight, by + weight), ImVec2(bx + box, by + box), color);
            drawList->AddRectFilled(ImVec2(bx, by + weight), ImVec2(bx + weight, by + gap), color);
            drawList->AddRectFilled(ImVec2(bx + box - gap, by + box - weight), ImVec2(bx + box - weight, by + box), color);
            // Front bottom-left window frame
            const float fx = x;
            const float fy = y + gap;
            drawList->AddRectFilled(ImVec2(fx, fy), ImVec2(fx + box, fy + weight), color);
            drawList->AddRectFilled(ImVec2(fx, fy + box - weight), ImVec2(fx + box, fy + box), color);
            drawList->AddRectFilled(ImVec2(fx, fy + weight), ImVec2(fx + weight, fy + box - weight), color);
            drawList->AddRectFilled(ImVec2(fx + box - weight, fy + weight), ImVec2(fx + box, fy + box - weight), color);
        } else {
            drawList->AddLine(ImVec2(x + 0.5f, y + 0.5f), ImVec2(x + side - 0.5f, y + side - 0.5f), color, weight);
            drawList->AddLine(ImVec2(x + side - 0.5f, y + 0.5f), ImVec2(x + 0.5f, y + side - 0.5f), color, weight);
        }
        return;
    }

    const float scale = size / kDesignSize;
    if (thickness <= 0.0f) {
        const float sourceStroke = icon == Icon::Presets ? 2.3f : icon == Icon::Misc ? 2.0f : 1.5f;
        thickness = std::max(1.15f, sourceStroke * scale);
    }

    if (icon == Icon::Launch) {
        // Crisp, optically centered play triangle with clean mitered vertices.
        const auto pt = [&](float px, float py) {
            return ImVec2(topLeft.x + px * scale, topLeft.y + py * scale);
        };
        const ImVec2 tri[3] = {pt(6.5f, 4.75f), pt(19.25f, 12.0f), pt(6.5f, 19.25f)};
        drawList->AddPolyline(tri, 3, color, thickness, ImDrawFlags_Closed);
        return;
    }

    if (icon == Icon::ConsoleNav) {
        // Crisp terminal frame with clean >_ prompt proportions.
        const float padX = std::round(3.25f * scale);
        const float padY = std::round(4.25f * scale);
        const ImVec2 rMin(std::round(topLeft.x + padX) + 0.5f, std::round(topLeft.y + padY) + 0.5f);
        const ImVec2 rMax(std::round(topLeft.x + size - padX) - 0.5f, std::round(topLeft.y + size - padY) - 0.5f);
        const float rounding = std::max(2.0f, std::round(2.5f * scale));
        drawList->PathRect(rMin, rMax, rounding);
        drawList->PathStroke(color, thickness, ImDrawFlags_Closed);

        const auto pt = [&](float px, float py) {
            return ImVec2(topLeft.x + px * scale, topLeft.y + py * scale);
        };
        const ImVec2 chev[3] = {pt(7.5f, 9.25f), pt(10.5f, 12.0f), pt(7.5f, 14.75f)};
        drawList->AddPolyline(chev, 3, color, thickness, 0);
        const float cy = std::round(topLeft.y + 14.75f * scale) + 0.5f;
        drawList->AddLine(ImVec2(std::round(topLeft.x + 12.0f * scale), cy),
                          ImVec2(std::round(topLeft.x + 16.5f * scale), cy), color, thickness);
        return;
    }

    const Glyph* glyph = Lookup(icon);
    if (glyph == nullptr || glyph->subPaths.empty()) {
        return;
    }
    const float radius = thickness * 0.5f;

    if (icon == Icon::Heart) {
        const auto point = [&](float x, float y) { return ImVec2(topLeft.x + x * scale, topLeft.y + y * scale); };
        drawList->PathLineTo(point(12, 20.5f));
        drawList->PathBezierCubicCurveTo(point(9, 18), point(3, 13.5f), point(3, 8.5f));
        drawList->PathBezierCubicCurveTo(point(3, 2.5f), point(9, 1.5f), point(12, 6));
        drawList->PathBezierCubicCurveTo(point(15, 1.5f), point(21, 2.5f), point(21, 8.5f));
        drawList->PathBezierCubicCurveTo(point(21, 13.5f), point(15, 18), point(12, 20.5f));
        // The closing stroke supplies the final segment without a duplicate vertex.
        drawList->_Path.pop_back();
        drawList->PathStroke(color, thickness, ImDrawFlags_Closed);
        return;
    }

    std::vector<ImVec2> transformed;
    for (const SubPath& subPath : glyph->subPaths) {
        if (subPath.points.size() < 2) {
            continue;
        }
        transformed.clear();
        transformed.reserve(subPath.points.size());
        for (const ImVec2& point : subPath.points) {
            const ImVec2 screen(topLeft.x + point.x * scale, topLeft.y + point.y * scale);
            transformed.push_back(screen);
        }
        if (transformed.size() < 2) continue;
        if (icon == Icon::Presets && subPath.closed) {
            drawList->AddConcavePolyFilled(transformed.data(),
                                           static_cast<int>(transformed.size()), color);
            continue;
        }
        drawList->AddPolyline(transformed.data(), static_cast<int>(transformed.size()), color,
                              thickness, subPath.closed ? ImDrawFlags_Closed : 0);
        if (!subPath.closed && radius > 0.55f) {
            // Round terminals, matching the source icon set.
            drawList->AddCircleFilled(transformed.front(), radius, color, 8);
            drawList->AddCircleFilled(transformed.back(), radius, color, 8);
        }
    }
}

void DrawCentered(ImDrawList* drawList, Icon icon, const ImVec2& center, float size, ImU32 color,
                  float thickness) {
    Draw(drawList, icon, ImVec2(std::round(center.x - size * 0.5f),
                                std::round(center.y - size * 0.5f)),
         size, color, thickness);
}

}  // namespace rs::icons
