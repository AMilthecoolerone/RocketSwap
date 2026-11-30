using System.Globalization;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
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

/// <summary>A key cap shown on the KBM overlay. Coordinates are in the control's 380x300 design space.</summary>
public record KeyDef(string Label, int VirtualKey, double X, double Y, double W = 48, double H = 48);

/// <summary>
/// Keyboard + mouse visualizer styled to match the gamepadviewer controller artwork:
/// near-black shapes that light up white when pressed. The key set is configurable via
/// <see cref="Keys"/> â€” defaults cover a typical Rocket League KBM layout.
/// </summary>
public class KbmOverlayControl : Control
{
    private const double DesignW = 380, DesignH = 300;

    private static readonly Brush Shell = Freeze(new SolidColorBrush(Color.FromRgb(23, 24, 31)));
    private static readonly Brush ShellLip = Freeze(new SolidColorBrush(Color.FromRgb(10, 11, 15)));
    private static readonly Brush LabelBrush = Freeze(new SolidColorBrush(Color.FromRgb(201, 206, 218)));
    private static readonly Brush LabelDark = Freeze(new SolidColorBrush(Color.FromRgb(12, 13, 17)));

    /// <summary>Named accent presets for the pressed-state color.</summary>
    public static readonly string[] AccentNames = { "white", "teal", "red", "green", "purple" };

    private static Color AccentFor(string name) => name switch
    {
        "teal" => Color.FromRgb(0x3E, 0xD8, 0xD2),
        "red" => Color.FromRgb(0xC9, 0x36, 0x3C),
        "green" => Color.FromRgb(0x4A, 0xDE, 0x80),
        "purple" => Color.FromRgb(0xB0, 0x7C, 0xF0),
        _ => Color.FromRgb(0xF2, 0xF3, 0xF5),
    };

    private string _accent = "white";
    private Brush PressedFill = Freeze(new SolidColorBrush(Color.FromRgb(242, 243, 245)));

    /// <summary>Pressed-state color: white, teal, red, green, or purple.</summary>
    public string Accent
    {
        get => _accent;
        set
        {
            _accent = AccentNames.Contains(value) ? value : "white";
            var b = new SolidColorBrush(AccentFor(_accent));
            b.Freeze();
            PressedFill = b;
            InvalidateVisual();
        }
    }
    private static readonly Pen Outline = FreezePen(new Pen(new SolidColorBrush(Color.FromRgb(62, 65, 80)), 1.6));
    private static readonly Pen OutlineSoft = FreezePen(new Pen(new SolidColorBrush(Color.FromArgb(150, 62, 65, 80)), 1.2));
    private static readonly Typeface FontBold = new(new FontFamily("Segoe UI"), FontStyles.Normal, FontWeights.Bold, FontStretches.Normal);

    private static Brush Freeze(Brush b) { b.Freeze(); return b; }
    private static Pen FreezePen(Pen p) { p.Freeze(); return p; }

    private const int VK_SHIFT = 0x10, VK_CTRL = 0x11, VK_SPACE = 0x20;

    /// <summary>Keys to display. Replace to match the user's bindings.</summary>
    public List<KeyDef> Keys { get; set; } = new()
    {
        new("Q", 'Q', 14, 18),
        new("W", 'W', 66, 18),
        new("E", 'E', 118, 18),
        new("A", 'A', 26, 72),
        new("S", 'S', 78, 72),
        new("D", 'D', 130, 72),
        new("SHIFT", VK_SHIFT, 14, 126, 82, 48),
        new("CTRL", VK_CTRL, 102, 126, 76, 48),
        new("SPACE", VK_SPACE, 14, 180, 164, 48),
    };

    /// <summary>Show the mouse graphic (buttons, wheel, movement dot).</summary>
    public bool ShowMouse { get; set; } = true;

    /// <summary>"akuma" = Akuma-RL KBMOverlay sprite skin; "classic" = built-in vector skin.</summary>
    public string SkinStyle { get; set; } = "akuma";

    private double _mouseVX, _mouseVY;
    private double _wheelGlow;
    private int _wheelDir = 1;

