using System.Net;
using System.Net.Sockets;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Text.Json;
using RocketSwap;

internal static class Program
{
    [DllImport("kernel32.dll")] private static extern void ExitProcess(uint code);
    private static void Assert(bool value, string message) { if (!value) throw new Exception(message); }
    private static byte[]? Snapshot(string path) => File.Exists(path) ? File.ReadAllBytes(path) : null;
    private static bool Same(byte[]? a, byte[]? b) => a == null ? b == null : b != null && a.SequenceEqual(b);
    private static unsafe JsonDocument Repair(string path)
    {
        var output = new char[32768];
        fixed (char* request = path)
        fixed (char* response = output) {
            delegate* unmanaged<nint, nint, int, int> call = &NativeTitleProxyBridge.RepairTitleProxy;
            Assert(call((nint)request, (nint)response, output.Length) == 0, "Recovery response failed.");
        }
        return JsonDocument.Parse(new string(output, 0, Array.IndexOf(output, '\0')));
    }
    private static void Main()
    {
        uint exit = 0;
        try {
            Assert(System.Diagnostics.Process.GetProcessesByName("RocketLeague").Length == 0, "Close Rocket League before these checks.");
            var assembly = typeof(NativeTitleProxyBridge).Assembly;
            var proxy = assembly.GetType("Rocket_Swap.TitleCatalogProxy")!;
            var check = proxy.GetMethod("CheckRecoveryPorts", BindingFlags.Static | BindingFlags.NonPublic)!;
            // Before invoking any recovery, prove both ports are initially free.
            check.Invoke(null, null);
            var hosts = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "drivers", "etc", "hosts");
            var marker = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "RocketSwapRS", "TitleProxy", "trusted-root.thumbprint");
            var oldHosts = Snapshot(hosts); var oldMarker = Snapshot(marker);
            foreach (int port in new[] { 443, 8025 }) {
                var listener = new TcpListener(IPAddress.Loopback, port);
                listener.Server.ExclusiveAddressUse = true;
                listener.Start();
                try {
                    using var result = Repair("unused-config.json");
                    Assert(!result.RootElement.GetProperty("success").GetBoolean(), "Recovery reported success with an occupied port.");
                    Assert(result.RootElement.GetProperty("message").GetString()!.Contains("Another app"), "Port conflict was not explained.");
                    Assert(result.RootElement.GetProperty("technicalReason").GetString()!.Contains($"Local port {port}"), "Actual port missing from diagnostic detail.");
                    Assert(Same(oldHosts, Snapshot(hosts)) && Same(oldMarker, Snapshot(marker)), "Blocked recovery changed another session's setup.");
                    // The listener must remain alive; recovery must not kill its owner.
                    using var client = new TcpClient(); client.Connect(IPAddress.Loopback, port);
                } finally { listener.Stop(); }
            }
            check.Invoke(null, null);
            var classify = typeof(NativeTitleProxyBridge).GetMethod("RecoveryMessage", BindingFlags.Static | BindingFlags.NonPublic)!;
            foreach (var item in new[] {
                ("UnauthorizedAccessException: denied", "Windows blocked"),
                ("Windows could not start a trusted TLS session with the temporary title-proxy certificate.", "Windows could not verify"),
                ("could not resolve config.psynet.gg", "service address"),
                ("Startup timed out", "took too long"),
                ("hosts file already redirects config.psynet.gg", "Another tool"),
                ("The Windows hosts file already redirects config.psynet.gg outside Rocket Swap's managed block. stage=catalog_hosts_entry result=unmanaged", "Another tool"),
                ("The real config.psynet.gg address could not be resolved. stage=upstream_dns result=local_only answers=2", "points back to this PC"),
                ("could not resolve config.psynet.gg before enabling the title proxy. stage=upstream_dns result=failed", "service address"),
                ("Close Rocket League", "Close Rocket League"),
                ("unknown failure", "Send error reports")
            }) Assert(((string)classify.Invoke(null, new object[] { item.Item1 })!).Contains(item.Item2), "Incorrect recovery advice: " + item.Item1);
            // Report 31: loopback-only answers are named as a local redirect.
            var usable = proxy.GetMethod("UsableUpstreamAddresses", BindingFlags.Static | BindingFlags.NonPublic)!;
            string UsableFailure(IPAddress[] input) {
                try { usable.Invoke(null, new object[] { input }); return ""; }
                catch (TargetInvocationException ex) { return ex.InnerException!.Message; }
            }
            Assert(UsableFailure(new[] { IPAddress.Loopback, IPAddress.IPv6Loopback }).Contains("result=local_only answers=2"), "Loopback-only DNS not identified.");
            Assert(UsableFailure(new[] { IPAddress.Any }).Contains("result=local_only answers=1"), "0.0.0.0 DNS block not identified.");
            Assert(UsableFailure(Array.Empty<IPAddress>()).Contains("result=empty"), "Empty DNS answer not identified.");
            var real = (IPAddress[])usable.Invoke(null, new object[] { new[] { IPAddress.IPv6Loopback, IPAddress.Parse("2606:4700::1"), IPAddress.Parse("104.18.1.1") } })!;
            Assert(real.Length == 2 && real[0].AddressFamily == AddressFamily.InterNetwork, "Real upstream addresses not kept IPv4-first.");
            var unmanaged = proxy.GetMethod("HasUnmanagedCatalogEntry", BindingFlags.Static | BindingFlags.NonPublic)!;
            bool Has(string text) => (bool)unmanaged.Invoke(null, new object[] { text })!;
            Assert(Has("127.0.0.1 localhost\r\n127.0.0.1   CONFIG.psynet.gg # other tool\r\n"), "Unmanaged catalog entry missed.");
            Assert(!Has("# 127.0.0.1 config.psynet.gg\r\n127.0.0.1 localhost\n"), "Commented entry treated as active.");
            Assert(!Has("127.0.0.1 notconfig.psynet.gg\n"), "Different host treated as catalog entry.");
            var isManaged = proxy.GetMethod("IsManagedTrustedRoot", BindingFlags.Static | BindingFlags.NonPublic)!;
            var markerOid = (string)proxy.GetField("ManagedCertificateExtensionOid", BindingFlags.Static | BindingFlags.NonPublic)!.GetValue(null)!;
            X509Certificate2 MakeCert(string cn, bool withMarker) {
                using var rsa = RSA.Create(2048);
                var req = new CertificateRequest("CN=" + cn, rsa, HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1);
                if (withMarker) req.CertificateExtensions.Add(new X509Extension(new Oid(markerOid), new byte[] { 0x05, 0x00 }, false));
                return req.CreateSelfSigned(DateTimeOffset.UtcNow.AddMinutes(-1), DateTimeOffset.UtcNow.AddHours(1));
            }
            using (var currentCert = MakeCert("config.psynet.gg", true))
                Assert((bool)isManaged.Invoke(null, new object[] { currentCert })!, "Current config.psynet.gg managed cert was skipped.");
            using (var unmarkedCert = MakeCert("config.psynet.gg", false))
                Assert(!(bool)isManaged.Invoke(null, new object[] { unmarkedCert })!, "Unmarked cert matched as managed.");
            using (var unrelatedCert = MakeCert("example.com", true))
                Assert(!(bool)isManaged.Invoke(null, new object[] { unrelatedCert })!, "Unrelated CN matched as managed.");
            Console.WriteLine("PASS: occupied 443/8025 refused, listeners retained, hosts/marker unchanged, actionable recovery messages.");
        } catch (Exception ex) { Console.Error.WriteLine(ex); exit = 1; }
        // No service was started. Avoid unrelated managed exit cleanup in a
        // test process that never owns the user's hosts/certificate state.
        ExitProcess(exit);
    }
}
