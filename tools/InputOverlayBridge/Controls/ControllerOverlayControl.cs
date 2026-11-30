using System.Globalization;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using RLInputOverlay.Input;
using Brush = System.Windows.Media.Brush;
using Color = System.Windows.Media.Color;
using Control = System.Windows.Controls.Control;
using FontFamily = System.Windows.Media.FontFamily;
using Pen = System.Windows.Media.Pen;
using Point = System.Windows.Point;
using Size = System.Windows.Size;
using WpfFlowDirection = System.Windows.FlowDirection;

namespace RLInputOverlay.Controls;

/// <summary>
/// Photo-real controller visualizer using the MIT-licensed artwork from e7d/gamepad-viewer
/// (the same style as gamepadviewer.com). The base controller image is always shown;
/// pressed-state sprites are composited on top, sticks translate with the axes, and
/// triggers fill bottom-up with their analog value.
/// </summary>
public class ControllerOverlayControl : Control
{
    /// <summary>Which controller to draw: Ps4 (DualShock 4), Ps5 (DualSense), or Xbox.</summary>
    public PadStyle Skin { get; set; } = PadStyle.Xbox;

    /// <summary>
    /// Shell color. PS4: black / white / red / blue. PS5 and Xbox: black / white.
    /// Null or unknown picks the skin's default (PS4/Xbox black, PS5 white).
    /// </summary>
    public string? SkinColor { get; set; }

    /// <summary>When set, renders this snapshot instead of live input (used for previews/tests).</summary>
    public PadSnapshot? TestSnapshot { get; set; }

    private SpriteSkin? _art;
    private PadStyle _artStyle;
    private string? _artColor;
    private bool _artResolved;

    private readonly Queue<(float X, float Y, long Ticks)> _lTrail = new();
    private readonly Queue<(float X, float Y, long Ticks)> _rTrail = new();
    private const double TrailSeconds = 0.45;
    private static readonly Typeface AnalogFont = new(new FontFamily("Segoe UI"), FontStyles.Normal, FontWeights.Bold, FontStretches.Normal);

    /// <summary>Named pressed-highlight tints selectable from the overlay menu ("off" = skin default).</summary>
    public static readonly string[] HighlightNames = { "off", "white", "teal", "red", "green", "blue", "purple", "orange" };
    private static readonly Dictionary<string, Brush> _highlightBrushes = new();

    private static Brush? HighlightBrush(string name)
    {
        if (name == "off") return null;
        if (_highlightBrushes.TryGetValue(name, out var cached)) return cached;
        Color? c = name switch
        {
            "white" => Color.FromRgb(0xF2, 0xF3, 0xF5),
            "teal" => Color.FromRgb(0x3E, 0xD8, 0xD2),
            "red" => Color.FromRgb(0xE8, 0x5A, 0x5A),
            "green" => Color.FromRgb(0x6F, 0xD8, 0x5A),
            "blue" => Color.FromRgb(0x5A, 0x9F, 0xE8),
            "purple" => Color.FromRgb(0xB0, 0x7C, 0xF0),
            "orange" => Color.FromRgb(0xF0, 0xA4, 0x4C),
            _ => null,
        };
        if (c is not Color color) return null;
        var b = new SolidColorBrush(Color.FromArgb(150, color.R, color.G, color.B));
        b.Freeze();
        _highlightBrushes[name] = b;
        return b;
    }

    /// <summary>Paints the tint over a sprite's opaque pixels (alpha-masked colorize).</summary>
    private static void DrawTint(DrawingContext dc, ImageSource img, Rect dest, bool flip, Brush tint)
    {
        var mask = new ImageBrush(img);
        if (flip) mask.RelativeTransform = new ScaleTransform(-1, 1, 0.5, 0.5);
        dc.PushOpacityMask(mask);
        dc.DrawRectangle(tint, null, dest);
        dc.Pop();
    }

