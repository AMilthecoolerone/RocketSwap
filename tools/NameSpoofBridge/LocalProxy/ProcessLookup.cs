using System;
using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;

namespace Rocket_Swap.LocalProxy;

internal static class ProcessLookup
{
    private const int AfInet = 2;
    private const int AfInet6 = 23;
    private const int TcpTableOwnerPidConnections = 4;

    [StructLayout(LayoutKind.Sequential)]
    private struct TcpRowOwnerPid
    {
        public uint State;
        public uint LocalAddr;
        public uint LocalPort;
        public uint RemoteAddr;
        public uint RemotePort;
        public uint OwningPid;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Tcp6RowOwnerPid
    {
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)]
        public byte[] LocalAddr;
        public uint LocalScopeId;
        public uint LocalPort;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)]
        public byte[] RemoteAddr;
        public uint RemoteScopeId;
        public uint RemotePort;
        public uint State;
        public uint OwningPid;
    }

    [DllImport("iphlpapi.dll", SetLastError = true)]
    private static extern uint GetExtendedTcpTable(
        IntPtr table,
        ref int size,
        bool sort,
        int family,
        int tableClass,
        uint reserved);

    private static int DecodePort(uint raw) => (int)(((raw & 0xFF) << 8) | ((raw >> 8) & 0xFF));

    internal static int? GetClientProcessId(TcpClient accepted)
    {
        try
        {
            if (accepted.Client.RemoteEndPoint is not IPEndPoint remote
                || accepted.Client.LocalEndPoint is not IPEndPoint local)
            {
                return null;
            }

            if (remote.AddressFamily == AddressFamily.InterNetwork)
                return FindIPv4OwnerPid(remote.Address, remote.Port, local.Port);

            if (remote.AddressFamily == AddressFamily.InterNetworkV6)
            {
                if (remote.Address.IsIPv4MappedToIPv6)
                    return FindIPv4OwnerPid(remote.Address.MapToIPv4(), remote.Port, local.Port);
                return FindIPv6OwnerPid(remote.Address, remote.Port, local.Port);
            }
        }
        catch
        {
        }

        return null;
    }

    internal static string? TryGetProcessName(int? processId)
    {
        if (processId is null or <= 0)
            return null;

        try
        {
            using Process process = Process.GetProcessById(processId.Value);
            return process.ProcessName;
        }
        catch
        {
            return null;
        }
    }

    private static int? FindIPv4OwnerPid(IPAddress clientAddress, int clientPort, int serverPort)
    {
        int size = 0;
        GetExtendedTcpTable(IntPtr.Zero, ref size, false, AfInet, TcpTableOwnerPidConnections, 0);
        for (int attempt = 0; attempt < 3 && size > 0; ++attempt)
        {
            IntPtr buffer = Marshal.AllocHGlobal(size);
            try
            {
                uint status = GetExtendedTcpTable(buffer, ref size, false, AfInet, TcpTableOwnerPidConnections, 0);
                if (status == 122) continue; // ERROR_INSUFFICIENT_BUFFER
                if (status != 0) return null;

                int count = Marshal.ReadInt32(buffer);
                int rowSize = Marshal.SizeOf<TcpRowOwnerPid>();
                for (int i = 0; i < count; ++i)
                {
                    var row = Marshal.PtrToStructure<TcpRowOwnerPid>(buffer + 4 + i * rowSize);
                    if (DecodePort(row.LocalPort) == clientPort
                        && DecodePort(row.RemotePort) == serverPort
                        && new IPAddress(row.LocalAddr).Equals(clientAddress))
                    {
                        return (int)row.OwningPid;
                    }
                }

                return null;
            }
            finally
            {
                Marshal.FreeHGlobal(buffer);
            }
        }

        return null;
    }

    private static int? FindIPv6OwnerPid(IPAddress clientAddress, int clientPort, int serverPort)
    {
        byte[] targetBytes = clientAddress.GetAddressBytes();
        int size = 0;
        GetExtendedTcpTable(IntPtr.Zero, ref size, false, AfInet6, TcpTableOwnerPidConnections, 0);
        for (int attempt = 0; attempt < 3 && size > 0; ++attempt)
        {
            IntPtr buffer = Marshal.AllocHGlobal(size);
            try
            {
                uint status = GetExtendedTcpTable(buffer, ref size, false, AfInet6, TcpTableOwnerPidConnections, 0);
                if (status == 122) continue; // ERROR_INSUFFICIENT_BUFFER
                if (status != 0) return null;

                int count = Marshal.ReadInt32(buffer);
                int rowSize = Marshal.SizeOf<Tcp6RowOwnerPid>();
                for (int i = 0; i < count; ++i)
                {
                    var row = Marshal.PtrToStructure<Tcp6RowOwnerPid>(buffer + 4 + i * rowSize);
                    if (DecodePort(row.LocalPort) == clientPort
                        && DecodePort(row.RemotePort) == serverPort
                        && row.LocalAddr != null
                        && row.LocalAddr.AsSpan().SequenceEqual(targetBytes))
                    {
                        return (int)row.OwningPid;
                    }
                }

                return null;
            }
            finally
            {
                Marshal.FreeHGlobal(buffer);
            }
        }

        return null;
    }
}
