using System.IO;

namespace RLInputOverlay;

public enum OverlayMode { Ps4, Ps5, Xbox, Kbm }

/// <summary>Tiny key=value settings file in %AppData%\RLInputOverlay.</summary>
public static class Settings
{
    public static OverlayMode? Mode;
    public static bool Remember;
    public static string ColorPs4 = "black";
    public static string ColorPs5 = "white";
    public static string ColorXbox = "black";
    public static string ColorKbm = "white";
    public static string KbmStyle = "akuma";
    public static bool OnlyOverGame = true;
    public static string GameProcess = "RocketLeague";
    public static bool ShowStats;
    public static bool ShowFps;
    public static bool ShowFrameTime;
    public static string CounterPosition = "Top Right";
    public static string CounterSize = "Medium";
    public static bool ShowHistory;
    public static bool ShowTrails;
    public static bool ShowAnalog;
    public static bool Backdrop;
    public static double OverlayOpacity = 1.0;
    public static double OverlayScale = 1.0;
    public static string OverlayPosition = "Bottom Right";
    public static int OverlayXPercent = 100;
    public static int OverlayYPercent = 100;
    public static string HighlightColor = "off";   // pressed-button tint for controller skins

    private static string FilePath => Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "RLInputOverlay", "settings.txt");

    public static void Load()
    {
        try
        {
            if (!File.Exists(FilePath)) return;
            foreach (string line in File.ReadAllLines(FilePath))
            {
                int eq = line.IndexOf('=');
                if (eq < 0) continue;
                string key = line[..eq].Trim(), value = line[(eq + 1)..].Trim();
                switch (key)
                {
                    case "mode" when Enum.TryParse<OverlayMode>(value, true, out var m): Mode = m; break;
                    case "remember": Remember = value.Equals("true", StringComparison.OrdinalIgnoreCase); break;
                    case "colorPs4": ColorPs4 = value; break;
                    case "colorPs5": ColorPs5 = value; break;
                    case "colorXbox": ColorXbox = value; break;
                    case "colorKbm": ColorKbm = value; break;
                    case "kbmStyle": KbmStyle = value; break;
                    case "gameProcess" when value.Length > 0: GameProcess = value; break;
                    case "onlyOverGame": OnlyOverGame = value.Equals("true", StringComparison.OrdinalIgnoreCase); break;
                    case "showStats": ShowStats = value.Equals("true", StringComparison.OrdinalIgnoreCase); break;
                    case "showFps": ShowFps = value.Equals("true", StringComparison.OrdinalIgnoreCase); break;
                    case "showFrameTime": ShowFrameTime = value.Equals("true", StringComparison.OrdinalIgnoreCase); break;
                    case "counterPosition" when value.Length > 0: CounterPosition = value; break;
                    case "counterSize" when value.Length > 0: CounterSize = value; break;
                    case "showHistory": ShowHistory = value.Equals("true", StringComparison.OrdinalIgnoreCase); break;
                    case "showTrails": ShowTrails = value.Equals("true", StringComparison.OrdinalIgnoreCase); break;
                    case "showAnalog": ShowAnalog = value.Equals("true", StringComparison.OrdinalIgnoreCase); break;
                    case "backdrop": Backdrop = value.Equals("true", StringComparison.OrdinalIgnoreCase); break;
                    case "highlight" when value.Length > 0: HighlightColor = value; break;
                    case "opacity" when double.TryParse(value, System.Globalization.CultureInfo.InvariantCulture, out var op): OverlayOpacity = Math.Clamp(op, 0.3, 1.0); break;
                    case "scale" when double.TryParse(value, System.Globalization.CultureInfo.InvariantCulture, out var sc): OverlayScale = Math.Clamp(sc, 0.5, 2.0); break;
                    case "position" when value.Length > 0: OverlayPosition = value; break;
                    case "positionX" when int.TryParse(value, out var px): OverlayXPercent = Math.Clamp(px, 0, 100); break;
                    case "positionY" when int.TryParse(value, out var py): OverlayYPercent = Math.Clamp(py, 0, 100); break;
                }
            }
        }
        catch { /* corrupt settings â€” fall back to defaults */ }
    }

    public static void Save()
    {
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(FilePath)!);
            File.WriteAllLines(FilePath, new[]
            {
                $"mode={Mode}",
                $"remember={(Remember ? "true" : "false")}",
                $"colorPs4={ColorPs4}",
                $"colorPs5={ColorPs5}",
                $"colorXbox={ColorXbox}",
                $"colorKbm={ColorKbm}",
                $"kbmStyle={KbmStyle}",
                $"gameProcess={GameProcess}",
                $"onlyOverGame={(OnlyOverGame ? "true" : "false")}",
                $"showStats={(ShowStats ? "true" : "false")}",
                $"showFps={(ShowFps ? "true" : "false")}",
                $"showFrameTime={(ShowFrameTime ? "true" : "false")}",
                $"counterPosition={CounterPosition}",
                $"counterSize={CounterSize}",
                $"showHistory={(ShowHistory ? "true" : "false")}",
                $"showTrails={(ShowTrails ? "true" : "false")}",
                $"showAnalog={(ShowAnalog ? "true" : "false")}",
                $"backdrop={(Backdrop ? "true" : "false")}",
                $"highlight={HighlightColor}",
                $"opacity={OverlayOpacity.ToString(System.Globalization.CultureInfo.InvariantCulture)}",
                $"scale={OverlayScale.ToString(System.Globalization.CultureInfo.InvariantCulture)}",
                $"position={OverlayPosition}",
                $"positionX={OverlayXPercent}",
                $"positionY={OverlayYPercent}",
            });
        }
        catch { /* non-fatal */ }
    }
}
