using System.Runtime.InteropServices;

namespace RLInputOverlay.Input;

/// <summary>Polls Xbox-class controllers through XInput (xinput1_4.dll, present on Windows 8+).</summary>
public static class XInputReader
{
    [StructLayout(LayoutKind.Sequential)]
    private struct XINPUT_GAMEPAD
    {
        public ushort wButtons;
        public byte bLeftTrigger;
        public byte bRightTrigger;
        public short sThumbLX;
        public short sThumbLY;
        public short sThumbRX;
        public short sThumbRY;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct XINPUT_STATE
    {
        public uint dwPacketNumber;
        public XINPUT_GAMEPAD Gamepad;
    }

    [DllImport("xinput1_4.dll", EntryPoint = "XInputGetState")]
    private static extern int XInputGetState(int dwUserIndex, out XINPUT_STATE pState);

    private const ushort DPAD_UP = 0x0001, DPAD_DOWN = 0x0002, DPAD_LEFT = 0x0004, DPAD_RIGHT = 0x0008;
    private const ushort START = 0x0010, BACK = 0x0020, L3 = 0x0040, R3 = 0x0080;
    private const ushort LB = 0x0100, RB = 0x0200, A = 0x1000, B = 0x2000, X = 0x4000, Y = 0x8000;

    public static bool TryPoll(int userIndex, out PadSnapshot snap)
    {
        snap = default;
        XINPUT_STATE state;
        try
        {
            if (XInputGetState(userIndex, out state) != 0)
                return false;
        }
        catch (DllNotFoundException)
        {
            return false;
        }

        var g = state.Gamepad;
        PadButtons b = PadButtons.None;
        if ((g.wButtons & A) != 0) b |= PadButtons.South;
        if ((g.wButtons & B) != 0) b |= PadButtons.East;
        if ((g.wButtons & X) != 0) b |= PadButtons.West;
        if ((g.wButtons & Y) != 0) b |= PadButtons.North;
        if ((g.wButtons & LB) != 0) b |= PadButtons.LB;
        if ((g.wButtons & RB) != 0) b |= PadButtons.RB;
        if ((g.wButtons & BACK) != 0) b |= PadButtons.Select;
        if ((g.wButtons & START) != 0) b |= PadButtons.Start;
        if ((g.wButtons & L3) != 0) b |= PadButtons.L3;
        if ((g.wButtons & R3) != 0) b |= PadButtons.R3;
        if ((g.wButtons & DPAD_UP) != 0) b |= PadButtons.DpadUp;
        if ((g.wButtons & DPAD_DOWN) != 0) b |= PadButtons.DpadDown;
        if ((g.wButtons & DPAD_LEFT) != 0) b |= PadButtons.DpadLeft;
        if ((g.wButtons & DPAD_RIGHT) != 0) b |= PadButtons.DpadRight;

        snap = new PadSnapshot
        {
            Connected = true,
            Style = PadStyle.Xbox,
            Buttons = b,
            LX = g.sThumbLX / 32767f,
            LY = -g.sThumbLY / 32767f,
            RX = g.sThumbRX / 32767f,
            RY = -g.sThumbRY / 32767f,
            LT = g.bLeftTrigger / 255f,
            RT = g.bRightTrigger / 255f,
        };
        return true;
    }
}
