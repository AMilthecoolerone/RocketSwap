using System.IO;
using System.Net.Http;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using RLInputOverlay.Input;
using Pen = System.Windows.Media.Pen;
using Point = System.Windows.Point;
using Brushes = System.Windows.Media.Brushes;
using Color = System.Windows.Media.Color;

namespace RLInputOverlay.Controls;

/// <summary>
/// Image-based KBM skin using the sprite sheet from Akuma-RL/KBMOverlay (the popular
/// Rocket League KBM overlay plugin). The sheet is NOT bundled (the repo has no license);
/// it is downloaded once into the user's local skins folder and loaded from there.
/// Layout and sprite coordinates are ported from the plugin's source (Keys.cpp).
/// </summary>
public sealed class AkumaKbmSkin
{
    public const double DesignW = 790, DesignH = 370;

    private const string SheetUrl = "https://raw.githubusercontent.com/Akuma-RL/KBMOverlay/main/data/KBMOverlay/kbm.png";

    private static AkumaKbmSkin? _instance;
    private static volatile bool _downloading;
    private static volatile string? _status;

    private readonly BitmapSource _sheet;

    public static string? Status => _status;

    private static string SheetPath => Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData),
        "RLInputOverlay", "skins", "akuma", "kbm.png");

    private AkumaKbmSkin(BitmapSource sheet) => _sheet = sheet;

    /// <summary>Returns the loaded skin, or null while the sheet is missing/downloading.</summary>
    public static AkumaKbmSkin? Get()
    {
        if (_instance != null) return _instance;

        if (File.Exists(SheetPath))
        {
            try
            {
                var bmp = new BitmapImage();
                bmp.BeginInit();
                bmp.UriSource = new Uri(SheetPath);
                bmp.CacheOption = BitmapCacheOption.OnLoad;
                bmp.EndInit();
                bmp.Freeze();
                _instance = new AkumaKbmSkin(bmp);
                _status = null;
                return _instance;
            }
            catch
            {
                try { File.Delete(SheetPath); } catch { }
            }
        }

        if (!_downloading)
        {
            _downloading = true;
            _status = "downloading skinâ€¦";
            Task.Run(async () =>
            {
                try
                {
                    using var http = new HttpClient();
                    byte[] data = await http.GetByteArrayAsync(SheetUrl);
                    Directory.CreateDirectory(Path.GetDirectoryName(SheetPath)!);
                    await File.WriteAllBytesAsync(SheetPath, data);
                    _status = null;
                }
                catch (Exception ex)
                {
                    _status = "skin download failed: " + ex.Message;
                    _downloading = false;
                }
            });
        }
        return null;
    }

    // ---- sprite sheet data (from Akuma-RL/KBMOverlay Source/Keys.cpp) ----

    private const double KeyRowStep = 131;                       // pressed color row offset for keys
    private const double MouseBtnStep = 285;                     // LMB/RMB color rows
    private static readonly double[] ThumbOffsets = { 105, 210, 315, 419, 524, 628, 732, 837, 942, 1047, 1152, 1257 };
    private const double WheelStep = 158;                        // wheel color rows (x +82 pressed, +164 scroll)

    /// <summary>Accent name (shared with the classic skin) -> sheet color row index.</summary>
    public static int ColorIndexFor(string accent) => accent switch
    {
        "red" => 0,
        "green" => 4,
        "teal" => 5,
        "purple" => 7,
        _ => 11,   // pale/white-ish
    };

    private record struct KeySprite(Rect Src, Point Pos, int Vk, int VkAlt = 0);

    private static readonly KeySprite[] Keys =
    {
        // number row
        new(new Rect(160, 1703, 159, 130), new Point(65, 0), '1'),
        new(new Rect(320, 1703, 159, 130), new Point(130, 0), '2'),
        new(new Rect(480, 1703, 159, 130), new Point(195, 0), '3'),
        new(new Rect(640, 1703, 159, 130), new Point(260, 0), '4'),
        new(new Rect(800, 1703, 159, 130), new Point(325, 0), '5'),
        // tab row
        new(new Rect(0, 3406, 320, 130), new Point(0, 65), 0x09),
        new(new Rect(320, 3406, 159, 130), new Point(130, 65), 'Q'),
        new(new Rect(480, 3406, 159, 130), new Point(195, 65), 'W'),
        new(new Rect(640, 3406, 159, 130), new Point(260, 65), 'E'),
        new(new Rect(800, 3406, 159, 130), new Point(325, 65), 'R'),
        new(new Rect(960, 3406, 159, 130), new Point(390, 65), 'T'),
        // caps row
        new(new Rect(0, 5109, 320, 130), new Point(0, 130), 0x14),
        new(new Rect(320, 5109, 159, 130), new Point(130, 130), 'A'),
        new(new Rect(480, 5109, 159, 130), new Point(195, 130), 'S'),
        new(new Rect(640, 5109, 159, 130), new Point(260, 130), 'D'),
        new(new Rect(800, 5109, 159, 130), new Point(325, 130), 'F'),
        new(new Rect(960, 5109, 159, 130), new Point(390, 130), 'G'),
        // shift row
        new(new Rect(0, 6812, 320, 130), new Point(0, 195), 0xA0, 0x10),
        new(new Rect(320, 6812, 159, 130), new Point(130, 195), 'Z'),
        new(new Rect(480, 6812, 159, 130), new Point(195, 195), 'X'),
        new(new Rect(640, 6812, 159, 130), new Point(260, 195), 'C'),
        new(new Rect(800, 6812, 159, 130), new Point(325, 195), 'V'),
        // ctrl row
        new(new Rect(0, 8515, 159, 130), new Point(0, 260), 0xA2, 0x11),
        new(new Rect(320, 8515, 159, 130), new Point(130, 260), 0xA4, 0x12),
        new(new Rect(480, 8515, 419, 130), new Point(195, 260), 0x20),
    };

    // Mouse sprites (sheet coordinates), drawn at 0.5x into a cluster at (MouseX0, MouseY0).
    private const double MouseX0 = 535, MouseY0 = 12;
    private static readonly Rect SrcBody = new(3017, 1703, 459, 393);
    private static readonly Rect SrcLmb = new(2560, 1703, 227, 283);
    private static readonly Rect SrcRmb = new(2788, 1703, 227, 283);
    private static readonly Rect SrcWheel = new(3017, 2097, 81, 156);
    private static readonly Rect SrcThumb = new(3345, 2097, 69, 104);

    private static readonly Pen RingPen = MakeRingPen();
    private static Pen MakeRingPen()
    {
        var p = new Pen(new SolidColorBrush(Color.FromArgb(230, 255, 255, 255)), 5)
        { StartLineCap = PenLineCap.Round, EndLineCap = PenLineCap.Round };
        p.Freeze();
        return p;
    }

    private static bool KeyDown(in KeySprite k) =>
        KbmHook.IsKeyDown(k.Vk) || (k.VkAlt != 0 && KbmHook.IsKeyDown(k.VkAlt));

    /// <summary>Draws the full overlay in design space (790x370).</summary>
    public void Draw(DrawingContext dc, string accent, double mouseVX, double mouseVY, int wheelDir, double wheelGlow)
    {
        int ci = ColorIndexFor(accent);

        foreach (var k in Keys)
        {
            var src = k.Src;
            if (KeyDown(k))
                src.Y += KeyRowStep * (ci + 1);
            DrawSprite(dc, src, new Rect(k.Pos.X, k.Pos.Y, k.Src.Width / 2, k.Src.Height / 2));
        }

        // Mouse: buttons first, then wheel/thumbs, body on top edges handled by draw order.
        var lmb = SrcLmb; var rmb = SrcRmb;
        if (KbmHook.LeftButton) lmb.Y += MouseBtnStep * (ci + 1);
        if (KbmHook.RightButton) rmb.Y += MouseBtnStep * (ci + 1);
        DrawSprite(dc, lmb, new Rect(MouseX0 + 0.5, MouseY0, SrcLmb.Width / 2, SrcLmb.Height / 2));
        DrawSprite(dc, rmb, new Rect(MouseX0 + 117, MouseY0, SrcRmb.Width / 2, SrcRmb.Height / 2));

        var wheel = SrcWheel;
        if (KbmHook.MiddleButton)
        {
            wheel.X += 82; wheel.Y += WheelStep * ci;
        }
        else if (wheelGlow > 0.05)
        {
            wheel.X += wheelDir >= 0 ? 164 : 246;
            wheel.Y += WheelStep * ci;
        }
        DrawSprite(dc, wheel, new Rect(MouseX0 + 95.5, MouseY0 + 63.5, SrcWheel.Width / 2, SrcWheel.Height / 2));

        DrawSprite(dc, SrcBody, new Rect(MouseX0 + 0.5, MouseY0 + 147.5, SrcBody.Width / 2, SrcBody.Height / 2));

        var thumb2 = SrcThumb; var thumb = SrcThumb;
        if (KbmHook.XButton2) thumb2.Y += ThumbOffsets[Math.Min(ci, ThumbOffsets.Length - 1)];
        if (KbmHook.XButton1) thumb.Y += ThumbOffsets[Math.Min(ci, ThumbOffsets.Length - 1)];
        DrawSprite(dc, thumb2, new Rect(MouseX0, MouseY0 + 171.5, SrcThumb.Width / 2, SrcThumb.Height / 2));
        DrawSprite(dc, thumb, new Rect(MouseX0 + 10, MouseY0 + 223, SrcThumb.Width / 2, SrcThumb.Height / 2));

        // Mouse movement: white ring on the palm with a dot pushed by motion (as in the plugin).
        var center = new Point(MouseX0 + 115, MouseY0 + 272);
        const double ringR = 50;
        dc.DrawEllipse(null, RingPen, center, ringR, ringR);
        double mag = Math.Sqrt(mouseVX * mouseVX + mouseVY * mouseVY);
        double scale = mag > 0.01 ? Math.Min(1.0, mag / 40.0) * (ringR * 0.68) / Math.Max(mag, 0.0001) : 0;
        dc.DrawEllipse(Brushes.White, null, new Point(center.X + mouseVX * scale, center.Y + mouseVY * scale), 9, 9);
    }

    private readonly Dictionary<(int, int, int, int), CroppedBitmap> _cropCache = new();

    private void DrawSprite(DrawingContext dc, Rect src, Rect dest)
    {
        double maxW = _sheet.PixelWidth - src.X, maxH = _sheet.PixelHeight - src.Y;
        if (maxW <= 0 || maxH <= 0) return;
        var key = ((int)src.X, (int)src.Y, (int)Math.Min(src.Width, maxW), (int)Math.Min(src.Height, maxH));
        if (!_cropCache.TryGetValue(key, out var crop))
        {
            crop = new CroppedBitmap(_sheet, new Int32Rect(key.Item1, key.Item2, key.Item3, key.Item4));
            crop.Freeze();
            _cropCache[key] = crop;
        }
        dc.DrawImage(crop, dest);
    }
}