    public ControllerOverlayControl()
    {
        IsHitTestVisible = false;
        Loaded += (_, _) =>
        {
            if (TestSnapshot is null)
            {
                InputHub.Start();
                CompositionTarget.Rendering += OnFrame;
            }
        };
        Unloaded += (_, _) => CompositionTarget.Rendering -= OnFrame;
    }

    private void OnFrame(object? sender, EventArgs e)
    {
        InputHub.Update();
        InvalidateVisual();
    }

    /// <summary>
    /// Resolves the sprite skin for the current style/color, caching the result.
    /// A failed load (e.g. a missing asset) must never bubble out of the layout or
    /// render pass — an unhandled exception there tears down the whole application —
    /// so we swallow it, cache the miss for this style/color, and render nothing.
    /// </summary>
    private SpriteSkin? Art()
    {
        if (_artResolved && _artStyle == Skin && _artColor == SkinColor)
            return _art;

        try
        {
            _art = SpriteSkin.Get(Skin, SkinColor);
        }
        catch
        {
            _art = null;
        }
        _artStyle = Skin;
        _artColor = SkinColor;
        _artResolved = true;
        InvalidateMeasure();
        return _art;
    }

    protected override Size MeasureOverride(Size constraint)
    {
        var art = Art();
        if (art == null)
            return new Size(
                double.IsInfinity(constraint.Width) ? 0 : constraint.Width,
                double.IsInfinity(constraint.Height) ? 0 : constraint.Height);
        double w = double.IsInfinity(constraint.Width) ? art.W / 2 : constraint.Width;
        double h = double.IsInfinity(constraint.Height) ? art.H / 2 : constraint.Height;
        return new Size(w, h);
    }

    protected override void OnRender(DrawingContext dc)
    {
        var pad = TestSnapshot ?? InputHub.Current;
        var art = Art();
        if (art == null)
            return;

        double s = Math.Min(ActualWidth / art.W, ActualHeight / art.H);
        if (s <= 0 || double.IsNaN(s)) return;
        dc.PushTransform(new TranslateTransform((ActualWidth - art.W * s) / 2, (ActualHeight - art.H * s) / 2));
        dc.PushTransform(new ScaleTransform(s, s));

        bool connected = pad.Connected || TestSnapshot is not null;
        // Skins that ship a dedicated "disconnected" image (DS4/Xbox) show it when no
        // pad is live. DualSense has none, so falling back to the bare base left it
        // with no buttons, d-pad or sticks — draw the live base and its resting parts
        // instead so the controller always looks complete.
        bool showLiveParts = connected || art.Disconnected == null;
        if (showLiveParts)
            dc.DrawImage(art.Base, new Rect(0, 0, art.W, art.H));
        else
            dc.DrawImage(art.Disconnected, new Rect(0, 0, art.W, art.H));

        if (showLiveParts)
        {
            // Motion trails behind the sticks: last ~0.45 s of deflection, fading out.
            if (Settings.ShowTrails)
            {
                RecordTrail(_lTrail, pad.LX, pad.LY);
                RecordTrail(_rTrail, pad.RX, pad.RY);
                DrawTrail(dc, art.LStick, _lTrail);
                DrawTrail(dc, art.RStick, _rTrail);
            }

            Brush? tint = HighlightBrush(Settings.HighlightColor);

            // Sticks (always drawn; translate with axes, swap art when clicked).
            DrawStick(dc, art.LStick, pad.LX, pad.LY, pad.Has(PadButtons.L3), tint);
            DrawStick(dc, art.RStick, pad.RX, pad.RY, pad.Has(PadButtons.R3), tint);

            // Face buttons, d-pad, and pressed-only overlays.
            foreach (var (flag, sprite) in art.Toggles)
            {
                bool on = pad.Has(flag);
                var img = on ? sprite.On : sprite.Off;
                if (img != null)
                {
                    DrawSprite(dc, img, sprite.Dest, sprite.Flip);
                    if (on && tint != null)
                        DrawTint(dc, img, sprite.Dest, sprite.Flip, tint);
                }
            }

            // Analog triggers fill bottom-up.
            DrawTrigger(dc, art.LTrigger, pad.LT, tint);
            DrawTrigger(dc, art.RTrigger, pad.RT, tint);

            // Live numeric trigger values next to the trigger art.
            if (Settings.ShowAnalog)
            {
                DrawAnalogValue(dc, art.LTrigger.Dest, pad.LT, alignRight: false);
                DrawAnalogValue(dc, art.RTrigger.Dest, pad.RT, alignRight: true);
            }
        }

        dc.Pop();
        dc.Pop();
    }

