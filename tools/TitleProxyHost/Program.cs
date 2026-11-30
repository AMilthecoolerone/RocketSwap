using Newtonsoft.Json;
using Rocket_Swap;
using System.Diagnostics;

string swapFile = args.Length > 0 ? args[0] : "";
void Log(string message, bool error = false) { if (error) RocketSwap.PublicErrors.Report("Titles"); }
try {
    if (args.Length == 2 && args[0] == "restore-menu") {
        try {
            RocketSwap.MenuTickerRecovery.Restore(args[1]);
            Console.WriteLine(JsonConvert.SerializeObject(new { success = true }));
        } catch (Exception ex) {
            Console.WriteLine(JsonConvert.SerializeObject(new { success = false, error = ex.Message }));
        }
        return 0;
    }
    if (args.Length == 4 && args[0] == "watch-menu" && int.TryParse(args[1], out int menuParent)) {
        try { RocketSwap.MenuTickerRecovery.Watch(menuParent, args[2], args[3]); }
        catch { RocketSwap.PublicErrors.Report("Banner"); return 1; }
        return 0;
    }
    if (args.Length == 2 && args[0].Equals("watch", StringComparison.OrdinalIgnoreCase) &&
        int.TryParse(args[1], out var parentProcessId)) {
        using var watchMutex = new Mutex(true,
            @"Local\RocketSwapRS.TitleProxyCleanupWatchdog." + parentProcessId,
            out var ownsWatch);
        if (!ownsWatch) return 0;
        // Remember whether Rocket League ran while RocketSwap was open. If it
        // never did, there is no game session to wait out after RocketSwap
        // closes, and a 20-second wait only keeps this helper's files open
        // (the 2.6.2 update helper gave up after exactly 20 seconds because of it).
        bool sawGame = false;
        try {
            using var parent = Process.GetProcessById(parentProcessId);
            while (!parent.WaitForExit(1000)) sawGame |= GameSessionGuard.IsRunning();
        } catch (ArgumentException) {
            // RocketSwap exited before the watchdog obtained its process handle;
            // the session history is unknown, so keep the full grace period.
            sawGame = true;
        }
        // A crash kills the in-process HTTPS listener. Release only RocketSwap's
        // orphaned hosts redirect immediately, so the game is not sent to a dead
        // loopback port. Leave certificate cleanup until the game has closed.
        Thread.Sleep(750);
        bool redirectReleased = false;
        DateTime nextAttempt = DateTime.MinValue;
        sawGame |= GameSessionGuard.IsRunning();
        GameSessionGuard.WaitUntilClosed(grace: sawGame ? null : TimeSpan.FromSeconds(5), onPoll: () => {
            if (redirectReleased || DateTime.UtcNow < nextAttempt) return;
            nextAttempt = DateTime.UtcNow.AddSeconds(1);
            try { redirectReleased = TitleCatalogProxy.ReleaseOrphanedRedirect(); }
            catch { /* Retry while the game is running; normal cleanup follows exit. */ }
        });
        TitleCatalogProxy.StopSilently();
        TitleCatalogProxy.CleanupStale();
        return 0;
    }
    if (swapFile.Equals("cleanup", StringComparison.OrdinalIgnoreCase)) {
        TitleCatalogProxy.CleanupStale();
        Log("Stale title proxy hosts and certificate state cleaned.");
        return 0;
    }
    using var instanceMutex = new Mutex(true, @"Local\RocketSwapRS.TitleProxyHost", out var ownsInstance);
    if (!ownsInstance) {
        Log("A title proxy is already active; duplicate launch ignored.");
        return 0;
    }
    if (!File.Exists(swapFile)) throw new FileNotFoundException("The prepared title swap file is missing.", swapFile);
    var config = CatalogProxyConfig.Parse(File.ReadAllText(swapFile));
    if (!config.HasChanges) throw new InvalidDataException("No catalog changes were prepared.");
    TitleCatalogProxy.CleanupStale();
    TitleCatalogProxy.Start(config, Log);
    Log($"Catalog proxy ready with {config.Titles.Count} title swap(s). Waiting for Rocket League.");
    DateTime deadline = DateTime.UtcNow.AddMinutes(2);
    while (Process.GetProcessesByName("RocketLeague").Length == 0 && DateTime.UtcNow < deadline) Thread.Sleep(500);
    while (Process.GetProcessesByName("RocketLeague").Length > 0) Thread.Sleep(1000);
    TitleCatalogProxy.Stop(Log);
    return 0;
} catch (Exception ex) { Log(ex.Message, true); try { TitleCatalogProxy.StopSilently(); } catch { } return 1; }
