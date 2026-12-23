using Microsoft.Win32;
using Rocket_Swap;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text.Json;

var data = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "RocketSwapRS", "NameSpoofing");
var snapshotPath = Path.Combine(data, "rs-proxy-snapshot.json");
var readyPath = Path.Combine(data, "ready");
try
{
    Directory.CreateDirectory(data);
}
catch (Exception ex)
{
    Console.Error.WriteLine("Name Spoofer could not access its per-user data folder: " + ex.Message);
    return 1;
}

void Log(string message) { RocketSwap.PublicErrors.FromStatus("Name", message); }

void TryRestoreProxy()
{
    try
    {
        RestoreProxy();
    }
    catch (Exception ex)
    {
        Log("Proxy restore error: " + ex.Message);
    }
}

void NotifyWindowsProxyChanged()
{
    // Registry writes alone do not invalidate WinINet/WinHTTP's cached proxy
    // configuration. Without both notifications Windows can continue routing
    // traffic to the stopped local proxy until the user opens Settings and
    // presses Save.
    ProxyWinInet.InternetSetOption(IntPtr.Zero, ProxyWinInet.SettingsChanged, IntPtr.Zero, 0);
    ProxyWinInet.InternetSetOption(IntPtr.Zero, ProxyWinInet.Refresh, IntPtr.Zero, 0);
}

void SetRocketSwapProxy()
{
    // Write the canonical WinINet loopback proxy form ourselves so Settings
    // and every browser parse it consistently.
    using var key = Registry.CurrentUser.OpenSubKey(
        @"Software\Microsoft\Windows\CurrentVersion\Internet Settings", true);
    if (key == null) throw new InvalidOperationException("Windows proxy settings could not be opened.");
    key.SetValue("ProxyServer", "127.0.0.1:8866", RegistryValueKind.String);
    key.SetValue("ProxyEnable", 1, RegistryValueKind.DWord);
    NotifyWindowsProxyChanged();
}

bool RocketSwapProxyIsActive() {
    using var key = Registry.CurrentUser.OpenSubKey(
        @"Software\Microsoft\Windows\CurrentVersion\Internet Settings");
    return Convert.ToInt32(key?.GetValue("ProxyEnable", 0)) != 0
        && IsRocketSwapProxy(Convert.ToString(key?.GetValue("ProxyServer", "")) ?? "");
}

void TryDeleteReadyMarker()
{
    try
    {
        File.Delete(readyPath);
    }
    catch (Exception ex)
    {
        Log("Ready-marker cleanup error: " + ex.Message);
    }
}

Dictionary<string, object?> SnapshotProxy() {
    using var key = Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Internet Settings");
    var result = new Dictionary<string, object?>();
    foreach (var name in new[] { "ProxyEnable", "ProxyServer", "ProxyOverride", "AutoConfigURL" })
        result[name] = key?.GetValue(name);
    return result;
}