    private static void RecordTrail(Queue<(float X, float Y, long Ticks)> trail, float x, float y)
    {
        long now = DateTime.UtcNow.Ticks;
        trail.Enqueue((x, y, now));
        long cutoff = now - (long)(TrailSeconds * TimeSpan.TicksPerSecond);
        while (trail.Count > 0 && trail.Peek().Ticks < cutoff) trail.Dequeue();
    }

    private static void DrawTrail(DrawingContext dc, StickArt stick, Queue<(float X, float Y, long Ticks)> trail)
    {
        if (trail.Count < 2) return;
        double cx = stick.Dest.X + stick.Dest.Width / 2;
        double cy = stick.Dest.Y + stick.Dest.Height / 2;
        long now = DateTime.UtcNow.Ticks;

        Point prev = default;
        bool first = true;
        foreach (var (x, y, t) in trail)
        {
            var p = new Point(cx + x * 25, cy + y * 25);
            if (!first && Math.Abs(x) + Math.Abs(y) > 0.03)
            {
                double age = (now - t) / (double)TimeSpan.TicksPerSecond;
                double life = 1.0 - Math.Clamp(age / TrailSeconds, 0, 1);
                if (life > 0.02 && (p - prev).Length > 0.4)
                {
                    var pen = new Pen(new SolidColorBrush(Color.FromArgb((byte)(150 * life), 0x3E, 0xD8, 0xD2)), 3 + 4 * life)
                    { StartLineCap = PenLineCap.Round, EndLineCap = PenLineCap.Round };
                    dc.DrawLine(pen, prev, p);
                }
            }
            prev = p;
            first = false;
        }
    }

    private static void DrawAnalogValue(DrawingContext dc, Rect trigDest, float value, bool alignRight)
    {
        if (value <= 0.02f) return;
        var text = new FormattedText($"{value * 100:0}", CultureInfo.InvariantCulture, WpfFlowDirection.LeftToRight,
            AnalogFont, 26, new SolidColorBrush(Color.FromRgb(0xF2, 0xF3, 0xF5)), 1.0);
        double pad = 8;
        double w = text.Width + 14, h = text.Height + 4;
        double x = alignRight ? trigDest.Right + pad : trigDest.X - w - pad;
        double y = trigDest.Y + (trigDest.Height - h) / 2;
        dc.DrawRoundedRectangle(new SolidColorBrush(Color.FromArgb(160, 0x14, 0x17, 0x22)), null, new Rect(x, y, w, h), 7, 7);
        dc.DrawText(text, new Point(x + (w - text.Width) / 2, y + (h - text.Height) / 2));
    }

    private static void DrawStick(DrawingContext dc, StickArt stick, float x, float y, bool pressed, Brush? tint)
    {
        var dest = new Rect(stick.Dest.X + x * 25, stick.Dest.Y + y * 25, stick.Dest.Width, stick.Dest.Height);
        var img = pressed ? stick.On : stick.Off;
        dc.DrawImage(img, dest);
        if (pressed && tint != null)
            DrawTint(dc, img, dest, false, tint);
    }

