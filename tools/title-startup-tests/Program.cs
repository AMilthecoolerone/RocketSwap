using System.Reflection;
using RocketSwap;
using Rocket_Swap;

internal static class Program {
    private static void Check(bool ok, string reason) { if (!ok) throw new Exception(reason); }
    private static unsafe int Cleanup() {
        delegate* unmanaged<nint, int> call = &NativeTitleProxyBridge.CleanupTitleProxy;
        return call(0);
    }
    private static void Main(string[] args) {
        if (args.Length == 2 && args[0] == "--assembly") {
            VerifyPackagedReader(Path.GetFullPath(args[1]));
            return;
        }
        if (args.Length == 2 && args[0] == "--hosts-assembly") {
            VerifyPackagedHostsEditor(Path.GetFullPath(args[1]));
            return;
        }
        Check(NativeTitleProxyBridge.RecoveryMessage("stage=hosts_replace win32=5").Contains("Windows hosts file"),
              "Hosts replacement failure lost its specific public advice");
        // Report 28: a timed-out local connection check (its text also mentions
        // the certificate) is a timeout, not a date/time problem.
        string timedOut = NativeTitleProxyBridge.RecoveryMessage("System.InvalidOperationException: stage=loopback_tls_timeout elapsed_ms=30012 limit_ms=30000: the local connection check did not finish in time. ---> System.OperationCanceledException at the temporary title-proxy certificate");
        Check(timedOut.Contains("took too long") && !timedOut.Contains("date and time"), "Loopback timeout shown as a certificate/date problem");
        Check(NativeTitleProxyBridge.RecoveryMessage("Windows could not start a trusted TLS session with the temporary title-proxy certificate.").Contains("date and time"),
              "Certificate failure lost its advice");
        string root = Path.Combine(Path.GetTempPath(), "RS-title-startup-" + Guid.NewGuid());
        Directory.CreateDirectory(root);
        string config = Path.Combine(root, "config.json");
        File.WriteAllText(config, "{}");
        var start = typeof(NativeTitleProxyBridge).GetMethod("StartCore", BindingFlags.Static | BindingFlags.NonPublic)!;
        int Start() => (int)start.Invoke(null, new object[] { config, TimeSpan.FromSeconds(3) })!;
        try {
            GameSessionGuard.Running = true;
            Check(Start() == 1, "Fresh relay must refuse a running game");
            Check(TitleCatalogProxy.Cleanups == 0 && TitleCatalogProxy.Starts == 0, "Running game triggered cleanup/startup");
            GameSessionGuard.Running = false;
            TitleCatalogProxy.StartupFailure = true;
            Check(Start() == 1 && PublicErrors.Reports == 0, "Synchronous startup failure produced a duplicate background report");
            var failureField = typeof(NativeTitleProxyBridge).GetField("lastError", BindingFlags.Static | BindingFlags.NonPublic)!;
            string failure = (string)failureField.GetValue(null)!;
            Check(failure.Contains("[RS-H01]\nTechnical cause:\n") && failure.Contains("Fixture startup failure"),
                "Startup lost its safe recovery advice or private technical cause");
            Check(Cleanup() == 0, "Failed worker could not finish cleanup");
            TitleCatalogProxy.StartupFailure = false;
            TitleCatalogProxy.RequestFailureDuringStart = true;
            Check(Start() == 0, "An independent TLS request failure incorrectly failed successful startup");
            Check(TitleCatalogProxy.IsStarted, "Fixture worker did not start");
            Check(PublicErrors.Reports == 1, "Independent request failure was not reported");
            GameSessionGuard.Running = true;
            Check(Start() == 0, "Existing relay could not reload while game was running");
            Check(Cleanup() == 1 && TitleCatalogProxy.IsStarted, "Live relay was torn down");
            GameSessionGuard.Running = false;
            Check(Cleanup() == 0 && !TitleCatalogProxy.IsStarted, "Closed relay could not clean up");
            TitleCatalogProxy.RequestFailureDuringStart = false;
            int reports = PublicErrors.Reports;
            using (var exclusive = new FileStream(config, FileMode.Open, FileAccess.ReadWrite, FileShare.None)) {
                var delayedStart = Task.Run(Start);
                Thread.Sleep(150);
                exclusive.Dispose();
                Check(delayedStart.GetAwaiter().GetResult() == 0, "Temporary startup file lock was not retried");
            }
            using (var exclusive = new FileStream(config, FileMode.Open, FileAccess.ReadWrite, FileShare.None)) {
                Thread.Sleep(1600);
                Check(TitleCatalogProxy.IsStarted && PublicErrors.Reports == reports, "A reload file lock tore down or reported failure for the working relay");
            }
            using (var snapshot = new FileStream(config, FileMode.Open, FileAccess.Read,
                FileShare.ReadWrite | FileShare.Delete)) {
                string replacement = config + ".new";
                File.WriteAllText(replacement, "{\"updated\":true}");
                File.Replace(replacement, config, null);
                using var reader = new StreamReader(snapshot);
                Check(reader.ReadToEnd() == "{}", "Replacing config invalidated its existing snapshot");
            }
            SpinWait.SpinUntil(() => Volatile.Read(ref TitleCatalogProxy.Updates) > 0, 3000);
            Check(Volatile.Read(ref TitleCatalogProxy.Updates) > 0, "Relay did not reload after the lock cleared");
            Check(PublicErrors.Reports == reports && Cleanup() == 0, "Config reload raised an error or failed cleanup");
            Console.WriteLine("PASS: running-game startup refusal without cleanup, successful startup despite independent TLS failure, live reload and cleanup guards. No listeners, hosts or certificates used.");
            Console.WriteLine("PASS: transient exclusive config locks at startup/reload, snapshot-safe replacement and successful reload after lock release.");
        } finally { GameSessionGuard.Running = false; Cleanup(); Directory.Delete(root, true); }
    }
    private static Assembly LoadPackagedAssembly(string assemblyPath) {
        System.Runtime.Loader.AssemblyLoadContext.Default.Resolving += (_, name) => {
            string dependency = Path.Combine(Path.GetDirectoryName(assemblyPath)!, name.Name + ".dll");
            return File.Exists(dependency) ? Assembly.LoadFrom(dependency) : null;
        };
        return Assembly.LoadFrom(assemblyPath);
    }
    private static void VerifyPackagedReader(string assemblyPath) {
        var assembly = LoadPackagedAssembly(assemblyPath);
        const BindingFlags flags = BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic;
        var reader = assembly.GetTypes().SelectMany(type => type.GetMethods(flags)).Single(method =>
            method.ReturnType == typeof(string) && method.GetParameters().Select(p => p.ParameterType)
                .SequenceEqual(new[] { typeof(string), typeof(CancellationToken) }));
        string root = Path.Combine(Path.GetTempPath(), "RS-packaged-config-" + Guid.NewGuid());
        Directory.CreateDirectory(root);
        string config = Path.Combine(root, "config.json");
        string Read(CancellationToken cancellation = default) =>
            (string)reader.Invoke(null, new object[] { config, cancellation })!;
        try {
            File.WriteAllText(config, "complete config");
            using (var blocker = new FileStream(config, FileMode.Open, FileAccess.ReadWrite, FileShare.None)) {
                var pending = Task.Run(() => Read());
                Thread.Sleep(150);
                blocker.Dispose();
                Check(pending.GetAwaiter().GetResult() == "complete config", "Protected config reader did not recover a temporary lock");
            }
            using var cancelled = new CancellationTokenSource();
            cancelled.Cancel();
            try { Read(cancelled.Token); throw new Exception("Protected reader ignored cancellation"); }
            catch (TargetInvocationException ex) when (ex.InnerException is OperationCanceledException) { }
            Console.WriteLine("PASS: final protected config reader retries an actual exclusive file lock and preserves cancellation. No relay or trust changes.");
        } finally { Directory.Delete(root, true); }
    }