    private static readonly Geometry MouseBody = BuildMouseBody();
    private const double MouseCx = 300;
    private const double MouseSeamY = 88;

    public KbmOverlayControl()
    {
        IsHitTestVisible = false;
        Loaded += (_, _) =>
        {
            InputHub.Start();
            CompositionTarget.Rendering += OnFrame;
        };
        Unloaded += (_, _) => CompositionTarget.Rendering -= OnFrame;
    }

    private void OnFrame(object? sender, EventArgs e)
    {
        InputHub.Update();

        var (dx, dy) = KbmHook.ConsumeMouseDelta();
        _mouseVX = _mouseVX * 0.8 + dx * 0.2;
        _mouseVY = _mouseVY * 0.8 + dy * 0.2;

        int wheel = KbmHook.ConsumeWheel();
        if (wheel != 0)
        {
            _wheelGlow = 1.0;
            _wheelDir = Math.Sign(wheel);
        }
        else
        {
            _wheelGlow = Math.Max(0, _wheelGlow - 0.05);
        }

        InvalidateVisual();
    }

    private bool UseAkuma => SkinStyle == "akuma";

    protected override Size MeasureOverride(Size constraint)
    {
        double dw = UseAkuma ? AkumaKbmSkin.DesignW : DesignW;
        double dh = UseAkuma ? AkumaKbmSkin.DesignH : DesignH;
        double w = double.IsInfinity(constraint.Width) ? dw : constraint.Width;
        double h = double.IsInfinity(constraint.Height) ? dh : constraint.Height;
        return new Size(w, h);
    }

    protected override void OnRender(DrawingContext dc)
    {
        double dw = DesignW, dh = DesignH;
        AkumaKbmSkin? akuma = null;
        if (UseAkuma)
        {
            akuma = AkumaKbmSkin.Get();
            if (akuma != null)
            {
                dw = AkumaKbmSkin.DesignW;
                dh = AkumaKbmSkin.DesignH;
            }
        }

        double s = Math.Min(ActualWidth / dw, ActualHeight / dh);
        if (s <= 0 || double.IsNaN(s)) return;
        dc.PushTransform(new TranslateTransform((ActualWidth - dw * s) / 2, (ActualHeight - dh * s) / 2));
        dc.PushTransform(new ScaleTransform(s, s));

        if (akuma != null)
        {
            akuma.Draw(dc, _accent, _mouseVX, _mouseVY, _wheelDir, _wheelGlow);
        }
        else
        {
            foreach (var k in Keys)
                DrawKey(dc, k, KbmHook.IsKeyDown(k.VirtualKey));

            if (ShowMouse) DrawMouse(dc);

            if (UseAkuma && AkumaKbmSkin.Status is string status)
            {
        var ft = new FormattedText(status, CultureInfo.InvariantCulture, WpfFlowDirection.LeftToRight,
                    FontBold, 12, LabelBrush, 1.0);
                dc.DrawText(ft, new Point((dw - ft.Width) / 2, dh - 18));
            }
        }

        dc.Pop();
        dc.Pop();
    }

    private void DrawKey(DrawingContext dc, KeyDef k, bool down)
    {
        // Bottom lip gives the cap a hint of depth; the top face sinks when pressed.
        dc.DrawRoundedRectangle(ShellLip, null, new Rect(k.X, k.Y + 4, k.W, k.H), 9, 9);
        double press = down ? 2.5 : 0;
        var face = new Rect(k.X, k.Y + press, k.W, k.H);
        dc.DrawRoundedRectangle(down ? PressedFill : Shell, Outline, face, 9, 9);

        var ft = new FormattedText(k.Label, CultureInfo.InvariantCulture, WpfFlowDirection.LeftToRight,
            FontBold, k.Label.Length > 2 ? 13 : 19, down ? LabelDark : LabelBrush, 1.0);
        dc.DrawText(ft, new Point(face.X + (face.Width - ft.Width) / 2, face.Y + (face.Height - ft.Height) / 2));
    }