void RestoreProxy() {
    using var key = Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Internet Settings", true);
    if (key == null) return;
    if (!File.Exists(snapshotPath)) {
        // Crash-safe fallback. Only undo RocketSwap's exact loopback endpoint;
        // never alter an unrelated proxy configured by the user or workplace.
        var enabled = Convert.ToInt32(key.GetValue("ProxyEnable", 0)) != 0;
        var server = Convert.ToString(key.GetValue("ProxyServer", "")) ?? "";
        if (enabled && IsRocketSwapProxy(server)) {
            key.SetValue("ProxyEnable", 0, RegistryValueKind.DWord);
            key.DeleteValue("ProxyServer", false);
            NotifyWindowsProxyChanged();
            Log("Removed abandoned RocketSwap loopback proxy without a snapshot.");
        }
        return;
    }
    Dictionary<string, JsonElement>? values;
    try { values = JsonSerializer.Deserialize<Dictionary<string, JsonElement>>(File.ReadAllText(snapshotPath)); }
    catch (Exception ex) {
        // A truncated crash snapshot must not strand Windows on a dead local
        // endpoint. Only disable it when the active value is recognizably ours.
        var server = Convert.ToString(key.GetValue("ProxyServer", "")) ?? "";
        if (IsRocketSwapProxy(server)) {
            key.SetValue("ProxyEnable", 0, RegistryValueKind.DWord);
            key.DeleteValue("ProxyServer", false);
            NotifyWindowsProxyChanged();
        }
        File.Delete(snapshotPath);
        Log("Discarded an unreadable proxy snapshot: " + ex.Message);
        return;
    }
    if (values == null) return;
    foreach (var name in new[] { "ProxyEnable", "ProxyServer", "ProxyOverride", "AutoConfigURL" }) {
        if (!values.TryGetValue(name, out var value) || value.ValueKind == JsonValueKind.Null) key.DeleteValue(name, false);
        else if (value.ValueKind == JsonValueKind.Number) key.SetValue(name, value.GetInt32(), RegistryValueKind.DWord);
        else key.SetValue(name, value.GetString() ?? "", RegistryValueKind.String);
    }
    NotifyWindowsProxyChanged();
    File.Delete(snapshotPath);
    Log("Previous Windows proxy configuration restored and refreshed.");
}

bool IsRocketSwapProxy(string value)
{
    var normalized = value.Replace(" ", "").ToLowerInvariant();
    if (normalized == "127.0.0.1:8866" || normalized == "localhost:8866") return true;
    var parts = normalized.Split(';', StringSplitOptions.RemoveEmptyEntries);
    if (parts.Length > 0 && parts.All(part =>
        part.EndsWith("=127.0.0.1:8866", StringComparison.Ordinal)
        || part.EndsWith("=localhost:8866", StringComparison.Ordinal))) return true;
    // Recover values left by the older malformed Fiddler registration shown
    // by Windows as "http=127.0.0.1:8866;https" with a blank Port field.
    return normalized.StartsWith("http=127.0.0.1:8866;https", StringComparison.Ordinal)
        || normalized.StartsWith("http=localhost:8866;https", StringComparison.Ordinal);
}

int WatchAndRecover(int processId)
{
    try
    {
        try
        {
            using var watched = Process.GetProcessById(processId);
            watched.WaitForExit();
        }
        catch (ArgumentException)
        {
            // The proxy process exited before this watchdog obtained its handle.
        }

        // A normal exit restores the snapshot in its finally block before the
        // process handle signals. A short grace period also avoids competing
        // with that ordinary cleanup on slower disks.
        Thread.Sleep(750);
        using var recoveryLease = ProxySessionLease.TryAcquire();
        if (recoveryLease == null) {
            Log("Proxy watchdog left the active replacement session unchanged.");
            return 0;
        }
        TryRestoreProxy();
        TryDeleteReadyMarker();
        Log("Proxy watchdog verified Windows networking after helper exit.");
        return 0;
    }
    catch (Exception ex)
    {
        Log("Proxy watchdog recovery error: " + ex.Message);
        return 1;
    }
}

Process StartCrashWatchdog()
{
    var executable = Environment.ProcessPath;
    if (string.IsNullOrWhiteSpace(executable) || !File.Exists(executable))
        throw new InvalidOperationException("The proxy crash watchdog could not locate this helper.");

    var startInfo = new ProcessStartInfo
    {
        FileName = executable,
        UseShellExecute = false,
        CreateNoWindow = true,
        WindowStyle = ProcessWindowStyle.Hidden
    };
    startInfo.ArgumentList.Add("watch");
    startInfo.ArgumentList.Add(Environment.ProcessId.ToString());
    return Process.Start(startInfo)
        ?? throw new InvalidOperationException("The proxy crash watchdog could not start.");
}

if (args.Length == 2
    && args[0].Equals("watch", StringComparison.OrdinalIgnoreCase)
    && int.TryParse(args[1], out var watchedProcessId))
    return WatchAndRecover(watchedProcessId);

