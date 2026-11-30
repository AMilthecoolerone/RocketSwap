namespace RLInputOverlay.Input;

[Flags]
public enum PadButtons
{
    None      = 0,
    South     = 1 << 0,   // A / Cross
    East      = 1 << 1,   // B / Circle
    West      = 1 << 2,   // X / Square
    North     = 1 << 3,   // Y / Triangle
    LB        = 1 << 4,   // LB / L1
    RB        = 1 << 5,   // RB / R1
    Select    = 1 << 6,   // Back / Share / Create
    Start     = 1 << 7,   // Start / Options
    L3        = 1 << 8,
    R3        = 1 << 9,
    DpadUp    = 1 << 10,
    DpadDown  = 1 << 11,
    DpadLeft  = 1 << 12,
    DpadRight = 1 << 13,
    Guide     = 1 << 14,  // Xbox / PS button
    Touchpad  = 1 << 15,
}

public enum PadStyle { Xbox, Ps4, Ps5 }

/// <summary>Immutable snapshot of a gamepad's state. Sticks are -1..1 (screen convention: +Y is down), triggers 0..1.</summary>
public struct PadSnapshot
{
    public bool Connected;
    public PadStyle Style;
    public PadButtons Buttons;
    public float LX, LY, RX, RY, LT, RT;
    public long LastActiveTicks;

    public readonly bool Has(PadButtons b) => (Buttons & b) != 0;

    /// <summary>True if this snapshot shows meaningful user input compared to rest position.</summary>
    public readonly bool IsActive() =>
        Buttons != PadButtons.None ||
        Math.Abs(LX) > 0.15f || Math.Abs(LY) > 0.15f ||
        Math.Abs(RX) > 0.15f || Math.Abs(RY) > 0.15f ||
        LT > 0.1f || RT > 0.1f;
}
