using System.IO;
using Microsoft.Win32.SafeHandles;
using Timer = System.Threading.Timer;

namespace RLInputOverlay.Input;

/// <summary>
/// Reads Sony DualShock 4 and DualSense controllers directly over HID (USB and Bluetooth).
/// Rescans for devices every few seconds; each connected pad gets a blocking reader thread.
/// </summary>
public sealed class SonyPadManager : IDisposable
{
    private const ushort SONY_VID = 0x054C;
    // DS4 v1, DS4 v2, DS4 USB wireless adapter, DualSense, DualSense Edge
    private static readonly ushort[] Ds4Pids = { 0x05C2, 0x09CC, 0x0BA0 };
    private static readonly ushort[] DualSensePids = { 0x0CE6, 0x0DF2 };

    private readonly object _lock = new();
    private readonly Dictionary<string, PadReader> _readers = new();
    private Timer? _scanTimer;
    private bool _disposed;

    public void Start()
    {
        lock (_lock)
        {
            if (_disposed) return;
            _scanTimer ??= new Timer(_ => Scan(), null, TimeSpan.Zero, TimeSpan.FromSeconds(3));
        }
    }

    /// <summary>Latest snapshot from the most recently active Sony pad, or default if none connected.</summary>
    public PadSnapshot GetSnapshot()
    {
        lock (_lock)
        {
            PadSnapshot best = default;
            foreach (var r in _readers.Values)
            {
                var s = r.Snapshot;
                if (s.Connected && s.LastActiveTicks >= best.LastActiveTicks)
                    best = s;
            }
            return best;
        }
    }

    private void Scan()
    {
        if (_disposed) return;
        List<string> paths;
        try { paths = HidNative.EnumerateHidPaths(); }
        catch { return; }

        lock (_lock)
        {
            if (_disposed) return;

            // Prune dead readers.
            foreach (var key in _readers.Where(kv => kv.Value.Finished).Select(kv => kv.Key).ToList())
                _readers.Remove(key);

            foreach (string path in paths)
            {
                if (_readers.ContainsKey(path)) continue;

                SafeFileHandle handle = HidNative.OpenDevice(path);
                if (handle.IsInvalid) { handle.Dispose(); continue; }

                var attrs = new HidNative.HIDD_ATTRIBUTES { Size = System.Runtime.InteropServices.Marshal.SizeOf<HidNative.HIDD_ATTRIBUTES>() };
                if (!HidNative.HidD_GetAttributes(handle, ref attrs) || attrs.VendorID != SONY_VID)
                {
                    handle.Dispose();
                    continue;
                }

                bool isDs4 = Ds4Pids.Contains(attrs.ProductID);
                bool isDualSense = DualSensePids.Contains(attrs.ProductID);
                if (!isDs4 && !isDualSense) { handle.Dispose(); continue; }

                // Gamepads expose usage page 0x01 / usage 0x05; skip auxiliary HID interfaces (audio etc.).
                if (!HidNative.TryGetCaps(handle, out var caps) || caps.UsagePage != 0x01 || caps.Usage != 0x05)
                {
                    handle.Dispose();
                    continue;
                }

                var reader = new PadReader(handle, caps.InputReportByteLength, isDualSense);
                _readers[path] = reader;
                reader.Run();
            }
        }
    }

    public void Dispose()
    {
        Timer? scanTimer;
        lock (_lock)
        {
            if (_disposed) return;
            _disposed = true;
            scanTimer = _scanTimer;
            _scanTimer = null;
            foreach (var r in _readers.Values) r.Stop();
            _readers.Clear();
        }
        scanTimer?.Dispose();
    }

    private sealed class PadReader
    {
        private readonly SafeFileHandle _handle;
        private readonly int _reportLength;
        private readonly bool _isDualSense;
        private volatile bool _stop;
        private PadSnapshot _snapshot;
        private readonly object _snapLock = new();

        public bool Finished { get; private set; }

        public PadReader(SafeFileHandle handle, int reportLength, bool isDualSense)
        {
            _handle = handle;
            _reportLength = Math.Max(reportLength, 16);
            _isDualSense = isDualSense;
        }

        public PadSnapshot Snapshot
        {
            get { lock (_snapLock) return _snapshot; }
        }

        public void Run()
        {
            var t = new Thread(ReadLoop) { IsBackground = true, Name = "SonyPadReader" };
            t.Start();
        }

        public void Stop()
        {
            _stop = true;
            _handle.Dispose(); // unblocks the pending Read
        }

        private void ReadLoop()
        {
            try
            {
                using var stream = new FileStream(_handle, FileAccess.Read, _reportLength, isAsync: false);
                byte[] buf = new byte[Math.Max(_reportLength, 128)];
                var prev = default(PadSnapshot);

                while (!_stop)
                {
                    int n = stream.Read(buf, 0, buf.Length);
                    if (n <= 0) break;

                    PadSnapshot snap = _isDualSense ? ParseDualSense(buf, n) : ParseDs4(buf, n);
                    if (!snap.Connected) continue;

                    snap.LastActiveTicks = snap.IsActive() ? DateTime.UtcNow.Ticks : prev.LastActiveTicks;
                    prev = snap;
                    lock (_snapLock) _snapshot = snap;
                }
            }
            catch
            {
                // Device unplugged or read error — reader ends, manager rescans.
            }
            finally
            {
                lock (_snapLock) _snapshot = default;
                Finished = true;
            }
        }

