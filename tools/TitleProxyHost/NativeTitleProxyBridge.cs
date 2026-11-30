using System.Diagnostics;
using System.Runtime.InteropServices;
using Newtonsoft.Json;
using Rocket_Swap;

namespace RocketSwap;

public static class NativeTitleProxyBridge
{
    [UnmanagedCallersOnly(EntryPoint = "SpawnLiveItems")]
    public static int SpawnLiveItems(nint requestPointer, nint resultPointer, int resultCapacity)
    {
        if (resultPointer == 0 || resultCapacity < 2) return 1;
        string result;
        int code = 0;
        try { result = TitleCatalogProxy.SpawnLiveItems(Marshal.PtrToStringUni(requestPointer) ?? ""); }
        catch (Exception ex) {
            result = JsonConvert.SerializeObject(new { success = false, error = ex.Message });
            code = 1;
        }
        if (result.Length >= resultCapacity) {
            result = "{\"success\":false,\"error\":\"Live item response exceeded its buffer.\"}";
            code = 1;
        }
        char[] chars = (result[..Math.Min(result.Length, resultCapacity - 1)] + '\0').ToCharArray();
        Marshal.Copy(chars, 0, resultPointer, chars.Length);
        return code;
    }

    private static readonly object Gate = new();
    private static Thread? worker;
    private static CancellationTokenSource? workerCancellation;
    private static string lastError = "";

    private static void Log(string message, bool error = false)
    {
        if (error) {
            Volatile.Write(ref lastError, message);
            PublicErrors.Report("Titles");
        }
    }

    [UnmanagedCallersOnly(EntryPoint = "GetTitleProxyLastError")]
    public static int GetTitleProxyLastError(nint resultPointer, int resultCapacity)
    {
        if (resultPointer == 0 || resultCapacity < 2) return 0;
        string result = Volatile.Read(ref lastError) ?? "";
        char[] chars = (result[..Math.Min(result.Length, resultCapacity - 1)] + '\0').ToCharArray();
        Marshal.Copy(chars, 0, resultPointer, chars.Length);
        return chars.Length - 1;
    }

    [UnmanagedCallersOnly(EntryPoint = "StartTitleProxy")]
    public static int StartTitleProxy(nint swapFilePointer)
        => StartCore(Marshal.PtrToStringUni(swapFilePointer) ?? "", TimeSpan.FromSeconds(20));

    private static int StartCore(string swapFile, TimeSpan startupTimeout)
    {
        lock (Gate)
        {
            if (worker?.IsAlive == true)
            {
                if (workerCancellation?.IsCancellationRequested == true) return 1;
                try
                {
                    var updatedConfig = CatalogProxyConfig.Parse(CatalogConfigFile.Read(swapFile));
                    TitleCatalogProxy.Start(updatedConfig, Log);
                    return 0;
                }
                catch (Exception ex)
                {
                    // The native caller reports this synchronous failure.
                    // Raising the background error event too sends duplicates.
                    lastError = StartupFailure(ex);
                    return 1;
                }
            }
            lastError = "";
            // A fresh relay cannot replace trust/hosts state underneath an
            // already running game. Existing workers above can reload safely.
            if (GameSessionGuard.IsRunning()) {
                lastError = "Close Rocket League, then launch it through RocketSwap to prepare items and titles. [RS-H01]";
                return 1;
            }
            workerCancellation?.Dispose();
            workerCancellation = new CancellationTokenSource();
            var cancellation = workerCancellation.Token;
            var ready = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
            worker = new Thread(() => Run(swapFile, ready, cancellation)) { IsBackground = true, Name = "RocketSwap title proxy" };
            worker.Start();
            if (!ready.Task.Wait(startupTimeout)) { workerCancellation.Cancel(); lastError = "Startup timed out. Please retry. [RS-H01]"; return 1; }
            // Request errors arrive independently of startup. Only the ready
            // result decides whether this worker successfully started.
            return ready.Task.Result ? 0 : 1;
        }
    }