    private static void VerifyPackagedHostsEditor(string assemblyPath) {
        var assembly = LoadPackagedAssembly(assemblyPath);
        const BindingFlags flags = BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic;
        var editor = assembly.GetTypes().SelectMany(type => type.GetMethods(flags)).Single(method =>
            method.ReturnType == typeof(void) && method.GetParameters().Select(p => p.ParameterType)
                .SequenceEqual(new[] { typeof(string), typeof(Func<string, string>) }));
        string root = Path.Combine(Path.GetTempPath(), "RS-hosts-editor-" + Guid.NewGuid());
        Directory.CreateDirectory(root);
        string path = Path.Combine(root, "hosts-fixture");
        void Edit(Func<string, string> transform) => editor.Invoke(null, new object[] { path, transform });
        try {
            Edit(text => text);
            Check(!File.Exists(path), "No-op recovery created a missing hosts file");
            const string original = "# fixture\r\n";
            const string unrelated = "192.0.2.1 unrelated.example\r\n";
            const string managed = "127.0.0.1 managed.example\r\n";
            File.WriteAllText(path, original);
            int snapshots = 0;
            Task pending;
            using (var blocker = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite)) {
                pending = Task.Run(() => Edit(text => {
                    Interlocked.Increment(ref snapshots);
                    return text + managed;
                }));
                Check(SpinWait.SpinUntil(() => Volatile.Read(ref snapshots) >= 2, 3000),
                      "Temporary replacement lock did not trigger a fresh snapshot");
                File.AppendAllText(path, unrelated);
            }
            pending.GetAwaiter().GetResult();
            string expected = original + unrelated + managed;
            Check(File.ReadAllText(path) == expected, "Retry discarded an unrelated hosts change");

            File.SetAttributes(path, File.GetAttributes(path) | FileAttributes.ReadOnly);
            try {
                Edit(text => text + "should not be committed");
                throw new Exception("Read-only hosts file unexpectedly changed");
            } catch (TargetInvocationException ex) when (ex.InnerException is IOException denied) {
                Check(denied.Message.Contains("stage=hosts_replace") && denied.Message.Contains("win32=5") &&
                      denied.Message.Contains("attempts=4"), "Persistent replacement denial lost its operation or error");
            }
            Check(File.ReadAllText(path) == expected && File.GetAttributes(path).HasFlag(FileAttributes.ReadOnly),
                  "Persistent denial changed the file or cleared its protection");
            Check(Directory.EnumerateFiles(root).Count() == 1, "A temporary replacement file was left behind");
            Console.WriteLine("PASS: packaged hosts editor retries a real lock, preserves concurrent entries, and reports persistent access denial without changing the file.");
        } finally {
            if (File.Exists(path)) File.SetAttributes(path, FileAttributes.Normal);
            File.Delete(path);
            Directory.Delete(root);
        }
    }
}

