using System.ComponentModel;
using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Security.Cryptography.X509Certificates;

namespace Rocket_Swap;

// Facts recorded when a program connecting to the local title proxy rejects
// its certificate (report 24: Schannel 0x80090327, certificate unknown).
// Only a category of the connecting program is recorded, never another
// program's name: the game, RocketSwap, another program (for example
// security software filtering HTTPS) or unknown.
internal static class LocalTlsDiagnostics
{
    private const int AfInet = 2;
    private const int TcpTableOwnerPidConnections = 4;

    [StructLayout(LayoutKind.Sequential)]
    private struct TcpRowOwnerPid
    {
        public uint State, LocalAddr, LocalPort, RemoteAddr, RemotePort, OwningPid;
    }

    [DllImport("iphlpapi.dll", SetLastError = true)]
    private static extern uint GetExtendedTcpTable(IntPtr table, ref int size, bool sort, int family, int tableClass, uint reserved);

    private static int Port(uint raw) => (int)(((raw & 0xFF) << 8) | ((raw >> 8) & 0xFF));

    // The process that owns the client end of an accepted loopback connection.
    // Read at accept time: a client that rejects the certificate closes at once.
    internal static int? ClientProcessId(TcpClient accepted)
    {
        try
        {
            if (accepted.Client.RemoteEndPoint is not IPEndPoint remote || accepted.Client.LocalEndPoint is not IPEndPoint local ||
                remote.AddressFamily != AddressFamily.InterNetwork)
                return null;
            int size = 0;
            GetExtendedTcpTable(IntPtr.Zero, ref size, false, AfInet, TcpTableOwnerPidConnections, 0);
            for (int attempt = 0; attempt < 3 && size > 0; ++attempt)
            {
                IntPtr buffer = Marshal.AllocHGlobal(size);
                try
                {
                    uint status = GetExtendedTcpTable(buffer, ref size, false, AfInet, TcpTableOwnerPidConnections, 0);
                    if (status == 122) continue; // ERROR_INSUFFICIENT_BUFFER: the table grew.
                    if (status != 0) return null;
                    int count = Marshal.ReadInt32(buffer);
                    int rowSize = Marshal.SizeOf<TcpRowOwnerPid>();
                    for (int i = 0; i < count; ++i)
                    {
                        var row = Marshal.PtrToStructure<TcpRowOwnerPid>(buffer + 4 + i * rowSize);
                        // The client's row: its local port is our remote port, and it
                        // is connected to our listening port.
                        if (Port(row.LocalPort) == remote.Port && Port(row.RemotePort) == local.Port &&
                            new IPAddress(row.LocalAddr).Equals(remote.Address))
                            return (int)row.OwningPid;
                    }
                    return null;
                }
                finally { Marshal.FreeHGlobal(buffer); }
            }
        }
        catch (Exception) { }
        return null;
    }

    internal static string ClientCategory(int? processId)
    {
        if (processId is null or 0 or 4) return "unknown";
        if (processId == Environment.ProcessId) return "rocketswap";
        try
        {
            using var process = Process.GetProcessById(processId.Value);
            return Category(process.ProcessName);
        }
        catch (Exception) { return "unknown"; }
    }

    internal static string Category(string processName)
    {
        string name = processName.Trim();
        if (name.EndsWith(".exe", StringComparison.OrdinalIgnoreCase)) name = name[..^4];
        if (name.Equals("RocketLeague", StringComparison.OrdinalIgnoreCase)) return "game";
        if (name.StartsWith("RocketSwap", StringComparison.OrdinalIgnoreCase)) return "rocketswap";
        return name.Length == 0 ? "unknown" : "other";
    }

    internal static string Trusted(string thumbprint, StoreLocation location)
    {
        try
        {
            using var store = new X509Store(StoreName.Root, location);
            store.Open(OpenFlags.ReadOnly | OpenFlags.OpenExistingOnly);
            X509Certificate2Collection found = store.Certificates.Find(X509FindType.FindByThumbprint, thumbprint, validOnly: false);
            bool present = found.Count > 0;
            foreach (X509Certificate2 certificate in found) certificate.Dispose();
            return present ? "yes" : "no";
        }
        catch (Exception) { return "unknown"; }
    }

    internal static string Win32Code(Exception error)
    {
        for (Exception? current = error; current != null; current = current.InnerException)
            if (current is Win32Exception win32) return "0x" + win32.NativeErrorCode.ToString("X8");
        return "none";
    }

    // Structured fields first so the report and the app can read them.
    internal static string Describe(Exception error, string client, X509Certificate2? certificate, DateTimeOffset? createdAt)
    {
        string thumbprint = certificate?.Thumbprint ?? "";
        string machine = thumbprint.Length == 0 ? "unknown" : Trusted(thumbprint, StoreLocation.LocalMachine);
        string user = thumbprint.Length == 0 ? "unknown" : Trusted(thumbprint, StoreLocation.CurrentUser);
        string age = createdAt is { } created ? ((long)(DateTimeOffset.UtcNow - created).TotalSeconds).ToString() : "unknown";
        return "stage=local_tls client=" + client + " win32=" + Win32Code(error) +
               " trusted_machine=" + machine + " trusted_user=" + user + " certificate_age_s=" + age;
    }
}