    [UnmanagedCallersOnly(EntryPoint = "RepairTitleProxy")]
    public static int RepairTitleProxy(nint configPointer, nint resultPointer, int resultCapacity)
    {
        if (resultPointer == 0 || resultCapacity < 2) return 1;
        bool success = false;
        string reason = "";
        try {
            lock (Gate) {
                if (GameSessionGuard.IsRunning()) throw new InvalidOperationException("Close Rocket League before fixing items and titles.");
                workerCancellation?.Cancel();
                if (worker?.IsAlive == true && !worker.Join(TimeSpan.FromSeconds(10)))
                    throw new TimeoutException("The previous startup is still stopping. Restart RocketSwap, then try Fix items and titles again.");
                if (TitleCatalogProxy.IsStarted) TitleCatalogProxy.Stop();
                // Check before cleanup: another running copy must retain its own
                // redirect and trusted endpoint. Never terminate the port owner.
                TitleCatalogProxy.CheckRecoveryPorts();
                TitleCatalogProxy.CleanupStale();
                int code = StartCore(Marshal.PtrToStringUni(configPointer) ?? "", TimeSpan.FromSeconds(45));
                if (code != 0) throw new InvalidOperationException(Volatile.Read(ref lastError));
                success = true;
            }
        } catch (Exception ex) { reason = ex.ToString(); }
        string result = JsonConvert.SerializeObject(new {
            success,
            message = success ? "Items and titles are ready. Launch Rocket League through RocketSwap." : RecoveryMessage(reason),
            technicalReason = reason
        });
        if (result.Length >= resultCapacity)
            result = JsonConvert.SerializeObject(new { success = false, message = "The recovery result could not be read. Restart RocketSwap and retry. [RS-H01]", technicalReason = "Recovery response exceeded its buffer." });
        if (result.Length >= resultCapacity) return 1;
        Marshal.Copy((result + '\0').ToCharArray(), 0, resultPointer, result.Length + 1);
        return 0; // Operation outcome is carried by the JSON response.
    }

    internal static string RecoveryMessage(string reason)
    {
        string text = reason.ToLowerInvariant();
        if (text.Contains("close rocket league")) return "Close Rocket League before fixing items and titles.";
        if (text.Contains("stage=hosts_"))
            return "RocketSwap could not update the Windows hosts file. Close other customization tools and check your security app's blocked actions, then retry. [RS-H01]";
        if (text.Contains("unauthorized") || text.Contains("access is denied") || text.Contains("administrator"))
            return "Windows blocked the required changes. Run RocketSwap as administrator and check your security app's blocked actions. [RS-H01]";
        if (text.Contains("another rocketswap session"))
            return "Another RocketSwap copy is preparing items and titles. Close that copy and retry. [RS-H01]";
        if (text.Contains("local port ")) return "Another app is using a required local port. Close other RocketSwap copies or game customization tools, then retry. [RS-H01]";
        if (text.Contains("previous startup is still stopping")) return "The previous startup is still stopping. Restart RocketSwap, then try Fix items and titles again. [RS-H01]";
        if (text.Contains("stage=upstream_dns result=local_only"))
            return "The game service address points back to this PC. Close other game tools that redirect connections and check any DNS filtering or ad blocker, then retry. [RS-H01]";
        if (text.Contains("already redirects")) return "Another tool has changed the game's connection settings. Restore those settings in that tool, then retry. [RS-H01]";
        if (text.Contains("resolve") || text.Contains("socketexception") && text.Contains("host"))
            return "The game service address could not be found. Check your connection and any VPN or DNS filtering, then retry. [RS-H01]";
        if (text.Contains("stage=loopback_tls_timeout"))
            return "RocketSwap's local connection check took too long. Close other heavy programs, make sure your security app is not scanning local connections, then retry. [RS-H01]";
        if (text.Contains("certificate") || text.Contains("authenticationexception") || text.Contains("cryptographic"))
            return "Windows could not verify the local connection. Check your Windows date and time and your security app's blocked actions. [RS-H01]";
        if (text.Contains("timed out") || text.Contains("timeout"))
            return "Startup still took too long. Restart RocketSwap and check your connection, then retry. [RS-H01]";
        return "Items and titles still could not start. Enable Send error reports in Settings, retry, and contact support. [RS-H01]";
    }