if (args.Length == 1 && args[0].Equals("cleanup", StringComparison.OrdinalIgnoreCase)) {
    using var stop = new EventWaitHandle(false, EventResetMode.ManualReset, ProxySessionLease.StopName);
    using var cleanupLease = ProxySessionLease.TryAcquire();
    if (cleanupLease == null) {
        // Request normal shutdown instead of restoring Windows settings out
        // from under a still-running helper. Its finally owns restoration.
        stop.Set();
        using var stoppedLease = ProxySessionLease.TryAcquire(timeoutMs: 15000);
        return stoppedLease == null ? 1 : 0;
    }
    try { NameSpoofingProxy.StopSilently(); }
    finally { TryRestoreProxy(); TryDeleteReadyMarker(); }
    return 0;
}
bool legacyRun = args.Length == 3 && args[0].Equals("run", StringComparison.OrdinalIgnoreCase);
int parentProcessId = 0;
bool inProcessRun = args.Length == 3 && args[2].Equals("in-process", StringComparison.OrdinalIgnoreCase);
bool configRun = (args.Length == 2 || inProcessRun) && args[0].Equals("run-config", StringComparison.OrdinalIgnoreCase)
    && int.TryParse(args[1], out parentProcessId);
if (!legacyRun && !configRun) {
    Console.Error.WriteLine("Usage: run-config <RocketSwap process id> [in-process] | cleanup");
    return 2;
}

string? configuredAccountId = legacyRun ? args[1] : null;
string? configuredDisplayName = legacyRun ? args[2] : null;
string nameConfigPath = Path.Combine(
    Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
    "RocketSwapRS", "name-spoof.tsv");
DateTime lastNameConfigWriteUtc = DateTime.MinValue;
bool TryReadNameConfig(out string? accountId, out string? displayName, out DateTime writeUtc)
{
    accountId = null;
    displayName = null;
    writeUtc = DateTime.MinValue;
    try
    {
        if (!File.Exists(nameConfigPath)) return false;
        writeUtc = File.GetLastWriteTimeUtc(nameConfigPath);
        string[] fields = File.ReadAllText(nameConfigPath).Split('\t', 3);
        if (fields.Length == 3 && fields[0] == "1")
        {
            accountId = fields[1];
            displayName = fields[2];
        }
        return true;
    }
    catch (IOException) { return false; }
    catch (UnauthorizedAccessException) { return false; }
}
if (configRun)
{
    TryReadNameConfig(out configuredAccountId, out configuredDisplayName, out lastNameConfigWriteUtc);
}
string fakeFriendsConfig = Path.Combine(
    Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
    "RocketSwapRS", "fake-friends.json");
var configuredFakeFriends = FakeFriendsRules.Load(fakeFriendsConfig);

bool IsRocketSwapRunning()
{
    if (!configRun) return true;
    try
    {
        using Process parent = Process.GetProcessById(parentProcessId);
        return !parent.HasExited;
    }
    catch (ArgumentException)
    {
        return false;
    }
}

// A second launch used to overwrite the original Windows proxy snapshot with
// RocketSwap's own proxy values.  That made cleanup restore the broken state.
using var instanceLease = ProxySessionLease.TryAcquire();
if (instanceLease == null) {
    Log("A name-spoof proxy is already active; duplicate launch ignored.");
    return 0;
}
using var stopRequested = new EventWaitHandle(false, EventResetMode.ManualReset, ProxySessionLease.StopName);
stopRequested.Reset();