namespace RocketSwap {
    internal static class PublicErrors { internal static int Reports; internal static void Report(string feature) { Reports++; } }
}
namespace Rocket_Swap {
    internal static class GameSessionGuard {
        internal static bool Running;
        internal static bool IsRunning() => Running;
        internal static void WaitUntilClosed() { if (Running) throw new Exception("Unexpected game wait"); }
    }
    internal sealed class CatalogProxyConfig {
        internal bool HasChanges => true;
        internal List<int> Titles = new();
        internal LocalProducts? LocalLoadoutOverride;
        internal bool Updated;
        internal static CatalogProxyConfig Parse(string json) => new() { Updated = json.Contains("updated") };
    }
    internal sealed class LocalProducts { internal List<int>? ProductIds; }
    internal static class TitleCatalogProxy {
        internal static bool IsStarted;
        internal static int Cleanups, Starts;
        internal static bool RequestFailureDuringStart;
        internal static bool StartupFailure;
        internal static int Updates;
        internal static void Start(CatalogProxyConfig config, Action<string, bool> log) {
            if (StartupFailure) throw new InvalidOperationException("Fixture startup failure");
            if (config.Updated) Interlocked.Increment(ref Updates);
            IsStarted = true; Starts++;
            if (RequestFailureDuringStart) log("Titles: Local TLS handshake failed: fixture client rejected trust", true);
        }
        internal static void Stop(Action<string, bool>? log = null) { IsStarted = false; }
        internal static void CleanupStale() { Cleanups++; }
        internal static void CheckRecoveryPorts() {}
        internal static string SpawnLiveItems(string request) => "{}";
    }
}
