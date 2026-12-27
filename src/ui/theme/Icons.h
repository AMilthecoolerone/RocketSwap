// Vector icon set.
//
// Icons are stored as 24x24 SVG outline path data and stroked straight into an
// ImDrawList, so they stay sharp at any DPI, tint with the theme, and animate
// without needing a bitmap atlas. Stroke weight is uniform across the set.
#pragma once

#include <imgui.h>

namespace rs::icons {

enum class Icon {
    None = 0,

    // Primary navigation
    Dashboard,
    Swap,
    Equip,
    Titles,
    Workshop,
    Tracker,
    Overlays,
    Misc,
    Presets,
    Launch,
    Settings,
    ConsoleNav,

    // Chrome + controls
    Search,
    ChevronDown,
    ChevronUp,
    ChevronLeft,
    ChevronRight,
    Check,
    Close,
    Plus,
    Minus,
    Filter,
    Sliders,
    Grid,
    List,
    DotsHorizontal,
    ArrowRight,
    ArrowUpRight,
    ArrowDownRight,

    // Status + feedback
    Info,
    Warning,
    ErrorCircle,
    CheckCircle,

    // Actions + objects
    Refresh,
    ExternalLink,
    Download,
    Trash,
    Star,
    Eye,
    Folder,
    Copy,
    Clipboard,
    Wrench,
    Discord,
    Link,
    Palette,
    Globe,
    Clock,
    Bolt,
    Lock,
    Shield,
    Bell,
    User,
    Cube,
    Package,
    Sparkle,
    Pause,
    Window,
    Moon,

    // Domain
    Gamepad,
    Keyboard,
    Speedometer,
    Cpu,
    Trophy,

    // Window chrome
    WindowMinimize,
    WindowMaximize,
    WindowRestore,
    WindowClose,

    Heart,
    Users,    // Fake Friends
    Sticker,  // Decal Studio
    Robot,    // RLBot
    // Decal Studio tools
    Undo,
    Redo,
    Eraser,
    PaintBucket,
    Eyedropper,
    Orbit,
    Image,
    Layers,
    EyeOff,
    Gift,  // Crates
    COUNT_
};

// Draws an icon inside a `size` x `size` box whose top-left is `topLeft`.
// A thickness of 0 selects the size-appropriate default stroke weight.
void Draw(ImDrawList* drawList, Icon icon, const ImVec2& topLeft, float size,
          ImU32 color, float thickness = 0.0f);

// Same, positioned by its centre — the common case inside buttons and rows.
void DrawCentered(ImDrawList* drawList, Icon icon, const ImVec2& center, float size,
                  ImU32 color, float thickness = 0.0f);

}  // namespace rs::icons