    private static Geometry BuildMouseBody()
    {
        // Symmetric top-down mouse silhouette around x = MouseCx, y 16..186.
        var fig = new PathFigure { StartPoint = new Point(300, 16), IsClosed = true, IsFilled = true };
        fig.Segments.Add(new BezierSegment(new Point(272, 16), new Point(248, 34), new Point(244, 74), true));
        fig.Segments.Add(new BezierSegment(new Point(241, 108), new Point(246, 148), new Point(258, 170), true));
        fig.Segments.Add(new BezierSegment(new Point(270, 188), new Point(330, 188), new Point(342, 170), true));
        fig.Segments.Add(new BezierSegment(new Point(354, 148), new Point(359, 108), new Point(356, 74), true));
        fig.Segments.Add(new BezierSegment(new Point(352, 34), new Point(328, 16), new Point(300, 16), true));
        var geo = new PathGeometry();
        geo.Figures.Add(fig);
        geo.Freeze();
        return geo;
    }

    private void DrawMouse(DrawingContext dc)
    {
        // Body shell.
        dc.DrawGeometry(Shell, null, MouseBody);

        // Button plates: the top region of the body, split by the center seam.
        dc.PushClip(MouseBody);
        if (KbmHook.LeftButton)
            dc.DrawRectangle(PressedFill, null, new Rect(238, 10, MouseCx - 239, MouseSeamY - 10));
        if (KbmHook.RightButton)
            dc.DrawRectangle(PressedFill, null, new Rect(MouseCx + 1, 10, 62, MouseSeamY - 10));
        dc.Pop();

        // Seams.
        dc.DrawLine(OutlineSoft, new Point(MouseCx, 16), new Point(MouseCx, MouseSeamY));
        dc.DrawLine(OutlineSoft, new Point(243, MouseSeamY), new Point(357, MouseSeamY));

        // Wheel: lights up while scrolling, solid when middle-clicked.
        Color ac = AccentFor(_accent);
        Brush wheel = KbmHook.MiddleButton
            ? PressedFill
            : _wheelGlow > 0.02
                ? new SolidColorBrush(Color.FromArgb((byte)(50 + 200 * _wheelGlow), ac.R, ac.G, ac.B))
                : ShellLip;
        dc.DrawRoundedRectangle(wheel, Outline, new Rect(293, 38, 14, 34), 7, 7);

        // Side buttons (Mouse5 top, Mouse4 bottom).
        dc.DrawRoundedRectangle(KbmHook.XButton2 ? PressedFill : Shell, Outline, new Rect(233, 78, 10, 28), 4, 4);
        dc.DrawRoundedRectangle(KbmHook.XButton1 ? PressedFill : Shell, Outline, new Rect(233, 112, 10, 28), 4, 4);

        // Body outline drawn last so it stays crisp over the plates.
        dc.DrawGeometry(null, Outline, MouseBody);

        // Movement pad: ring + crosshair + smoothed direction dot with trail.
        var center = new Point(MouseCx, 240);
        dc.DrawEllipse(Shell, Outline, center, 36, 36);
        dc.DrawLine(OutlineSoft, new Point(center.X - 28, center.Y), new Point(center.X + 28, center.Y));
        dc.DrawLine(OutlineSoft, new Point(center.X, center.Y - 28), new Point(center.X, center.Y + 28));

        double mag = Math.Sqrt(_mouseVX * _mouseVX + _mouseVY * _mouseVY);
        double scale = mag > 0.01 ? Math.Min(1.0, mag / 40.0) * 24 / Math.Max(mag, 0.0001) : 0;
        var dot = new Point(center.X + _mouseVX * scale, center.Y + _mouseVY * scale);
        if (mag > 1.0)
        {
            var trail = new Pen(new SolidColorBrush(Color.FromArgb(110, ac.R, ac.G, ac.B)), 4)
            { StartLineCap = PenLineCap.Round, EndLineCap = PenLineCap.Round };
            dc.DrawLine(trail, center, dot);
        }
        dc.DrawEllipse(mag > 1.0 ? PressedFill : LabelBrush, null, dot, 7, 7);
    }
}