    private static void DrawTrigger(DrawingContext dc, TriggerArt trig, float value, Brush? tint)
    {
        if (value <= 0.01f) return;
        double top = trig.Dest.Y + (1 - value) * trig.Dest.Height;
        dc.PushClip(new RectangleGeometry(new Rect(trig.Dest.X - 1, top, trig.Dest.Width + 2, trig.Dest.Height)));
        DrawSprite(dc, trig.Img, trig.Dest, trig.Flip);
        if (tint != null)
            DrawTint(dc, trig.Img, trig.Dest, trig.Flip, tint);
        dc.Pop();
    }

    private static void DrawSprite(DrawingContext dc, ImageSource img, Rect dest, bool flip)
    {
        if (flip)
        {
            dc.PushTransform(new ScaleTransform(-1, 1, dest.X + dest.Width / 2, dest.Y + dest.Height / 2));
            dc.DrawImage(img, dest);
            dc.Pop();
        }
        else
        {
            dc.DrawImage(img, dest);
        }
    }
}

internal sealed record StickArt(ImageSource Off, ImageSource On, Rect Dest);
internal sealed record TriggerArt(ImageSource Img, Rect Dest, bool Flip);
internal sealed record ToggleArt(ImageSource? Off, ImageSource On, Rect Dest, bool Flip = false);

/// <summary>Sprite sheet crops and destinations, ported from e7d/gamepad-viewer's template CSS.
/// DS4/Xbox sheets are rasterized at 2x from the SVGs; DualSense sheets are the original 1x PNGs.</summary>
internal sealed class SpriteSkin
{
    public double W, H;
    public ImageSource Base = null!;
    public ImageSource? Disconnected;
    public StickArt LStick = null!, RStick = null!;
    public TriggerArt LTrigger = null!, RTrigger = null!;
    public List<(PadButtons Flag, ToggleArt Art)> Toggles = new();

    public static readonly string[] Ps4Colors = { "black", "white", "whitered", "red", "blue" };
    public static readonly string[] Ps5Colors = { "white", "whitered", "black" };
    public static readonly string[] XboxColors = { "black", "white", "whitered" };

    private static readonly Dictionary<(PadStyle, string), SpriteSkin> _cache = new();

    public static string DefaultColor(PadStyle style) => style == PadStyle.Ps5 ? "white" : "black";

    public static string[] ColorsFor(PadStyle style) => style switch
    {
        PadStyle.Ps4 => Ps4Colors,
        PadStyle.Ps5 => Ps5Colors,
        _ => XboxColors,
    };

    public static SpriteSkin Get(PadStyle style, string? color)
    {
        color = (color ?? "").ToLowerInvariant();
        if (!ColorsFor(style).Contains(color))
            color = DefaultColor(style);

        if (!_cache.TryGetValue((style, color), out var skin))
        {
            skin = style switch
            {
                PadStyle.Ps4 => BuildDs4(color),
                PadStyle.Ps5 => BuildDualSense(color),
                _ => BuildXboxOne(color),
            };
            _cache[(style, color)] = skin;
        }
        return skin;
    }

    private static BitmapSource Load(string folder, string name)
    {
        // The PNGs are compiled as WPF Resources (see "Rocket Swap.csproj"); their pack
        // URI mirrors the file path relative to the project root.
        var bmp = new BitmapImage(new Uri($"pack://application:,,,/Integrated/InputOverlay/Assets/{folder}/{name}.png"));
        bmp.Freeze();
        return bmp;
    }

    /// <summary>Crops a sprite sheet using design-space (CSS) coordinates. scale = sheet pixels per CSS px.</summary>
    private static ImageSource Crop(BitmapSource sheet, double scale, double x, double y, double w, double h)
    {
        int px = (int)Math.Round(x * scale), py = (int)Math.Round(y * scale);
        int pw = Math.Min((int)Math.Round(w * scale), sheet.PixelWidth - px);
        int ph = Math.Min((int)Math.Round(h * scale), sheet.PixelHeight - py);
        var crop = new CroppedBitmap(sheet, new Int32Rect(px, py, pw, ph));
        crop.Freeze();
        return crop;
    }

