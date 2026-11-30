using System.Windows;

namespace RLInputOverlay;

/// <summary>
/// Standalone host for the RocketSwap input overlay. Launched by the RocketSwap app
/// as a helper process: <c>RocketSwap.InputOverlayBridge.exe --mode kbm|xbox|ps4|ps5</c>.
/// Shows a single transparent, click-through, topmost overlay window that only appears
/// while Rocket League is running. RocketSwap stops it by terminating the process.
/// </summary>
public partial class App : Application
{
    protected override void OnStartup(StartupEventArgs e)
    {
        base.OnStartup(e);
        Settings.Load();

        OverlayMode mode = ParseMode(e.Args) ?? Settings.Mode ?? OverlayMode.Xbox;

        // Only one overlay window at a time (also blocks a second bridge process).
        if (!OverlayWindow.TryAcquireSingleton())
        {
            Shutdown();
            return;
        }

        var window = new OverlayWindow(mode);
        MainWindow = window;
        window.Show();
    }

    private static OverlayMode? ParseMode(string[] args)
    {
        for (int i = 0; i + 1 < args.Length; i++)
        {
            if (!args[i].Equals("--mode", StringComparison.OrdinalIgnoreCase))
                continue;
            return args[i + 1].Trim().ToLowerInvariant() switch
            {
                "kbm" or "keyboard" or "mouse" => OverlayMode.Kbm,
                "xbox" or "xbone" or "controller" => OverlayMode.Xbox,
                "ps4" or "ds4" or "dualshock" => OverlayMode.Ps4,
                "ps5" or "dualsense" => OverlayMode.Ps5,
                _ => (OverlayMode?)null
            };
        }
        return null;
    }
}
