using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Input;
using System.Windows.Interop;
using RLInputOverlay.Controls;
using RLInputOverlay.Input;

namespace RLInputOverlay;

public partial class OverlayWindow : Window
{
    private const int GwlExStyle = -20;
    private const int WsExTransparent = 0x20;
    private const int WsExNoActivate = 0x08000000;
    private const uint SwpNoSize = 0x0001;
    private const uint SwpNoMove = 0x0002;
    private const uint SwpNoActivate = 0x0010;
    private static readonly IntPtr HwndTopmost = new(-1);

    [DllImport("user32.dll")] private static extern int GetWindowLong(IntPtr hWnd, int index);
    [DllImport("user32.dll")] private static extern int SetWindowLong(IntPtr hWnd, int index, int newStyle);
    [DllImport("user32.dll")] private static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint processId);
    [DllImport("user32.dll")] private static extern bool SetWindowPos(IntPtr hWnd, IntPtr hWndInsertAfter, int x, int y, int cx, int cy, uint flags);

    private static OverlayWindow? openInstance;
    private static Mutex? instanceMutex;
    private readonly System.Windows.Threading.DispatcherTimer visibilityTimer;
    private OverlayMode mode;
    private IntPtr hwnd;
    private bool autoHidden;

    public static bool TryAcquireSingleton()
    {
        if (openInstance != null)
        {
            openInstance.Activate();
            return false;
        }
        if (instanceMutex != null)
            return true;
        try
        {
            var candidate = new Mutex(true, "RocketSwap.InputOverlay.Active", out bool createdNew);
            if (!createdNew)
            {
                candidate.Dispose();
                return false;
            }
            instanceMutex = candidate;
            return true;
        }
        catch { return true; }
    }

    internal static void ReleaseSingletonReservation() => ReleaseSingleton();

    private static void ReleaseSingleton()
    {
        openInstance = null;
        try { instanceMutex?.ReleaseMutex(); } catch { }
        instanceMutex?.Dispose();
        instanceMutex = null;
    }

    public OverlayWindow(OverlayMode initialMode)
    {
        InitializeComponent();
        openInstance = this;
        MouseLeftButtonDown += (_, _) => DragMove();
        KeyDown += (_, e) => { if (e.Key == Key.Escape) Close(); };
        visibilityTimer = new System.Windows.Threading.DispatcherTimer
        {
            Interval = TimeSpan.FromMilliseconds(350)
        };
        visibilityTimer.Tick += (_, _) => UpdateGameVisibility();
        SourceInitialized += (_, _) =>
        {
            hwnd = new WindowInteropHelper(this).Handle;
            visibilityTimer.Start();
            UpdateGameVisibility();
        };
        Closed += (_, _) =>
        {
            visibilityTimer.Stop();
            InputHub.Shutdown();
            ReleaseSingleton();
        };
        SetMode(initialMode);
        Opacity = Settings.OverlayOpacity;
        Loaded += (_, _) =>
        {
            ApplyPositionPreset();
            UpdateGameVisibility();
        };
    }

    public OverlayMode CurrentMode => mode;

    public void RefreshFromSettings()
    {
        SetMode(mode);
        if (!autoHidden)
            Opacity = Settings.OverlayOpacity;
        ApplyPositionPreset();
        UpdateGameVisibility();
    }

    public void SetMode(OverlayMode nextMode)
    {
        mode = nextMode;
        InputHub.SetKeyboardMouseEnabled(mode == OverlayMode.Kbm);
        Host.Content = mode switch
        {
            OverlayMode.Kbm => new KbmOverlayControl { Accent = Settings.ColorKbm, SkinStyle = "akuma" },
            OverlayMode.Ps4 => new ControllerOverlayControl { Skin = PadStyle.Ps4, SkinColor = Settings.ColorPs4 },
            OverlayMode.Ps5 => new ControllerOverlayControl { Skin = PadStyle.Ps5, SkinColor = Settings.ColorPs5 },
            _ => new ControllerOverlayControl { Skin = PadStyle.Xbox, SkinColor = Settings.ColorXbox }
        };

        (double baseWidth, double baseHeight) = mode switch
        {
            OverlayMode.Kbm => (620, 380),
            OverlayMode.Xbox => (500, 500),
            OverlayMode.Ps5 => (600, 430),
            _ => (540, 480)
        };
        double scale = Math.Clamp(Settings.OverlayScale, 0.5, 2.0);
        Width = baseWidth * scale;
        Height = baseHeight * scale;
        Settings.ShowStats = false;
        Settings.ShowHistory = false;
        Settings.ShowTrails = false;
        Settings.ShowAnalog = false;
        Settings.Backdrop = false;
        if (Settings.Remember)
            Settings.Mode = mode;
        Settings.Save();
        if (IsLoaded)
            ApplyPositionPreset();
    }

    public void ApplyPositionPreset()
    {
        Rect area = SystemParameters.WorkArea;
        const double inset = 24;
        double availableX = Math.Max(0, area.Width - Width - inset * 2);
        double availableY = Math.Max(0, area.Height - Height - inset * 2);
        Left = area.Left + inset + availableX * Math.Clamp(Settings.OverlayXPercent, 0, 100) / 100d;
        Top = area.Top + inset + availableY * Math.Clamp(Settings.OverlayYPercent, 0, 100) / 100d;
    }

    private void UpdateGameVisibility()
    {
        if (hwnd == IntPtr.Zero)
            return;
        bool gameRunning = IsRocketLeagueRunning();
        bool shouldShow = !Settings.OnlyOverGame || gameRunning;
        if (autoHidden == shouldShow)
        {
            autoHidden = !shouldShow;
            Opacity = shouldShow ? Settings.OverlayOpacity : 0;
        }
        bool gameForeground = IsRocketLeagueForeground();
        ApplyClickThrough(autoHidden || gameForeground);
        if (shouldShow && gameForeground)
            SetWindowPos(hwnd, HwndTopmost, 0, 0, 0, 0, SwpNoMove | SwpNoSize | SwpNoActivate);
    }

    private static bool IsRocketLeagueRunning()
    {
        try
        {
            string processName = Path.GetFileNameWithoutExtension(Settings.GameProcess);
            Process[] processes = Process.GetProcessesByName(processName);
            try { return processes.Length > 0; }
            finally { foreach (Process p in processes) p.Dispose(); }
        }
        catch { return false; }
    }

    private static bool IsRocketLeagueForeground()
    {
        try
        {
            GetWindowThreadProcessId(GetForegroundWindow(), out uint processId);
            if (processId == 0)
                return false;
            using Process process = Process.GetProcessById((int)processId);
            string name = process.ProcessName;
            return name.Replace(" ", string.Empty).Contains(Settings.GameProcess, StringComparison.OrdinalIgnoreCase);
        }
        catch { return false; }
    }

    private void ApplyClickThrough(bool enabled)
    {
        if (hwnd == IntPtr.Zero)
            return;
        int style = GetWindowLong(hwnd, GwlExStyle);
        int updated = enabled
            ? style | WsExTransparent | WsExNoActivate
            : style & ~(WsExTransparent | WsExNoActivate);
        if (updated != style)
            SetWindowLong(hwnd, GwlExStyle, updated);
    }
}