    private static SpriteSkin BuildDs4(string color)
    {
        // "whitered" is the classic white-shell/red-accent look (gamepadviewer's stock
        // "PS4 White" style), rebuilt as a recolor of the MIT DS4 art with its own sprite set.
        string f = color == "whitered" ? "ds4-red" : "ds4";
        string baseName = color == "whitered" ? "base-whitered" : $"base-{color}";
        const double k = 2;
        var buttons = Load(f, "buttons");
        var dpad = Load(f, "dpad");
        var sticks = Load(f, "sticks");
        var triggers = Load(f, "triggers");
        var bumper = Load(f, "bumper");
        var start = Load(f, "start");
        var meta = Load(f, "meta");
        var touchpad = Load(f, "touchpad");

        var s = new SpriteSkin
        {
            W = 806,
            H = 599,
            Base = Load(f, baseName),
            Disconnected = Load("ds4", "disconnected"),
            LStick = new StickArt(Crop(sticks, k, 0, 0, 94, 94), Crop(sticks, k, 96, 0, 94, 94), new Rect(228, 308, 94, 94)),
            RStick = new StickArt(Crop(sticks, k, 0, 0, 94, 94), Crop(sticks, k, 192, 0, 94, 94), new Rect(484, 308, 94, 94)),
            LTrigger = new TriggerArt(Crop(triggers, k, 0, 0, 99, 90.8), new Rect(109, 0, 99, 90), false),
            RTrigger = new TriggerArt(Crop(triggers, k, 100.9, 0, 99, 90.8), new Rect(598, 0, 99, 90), false),
        };

        // Face buttons: always visible, pressed art one row down in the sheet.
        void Button(PadButtons flag, double sheetX, double dx, double dy) =>
            s.Toggles.Add((flag, new ToggleArt(Crop(buttons, k, sheetX, 0, 56, 56), Crop(buttons, k, sheetX, 56, 56, 56), new Rect(dx, dy, 56, 56))));
        Button(PadButtons.South, 0, 623, 273);   // cross
        Button(PadButtons.East, 56, 681, 215);   // circle
        Button(PadButtons.West, 112, 567, 215);  // square
        Button(PadButtons.North, 168, 623, 159); // triangle

        // D-pad faces: always visible, pressed art one row down.
        void Face(PadButtons flag, double sx, double sw, double sh, double dx, double dy) =>
            s.Toggles.Add((flag, new ToggleArt(Crop(dpad, k, sx, 0, sw, sh), Crop(dpad, k, sx, 52, sw, sh), new Rect(dx, dy, sw, sh))));
        Face(PadButtons.DpadUp, 37, 36, 52, 136, 181);
        Face(PadButtons.DpadDown, 0, 36, 52, 136, 255);
        Face(PadButtons.DpadLeft, 74.5, 52, 36, 92, 225);
        Face(PadButtons.DpadRight, 126.5, 52, 36, 165, 225);

        // Pressed-only overlays (the base art already shows their normal state).
        ImageSource bumperImg = Crop(bumper, k, 0, 0, 98.9, 22.4);
        s.Toggles.Add((PadButtons.LB, new ToggleArt(null, bumperImg, new Rect(109, 94, 99, 23))));
        s.Toggles.Add((PadButtons.RB, new ToggleArt(null, bumperImg, new Rect(598, 94, 99, 23), Flip: true)));
        ImageSource startImg = Crop(start, k, 0, 0, 28.4, 46.7);
        s.Toggles.Add((PadButtons.Select, new ToggleArt(null, startImg, new Rect(227, 142, 28.4, 46.7))));
        s.Toggles.Add((PadButtons.Start, new ToggleArt(null, startImg, new Rect(551, 142, 28.4, 46.7), Flip: true)));
        s.Toggles.Add((PadButtons.Guide, new ToggleArt(null, meta, new Rect(382, 341, 42.3, 42.3))));
        s.Toggles.Add((PadButtons.Touchpad, new ToggleArt(null, touchpad, new Rect(271, 122, 263.9, 151.2))));

        return s;
    }