    private static string StartupFailure(Exception error)
        => RecoveryMessage(error.ToString()) + "\nTechnical cause:\n" + error;

    private static void Run(string swapFile, TaskCompletionSource<bool> ready, CancellationToken cancellation)
    {
        bool started = false;
        try
        {
            cancellation.ThrowIfCancellationRequested();
            string loadedConfig = CatalogConfigFile.Read(swapFile, cancellation);
            var config = CatalogProxyConfig.Parse(loadedConfig);
            if (!config.HasChanges) throw new InvalidDataException("No catalog changes were prepared.");
            TitleCatalogProxy.CleanupStale();
            TitleCatalogProxy.Start(config, Log);
            started = true;
            cancellation.ThrowIfCancellationRequested();
            Log($"In-process catalog engine ready with {config.Titles.Count} title swap(s).");
            ready.TrySetResult(true);
            void ReloadIfChanged()
            {
                cancellation.ThrowIfCancellationRequested();
                try {
                string current = CatalogConfigFile.Read(swapFile, cancellation);
                if (string.Equals(current, loadedConfig, StringComparison.Ordinal)) return;
                var updated = CatalogProxyConfig.Parse(current);
                if (!updated.HasChanges)
                    throw new InvalidDataException("The updated catalog settings contained no active changes.");
                TitleCatalogProxy.Start(updated, Log);
                loadedConfig = current;
                Log($"Catalog settings reloaded; {updated.LocalLoadoutOverride?.ProductIds?.Count ?? 0} local product rule(s) armed.");
                } catch (IOException ex) when (CatalogConfigFile.IsTransientRead(ex)) {
                    // A temporary writer/security-app lock is not a failed
                    // game connection. Keep the working settings and poll again.
                } catch (Exception ex) when (ex is not OperationCanceledException) {
                    // Partial writes and invalid updates must not tear down an
                    // established game session or remove its trusted certificate.
                    Log(ex.ToString(), true);
                }
            }
            // The app owns this runtime until shutdown. A timeout before launch
            // or between game sessions would remove the relay while the UI is
            // still open, so lobby item delivery could never reconnect.
            while (!cancellation.IsCancellationRequested)
            {
                ReloadIfChanged();
                if (cancellation.WaitHandle.WaitOne(250)) break;
            }
        }
        catch (OperationCanceledException) { lastError = "Startup was cancelled."; ready.TrySetResult(false); }
        catch (Exception ex) {
            lastError = StartupFailure(ex);
            if (ready.Task.IsCompletedSuccessfully && ready.Task.Result) Log(ex.ToString(), true);
            ready.TrySetResult(false);
        }
        finally { if (started) try {
            // Normal session monitoring already waited through its exit grace
            // period. Only an exceptional early exit needs an additional wait.
            if (GameSessionGuard.IsRunning()) GameSessionGuard.WaitUntilClosed();
            TitleCatalogProxy.Stop(Log);
        } catch (Exception ex) { Log(ex.Message, true); } }
    }

    [UnmanagedCallersOnly(EntryPoint = "CleanupTitleProxy")]
    public static int CleanupTitleProxy(nint unused)
    {
        try {
            lock (Gate) {
                if (GameSessionGuard.IsRunning()) return 1;
                workerCancellation?.Cancel();
                if (worker?.IsAlive == true && !worker.Join(TimeSpan.FromSeconds(5))) return 1;
                // Explicit Close must return a failure when hosts/certificate
                // restoration fails, rather than swallowing it as exit cleanup.
                TitleCatalogProxy.Stop(Log);
                TitleCatalogProxy.CleanupStale();
                return 0;
            }
        }
        catch (Exception ex) { Log(ex.Message, true); return 1; }
    }
}
