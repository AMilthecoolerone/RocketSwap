namespace RLInputOverlay.Input;

/// <summary>
/// Central input source for the overlay controls. Polls XInput and Sony HID pads once per frame
/// and exposes the most recently active controller. Safe to call from multiple controls —
/// Update() only does work once per ~4 ms.
/// </summary>
public static class InputHub
{
    private static SonyPadManager _sony = new();
    private static readonly long[] _xinputActive = new long[4];
    private static readonly long[] _xinputRetryAt = new long[4];
    private static readonly PadSnapshot[] _xinputPrev = new PadSnapshot[4];
    private static long _lastUpdateTicks;
    private static bool _started;
    private static bool _keyboardMouseEnabled;

    public static PadSnapshot Current;

    public static void Start()
    {
        if (_started) return;
        _started = true;
        _sony.Start();
        if (_keyboardMouseEnabled)
            KbmHook.Install();
    }

    /// <summary>Enables global keyboard/mouse capture only while the KBM overlay is selected.</summary>
    public static void SetKeyboardMouseEnabled(bool enabled)
    {
        _keyboardMouseEnabled = enabled;
        if (!_started) return;

        if (enabled)
            KbmHook.Install();
        else
            KbmHook.Uninstall();
    }

    public static void Shutdown()
    {
        if (_started)
        {
            _sony.Dispose();
            _sony = new SonyPadManager();
        }
        KbmHook.Uninstall();
        _started = false;
        _keyboardMouseEnabled = false;
        _lastUpdateTicks = 0;
        Array.Clear(_xinputRetryAt, 0, _xinputRetryAt.Length);
        Current = default;
    }

    public static void Update()
    {
        long now = DateTime.UtcNow.Ticks;
        if (now - _lastUpdateTicks < TimeSpan.TicksPerMillisecond * 4)
            return;
        _lastUpdateTicks = now;

        if (!_started) Start();

        PadSnapshot best = default;

        for (int i = 0; i < 4; i++)
        {
            // Empty XInput slots are comparatively expensive to enumerate. Poll a
            // disconnected slot every two seconds instead of every render frame.
            if (now < _xinputRetryAt[i])
                continue;

            if (XInputReader.TryPoll(i, out var snap))
            {
                _xinputRetryAt[i] = 0;
                if (snap.IsActive() || snap.Buttons != _xinputPrev[i].Buttons)
                    _xinputActive[i] = now;
                snap.LastActiveTicks = _xinputActive[i];
                _xinputPrev[i] = snap;

                if (!best.Connected || snap.LastActiveTicks > best.LastActiveTicks)
                    best = snap;
            }
            else
            {
                _xinputPrev[i] = default;
                _xinputRetryAt[i] = now + TimeSpan.TicksPerSecond * 2;
            }
        }

        var sony = _sony.GetSnapshot();
        if (sony.Connected && (!best.Connected || sony.LastActiveTicks >= best.LastActiveTicks))
            best = sony;

        if (best.Connected)
        {
            Current = best;
        }
        else
        {
            // Keep the last style so the graphic doesn't flip while disconnected.
            var keep = Current;
            keep.Connected = false;
            keep.Buttons = PadButtons.None;
            keep.LX = keep.LY = keep.RX = keep.RY = keep.LT = keep.RT = 0;
            Current = keep;
        }

        InputStats.Update(in Current);
    }
}