    private static SpriteSkin BuildDualSense(string color)
    {
        // "whitered": white shell with crimson resting sticks/d-pad and teal pressed
        // highlights (matching the PS4 White & Red skin). Sprites are pixel-tinted copies.
        bool whitered = color == "whitered";
        string f = whitered ? "dualsense-red" : "dualsense";
        string baseName = whitered ? "base-white" : $"base-{color}";
        const double k = 1;
        var buttons = Load(f, "buttons");
        var dpad = Load(f, "dpad");
        var sticks = Load(f, "sticks");
        var triggers = Load(f, "triggers");
        var bumper = Load(f, "bumper");
        var select = Load(f, "select");
        var start = Load(f, "start");
        var meta = Load(f, "meta");
        var touchpad = Load(f, "touchpad");

        var s = new SpriteSkin
        {
            W = 1200,
            H = 700,
            Base = Load(f, baseName),
            Disconnected = null,   // develop branch has no disconnected art for DualSense
            LStick = new StickArt(Crop(sticks, k, 0, 0, 94, 94), Crop(sticks, k, 96, 0, 94, 94), new Rect(422, 348, 94, 94)),
            RStick = new StickArt(Crop(sticks, k, 0, 0, 94, 94), Crop(sticks, k, 192, 0, 94, 94), new Rect(681, 348, 94, 94)),
            LTrigger = new TriggerArt(Crop(triggers, k, 0, 0, 99, 90), new Rect(299, 38, 99, 90), false),
            RTrigger = new TriggerArt(Crop(triggers, k, 101, 0, 99, 90), new Rect(798, 38, 99, 90), false),
        };

        // On the white shell the sheet's top row is the normal state and the second row is
        // pressed; the black shell inverts the rows (per the template CSS). whitered uses
        // white-shell row order.
        bool black = color == "black";
        double offY = black ? 55 : 0, onY = black ? 0 : 55;
        void Button(PadButtons flag, double sheetX, double dx, double dy) =>
            s.Toggles.Add((flag, new ToggleArt(Crop(buttons, k, sheetX, offY, 55, 55), Crop(buttons, k, sheetX, onY, 55, 55), new Rect(dx, dy, 55, 55))));
        Button(PadButtons.South, 0, 820, 316);   // cross
        Button(PadButtons.East, 57, 880, 257);   // circle
        Button(PadButtons.West, 113, 762, 257);  // square
        Button(PadButtons.North, 169, 820, 197); // triangle

        double faceOffY = black ? 52 : 0, faceOnY = black ? 0 : 52;
        void Face(PadButtons flag, double sx, double sw, double sh, double dx, double dy) =>
            s.Toggles.Add((flag, new ToggleArt(Crop(dpad, k, sx, faceOffY, sw, sh), Crop(dpad, k, sx, faceOnY, sw, sh), new Rect(dx, dy, sw, sh))));
        Face(PadButtons.DpadUp, 37, 37, 52, 330, 220);
        Face(PadButtons.DpadDown, 0, 37, 52, 330, 294);
        Face(PadButtons.DpadLeft, 75, 52, 40, 286, 265);
        Face(PadButtons.DpadRight, 127, 52, 40, 359, 265);

        // Pressed-only overlays.
        s.Toggles.Add((PadButtons.LB, new ToggleArt(null, bumper, new Rect(263, 130, 165, 37))));
        s.Toggles.Add((PadButtons.RB, new ToggleArt(null, bumper, new Rect(770, 130, 165, 37), Flip: true)));
        s.Toggles.Add((PadButtons.Select, new ToggleArt(null, select, new Rect(397, 175, 26, 43))));
        s.Toggles.Add((PadButtons.Start, new ToggleArt(null, start, new Rect(773, 175, 26, 43))));
        s.Toggles.Add((PadButtons.Guide, new ToggleArt(null, meta, new Rect(556, 346, 80, 80))));
        s.Toggles.Add((PadButtons.Touchpad, new ToggleArt(null, touchpad, new Rect(437, 132, 320, 183))));

        return s;
    }

