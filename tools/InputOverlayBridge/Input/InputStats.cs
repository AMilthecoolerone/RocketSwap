namespace RLInputOverlay.Input;

/// <summary>
/// Session input statistics fed by <see cref="InputHub.Update"/> (UI thread, once per ~4 ms):
/// rolling APM over the last 60 seconds, total press count, and session time. Gamepad button
/// edges, trigger pulls past half travel, and keyboard/mouse presses (via KbmHook.PressCount)
/// all count.
/// </summary>
public static class InputStats
{
    private static readonly Queue<long> _window = new();
    private static PadButtons _prevButtons;
    private static bool _prevLT, _prevRT;
    private static long _prevKbmCount = KbmHook.PressCount;
    private static long _total;
    private static long _sessionStart = DateTime.UtcNow.Ticks;

    public static long TotalPresses => _total;
    public static TimeSpan SessionTime => TimeSpan.FromTicks(DateTime.UtcNow.Ticks - _sessionStart);
    public static int Apm { get { Prune(); return _window.Count; } }

    public static void Update(in PadSnapshot pad)
    {
        long now = DateTime.UtcNow.Ticks;

        var pressed = (pad.Buttons ^ _prevButtons) & pad.Buttons;
        _prevButtons = pad.Buttons;
        if (pressed != PadButtons.None)
        {
            for (int bit = 0; bit < 16; bit++)
                if ((pressed & (PadButtons)(1 << bit)) != 0) Register(now);
        }

        // Analog triggers become "presses" when they cross half travel.
        bool lt = pad.LT > 0.5f, rt = pad.RT > 0.5f;
        if (lt && !_prevLT) Register(now);
        if (rt && !_prevRT) Register(now);
        _prevLT = lt; _prevRT = rt;

        long kbm = KbmHook.PressCount;
        for (long i = _prevKbmCount; i < kbm; i++) Register(now);
        _prevKbmCount = kbm;

        Prune();
    }

    public static void Reset()
    {
        _window.Clear();
        _prevButtons = PadButtons.None;
        _prevLT = _prevRT = false;
        _prevKbmCount = KbmHook.PressCount;
        _total = 0;
        _sessionStart = DateTime.UtcNow.Ticks;
    }

    private static void Register(long ticks)
    {
        _window.Enqueue(ticks);
        _total++;
    }

    private static void Prune()
    {
        long cutoff = DateTime.UtcNow.Ticks - TimeSpan.TicksPerMinute;
        while (_window.Count > 0 && _window.Peek() < cutoff) _window.Dequeue();
    }
}