        private static float Axis(byte v) => Math.Clamp((v - 128) / 127f, -1f, 1f);

        private static PadButtons Dpad(int hat) => (hat & 0x0F) switch
        {
            0 => PadButtons.DpadUp,
            1 => PadButtons.DpadUp | PadButtons.DpadRight,
            2 => PadButtons.DpadRight,
            3 => PadButtons.DpadDown | PadButtons.DpadRight,
            4 => PadButtons.DpadDown,
            5 => PadButtons.DpadDown | PadButtons.DpadLeft,
            6 => PadButtons.DpadLeft,
            7 => PadButtons.DpadUp | PadButtons.DpadLeft,
            _ => PadButtons.None,
        };

        /// <summary>DS4: USB report 0x01 (data at offset 1) or BT report 0x11 (data at offset 3).</summary>
        private static PadSnapshot ParseDs4(byte[] r, int len)
        {
            int o;
            if (r[0] == 0x01 && len >= 10) o = 1;
            else if (r[0] == 0x11 && len >= 12) o = 3;
            else return default;

            return FromDs4Layout(r, o);
        }

        /// <summary>Shared DS4-style layout: sticks, hat+face byte, shoulder byte, PS byte, analog triggers.</summary>
        private static PadSnapshot FromDs4Layout(byte[] r, int o)
        {
            PadButtons b = Dpad(r[o + 4]);
            byte face = r[o + 4];
            if ((face & 0x10) != 0) b |= PadButtons.West;   // Square
            if ((face & 0x20) != 0) b |= PadButtons.South;  // Cross
            if ((face & 0x40) != 0) b |= PadButtons.East;   // Circle
            if ((face & 0x80) != 0) b |= PadButtons.North;  // Triangle

            byte sh = r[o + 5];
            if ((sh & 0x01) != 0) b |= PadButtons.LB;
            if ((sh & 0x02) != 0) b |= PadButtons.RB;
            if ((sh & 0x10) != 0) b |= PadButtons.Select;
            if ((sh & 0x20) != 0) b |= PadButtons.Start;
            if ((sh & 0x40) != 0) b |= PadButtons.L3;
            if ((sh & 0x80) != 0) b |= PadButtons.R3;

            byte sys = r[o + 6];
            if ((sys & 0x01) != 0) b |= PadButtons.Guide;
            if ((sys & 0x02) != 0) b |= PadButtons.Touchpad;

            return new PadSnapshot
            {
                Connected = true,
                Style = PadStyle.Ps4,
                Buttons = b,
                LX = Axis(r[o]),
                LY = Axis(r[o + 1]),
                RX = Axis(r[o + 2]),
                RY = Axis(r[o + 3]),
                LT = r[o + 7] / 255f,
                RT = r[o + 8] / 255f,
            };
        }

        /// <summary>
        /// DualSense: USB report 0x01 (full layout, offset 1), BT report 0x31 (full layout, offset 2),
        /// BT "simple" report 0x01 (~10 bytes, DS4-style layout).
        /// </summary>
        private static PadSnapshot ParseDualSense(byte[] r, int len)
        {
            int o;
            if (r[0] == 0x01 && len >= 30) o = 1;                   // USB full report (64 bytes)
            else if (r[0] == 0x31 && len >= 14) o = 2;              // BT full report (78 bytes)
            else if (r[0] == 0x01 && len >= 10)                     // BT simple report (~10 bytes)
            {
                var simple = FromDs4Layout(r, 1);
                simple.Style = PadStyle.Ps5;
                return simple;
            }
            else return default;

            PadButtons b = Dpad(r[o + 7]);
            byte face = r[o + 7];
            if ((face & 0x10) != 0) b |= PadButtons.West;
            if ((face & 0x20) != 0) b |= PadButtons.South;
            if ((face & 0x40) != 0) b |= PadButtons.East;
            if ((face & 0x80) != 0) b |= PadButtons.North;

            byte sh = r[o + 8];
            if ((sh & 0x01) != 0) b |= PadButtons.LB;
            if ((sh & 0x02) != 0) b |= PadButtons.RB;
            if ((sh & 0x10) != 0) b |= PadButtons.Select;
            if ((sh & 0x20) != 0) b |= PadButtons.Start;
            if ((sh & 0x40) != 0) b |= PadButtons.L3;
            if ((sh & 0x80) != 0) b |= PadButtons.R3;

            byte sys = r[o + 9];
            if ((sys & 0x01) != 0) b |= PadButtons.Guide;
            if ((sys & 0x02) != 0) b |= PadButtons.Touchpad;

            return new PadSnapshot
            {
                Connected = true,
                Style = PadStyle.Ps5,
                Buttons = b,
                LX = Axis(r[o]),
                LY = Axis(r[o + 1]),
                RX = Axis(r[o + 2]),
                RY = Axis(r[o + 3]),
                LT = r[o + 4] / 255f,
                RT = r[o + 5] / 255f,
            };
        }
    }
}