    private static SpriteSkin BuildXboxOne(string color)
    {
        // "whitered": white shell, crimson resting sticks, teal pressed highlights.
        bool whitered = color == "whitered";
        string f = whitered ? "xbox-red" : "xbox-one";
        string baseName = whitered ? "base-white" : $"base-{color}";
        const double k = 2;
        var buttons = Load(f, "buttons");
        var dpad = Load(f, "dpad");
        var stick = Load(f, "stick");
        var trigger = Load(f, "trigger");
        var bumper = Load(f, "bumper");
        var startSelect = Load(f, "start-select");

        var s = new SpriteSkin
        {
            W = 750,
            H = 630,
            Base = Load("xbox-one", baseName),
            Disconnected = Load("xbox-one", "disconnected"),
            LStick = new StickArt(Crop(stick, k, 85, 0, 83, 83.4), Crop(stick, k, 0, 0, 83, 83.4), new Rect(144, 239, 83, 83)),
            RStick = new StickArt(Crop(stick, k, 85, 0, 83, 83.4), Crop(stick, k, 0, 0, 83, 83.4), new Rect(432, 352, 83, 83)),
            LTrigger = new TriggerArt(Crop(trigger, k, 0, 0, 88.9, 121.8), new Rect(151, 0, 89, 122), false),
            RTrigger = new TriggerArt(Crop(trigger, k, 0, 0, 88.9, 121.8), new Rect(510, 0, 89, 122), true),
        };

        // Face buttons: always visible, pressed art one row down.
        void Button(PadButtons flag, double sheetX, double dx, double dy) =>
            s.Toggles.Add((flag, new ToggleArt(Crop(buttons, k, sheetX, 0, 53, 53), Crop(buttons, k, sheetX, 53, 53, 53), new Rect(dx, dy, 53, 53))));
        Button(PadButtons.South, 0, 540, 303);   // A
        Button(PadButtons.East, 53, 589, 253);   // B
        Button(PadButtons.West, 106, 490, 253);  // X
        Button(PadButtons.North, 159, 540, 202); // Y

        // D-pad faces: pressed-only overlays.
        void Face(PadButtons flag, double sx, double sy, double sw, double sh, double dx, double dy) =>
            s.Toggles.Add((flag, new ToggleArt(null, Crop(dpad, k, sx, sy, sw, sh), new Rect(dx, dy, sw, sh))));
        Face(PadButtons.DpadUp, 35.7, 0, 34, 56, 261, 346);
        Face(PadButtons.DpadDown, 0, 0, 34, 56, 261, 400);
        Face(PadButtons.DpadLeft, 0, 93, 56, 34, 223, 384);
        Face(PadButtons.DpadRight, 0, 57, 56, 34, 277, 384);

        ImageSource bumperImg = Crop(bumper, k, 0, 0, 171.2, 62.9);
        s.Toggles.Add((PadButtons.LB, new ToggleArt(null, bumperImg, new Rect(107, 129, 170, 61))));
        s.Toggles.Add((PadButtons.RB, new ToggleArt(null, bumperImg, new Rect(473, 129, 170, 61), Flip: true)));
        s.Toggles.Add((PadButtons.Select, new ToggleArt(null, Crop(startSelect, k, 0, 0, 33.7, 33.2), new Rect(306, 264, 33, 33))));
        s.Toggles.Add((PadButtons.Start, new ToggleArt(null, Crop(startSelect, k, 33.7, 0, 33.7, 33.2), new Rect(414, 264, 33, 33))));

        return s;
    }
}

