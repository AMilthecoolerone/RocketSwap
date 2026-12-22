using System.Runtime.InteropServices;

namespace RLInputOverlay.Input;

/// <summary>
/// Global low-level keyboard and mouse hooks (WH_KEYBOARD_LL / WH_MOUSE_LL).
/// Requires a message loop on the installing thread — install from the WPF UI thread.
/// </summary>
public static class KbmHook
{
    private const int WH_KEYBOARD_LL = 13;
    private const int WH_MOUSE_LL = 14;
    private const int WM_KEYDOWN = 0x0100, WM_KEYUP = 0x0101, WM_SYSKEYDOWN = 0x0104, WM_SYSKEYUP = 0x0105;
    private const int WM_LBUTTONDOWN = 0x0201, WM_LBUTTONUP = 0x0202;
    private const int WM_RBUTTONDOWN = 0x0204, WM_RBUTTONUP = 0x0205;
    private const int WM_MBUTTONDOWN = 0x0207, WM_MBUTTONUP = 0x0208;
    private const int WM_XBUTTONDOWN = 0x020B, WM_XBUTTONUP = 0x020C;
    private const int WM_MOUSEMOVE = 0x0200, WM_MOUSEWHEEL = 0x020A;

    private delegate IntPtr HookProc(int nCode, IntPtr wParam, IntPtr lParam);

    [DllImport("user32.dll", SetLastError = true)]
    private static extern IntPtr SetWindowsHookEx(int idHook, HookProc lpfn, IntPtr hMod, uint dwThreadId);

    [DllImport("user32.dll")]
    private static extern bool UnhookWindowsHookEx(IntPtr hhk);

    [DllImport("user32.dll")]
    private static extern IntPtr CallNextHookEx(IntPtr hhk, int nCode, IntPtr wParam, IntPtr lParam);

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
    private static extern IntPtr GetModuleHandle(string? lpModuleName);

    [StructLayout(LayoutKind.Sequential)]
    private struct KBDLLHOOKSTRUCT { public uint vkCode; public uint scanCode; public uint flags; public uint time; public IntPtr dwExtraInfo; }

    [StructLayout(LayoutKind.Sequential)]
    private struct MSLLHOOKSTRUCT { public int x; public int y; public uint mouseData; public uint flags; public uint time; public IntPtr dwExtraInfo; }

    // Keep delegate instances alive so the GC never collects an installed hook proc.
    private static readonly HookProc _kbProc = KeyboardProc;
    private static readonly HookProc _mouseProc = MouseProc;
    private static IntPtr _kbHook, _mouseHook;

    private static readonly bool[] _keys = new bool[256];
    public static bool LeftButton, RightButton, MiddleButton, XButton1, XButton2;
    public static int WheelDelta;   // accumulated, consumed by the renderer
    public static long LastActivityTicks;
    public static long PressCount;  // monotonic count of key/button down edges (no auto-repeat)

    private static int _lastX = int.MinValue, _lastY;
    private static double _accumDX, _accumDY;
    private static readonly object _mouseLock = new();

    public static bool Installed { get; private set; }

    public static bool IsKeyDown(int virtualKey) => virtualKey switch
    {
        0x10 => _keys[0x10] || _keys[0xA0] || _keys[0xA1],
        0x11 => _keys[0x11] || _keys[0xA2] || _keys[0xA3],
        0x12 => _keys[0x12] || _keys[0xA4] || _keys[0xA5],
        _ => _keys[virtualKey & 0xFF]
    };

    /// <summary>Returns accumulated mouse movement since the last call and resets it.</summary>
    public static (double dx, double dy) ConsumeMouseDelta()
    {
        lock (_mouseLock)
        {
            var d = (_accumDX, _accumDY);
            _accumDX = _accumDY = 0;
            return d;
        }
    }

    public static int ConsumeWheel()
    {
        return Interlocked.Exchange(ref WheelDelta, 0);
    }

    public static void Install()
    {
        if (Installed) return;
        IntPtr module = GetModuleHandle(null);
        _kbHook = SetWindowsHookEx(WH_KEYBOARD_LL, _kbProc, module, 0);
        _mouseHook = SetWindowsHookEx(WH_MOUSE_LL, _mouseProc, module, 0);
        Installed = _kbHook != IntPtr.Zero || _mouseHook != IntPtr.Zero;
    }

    public static void Uninstall()
    {
        if (_kbHook != IntPtr.Zero) { UnhookWindowsHookEx(_kbHook); _kbHook = IntPtr.Zero; }
        if (_mouseHook != IntPtr.Zero) { UnhookWindowsHookEx(_mouseHook); _mouseHook = IntPtr.Zero; }
        Installed = false;

        Array.Clear(_keys, 0, _keys.Length);
        LeftButton = RightButton = MiddleButton = XButton1 = XButton2 = false;
        Interlocked.Exchange(ref WheelDelta, 0);
        Interlocked.Exchange(ref LastActivityTicks, 0);
        Interlocked.Exchange(ref PressCount, 0);
        lock (_mouseLock)
        {
            _lastX = int.MinValue;
            _lastY = 0;
            _accumDX = _accumDY = 0;
        }
    }

    private static IntPtr KeyboardProc(int nCode, IntPtr wParam, IntPtr lParam)
    {
        if (nCode >= 0)
        {
            var data = Marshal.PtrToStructure<KBDLLHOOKSTRUCT>(lParam);
            int msg = (int)wParam;
            bool down = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
            bool up = msg == WM_KEYUP || msg == WM_SYSKEYUP;
            if (down || up)
            {
                bool wasDown = _keys[data.vkCode & 0xFF];
                _keys[data.vkCode & 0xFF] = down;
                if (down)
                {
                    LastActivityTicks = DateTime.UtcNow.Ticks;
                    if (!wasDown) Interlocked.Increment(ref PressCount);
                }
            }
        }
        return CallNextHookEx(_kbHook, nCode, wParam, lParam);
    }

    private static IntPtr MouseProc(int nCode, IntPtr wParam, IntPtr lParam)
    {
        if (nCode >= 0)
        {
            var data = Marshal.PtrToStructure<MSLLHOOKSTRUCT>(lParam);
            switch ((int)wParam)
            {
                case WM_LBUTTONDOWN: LeftButton = true; Touch(); break;
                case WM_LBUTTONUP: LeftButton = false; break;
                case WM_RBUTTONDOWN: RightButton = true; Touch(); break;
                case WM_RBUTTONUP: RightButton = false; break;
                case WM_MBUTTONDOWN: MiddleButton = true; Touch(); break;
                case WM_MBUTTONUP: MiddleButton = false; break;
                case WM_XBUTTONDOWN:
                    if (data.mouseData >> 16 == 1) XButton1 = true; else XButton2 = true;
                    Touch();
                    break;
                case WM_XBUTTONUP:
                    if (data.mouseData >> 16 == 1) XButton1 = false; else XButton2 = false;
                    break;
                case WM_MOUSEWHEEL:
                    Interlocked.Add(ref WheelDelta, (short)(data.mouseData >> 16));
                    Touch();
                    break;
                case WM_MOUSEMOVE:
                    if (_lastX != int.MinValue)
                    {
                        lock (_mouseLock)
                        {
                            _accumDX += data.x - _lastX;
                            _accumDY += data.y - _lastY;
                        }
                    }
                    _lastX = data.x;
                    _lastY = data.y;
                    break;
            }
        }
        return CallNextHookEx(_mouseHook, nCode, wParam, lParam);

        static void Touch()
        {
            LastActivityTicks = DateTime.UtcNow.Ticks;
            Interlocked.Increment(ref PressCount);
        }
    }
}