bool proxyStarted = false, ready = false;
try {
    NameProxyStatus.Begin(data);
    Log("Name helper v2 starting; interactive certificate deletion is disabled.");
    // Preserve the first snapshot for the entire proxy session.
    if (!File.Exists(snapshotPath))
        File.WriteAllText(snapshotPath, JsonSerializer.Serialize(SnapshotProxy()));
    // Use a second instance of this same executable as a minimal watchdog. An
    // in-process finally block cannot run after an unexpected helper crash, so
    // the watchdog owns the last-resort restoration of the exact snapshot.
    using var crashWatchdog = inProcessRun ? null : StartCrashWatchdog();
    Log(inProcessRun ? "Proxy hosted inside RocketSwap.exe." : "Proxy crash watchdog started.");
    NameSpoofingProxy.Arm(configuredAccountId, configuredDisplayName, configuredFakeFriends);
    Log("Local Epic display rules armed; preparing launch-scoped proxy.");
    if (!NameSpoofingProxy.StartArmedForLauncher()) throw new InvalidOperationException("No local display rules were armed.");
    proxyStarted = true;
    SetRocketSwapProxy();
    NameProxyStatus.Routing(RocketSwapProxyIsActive());
    File.WriteAllText(readyPath, DateTime.UtcNow.ToString("O"));
    ready = true;
    Log("Scoped Epic account proxy started.");
    // Launch is transactional in RocketSwap. A launcher that has not produced
    // the game within 90 seconds is treated as failed so the system proxy is
    // restored promptly instead of disrupting the user's internet for minutes.
    var deadline = DateTime.UtcNow.AddSeconds(90);
    while (Process.GetProcessesByName("RocketLeague").Length == 0 && DateTime.UtcNow < deadline) {
        if (stopRequested.WaitOne(0)) return 0;
        if (!IsRocketSwapRunning()) throw new InvalidOperationException("RocketSwap closed before launch completed.");
        Thread.Sleep(500);
    }
    if (Process.GetProcessesByName("RocketLeague").Length == 0)
        throw new TimeoutException("Rocket League did not start within 90 seconds.");

    // The Epic/Steam launch sequence can replace the first RocketLeague.exe
    // process.  Treating that short hand-off as the game exiting used to tear
    // down the proxy (and its certificate) just as the real game was loading.
    // Require a sustained absence before restoring the launch-scoped state.
    DateTime? missingSince = null;
    while (true) {
        if (stopRequested.WaitOne(0)) return 0;
        if (configRun) {
            try {
                if (File.Exists(nameConfigPath)) {
                    DateTime currentWrite = File.GetLastWriteTimeUtc(nameConfigPath);
                    if (currentWrite != lastNameConfigWriteUtc &&
                        TryReadNameConfig(out string? liveId, out string? liveName, out DateTime seenWrite)) {
                        lastNameConfigWriteUtc = seenWrite;
                        NameSpoofingProxy.UpdateLiveIdentity(liveId, liveName);
                    }
                }
            } catch { }
        }
        NameProxyStatus.Routing(RocketSwapProxyIsActive());
        if (Process.GetProcessesByName("RocketLeague").Length > 0) missingSince = null;
        else {
            missingSince ??= DateTime.UtcNow;
            if (DateTime.UtcNow - missingSince >= TimeSpan.FromSeconds(20)) break;
        }
        Thread.Sleep(500);
    }
    return 0;
} catch (Exception ex) {
    // Until it is ready, RocketSwap is waiting and reports the failure itself.
    if (ready) Log("ERROR " + ex.Message);
    NameProxyStatus.Fail(ex);
    return HelperStart.ExitCode(ex);
}
finally {
    // Once the proxy has started, every exit path must disarm it. Leaving a
    // system proxy or trusted interception root behind after a failed launch
    // blocks later launches and is less safe than restoring immediately.
    try { if (proxyStarted) NameSpoofingProxy.DisarmSilently(); }
    finally { TryRestoreProxy(); TryDeleteReadyMarker(); NameProxyStatus.End(); }
}

internal static class ProxyWinInet
{
    internal const int Refresh = 37;
    internal const int SettingsChanged = 39;

    [DllImport("wininet.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    internal static extern bool InternetSetOption(
        IntPtr internetHandle, int option, IntPtr buffer, int bufferLength);
}
