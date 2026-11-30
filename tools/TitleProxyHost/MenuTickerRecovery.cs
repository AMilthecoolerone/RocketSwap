using System.Diagnostics;
using System.Security.Cryptography;
using System.Text;
using Rocket_Swap;

namespace RocketSwap;

internal static class MenuTickerRecovery
{
    internal const string OriginalHash = "7586ff859040eb3e9008351a825bc72381fd07f8a79cc68370c59b68c7684118";
    internal const string TickerHash = "298886c1ad79cfcf3d8abf4c78a80dae419dffd15c1aa76c7a0b82f7b8990bb9";
    internal const string CurrentOriginalHash = "10f4abf4fdecddbee84a8076727932bbcf0b9b626baba04947c62fa67c14c95c";
    internal const string CurrentTickerHash = "9cdb6ae3e740e0a7e7b9073c9deb7b029cb19e4c0b7f8b8c7d8e9feb50b0cfb5";
    internal const string UpdatedOriginalHash = "5a636b32161918571b4a46111b995ad3d50fcd6a41c4c8ace89d97f307c1bdf1";
    internal const string UpdatedTickerHash = "daa5cd5d3fbb823be0104ab8517347c90c310b0e94f46a3c849e3e351be99356";
    internal const string Update60OriginalHash = "936ffb471c126bcb678836d7a76136d0b6041a8eecd6376371b70d008f839382";
    internal const string Update60TickerHash = "34585783ac498de6ac6553d5fe2084959587d5b1d197e67fc5de0781a8647efa";
    internal const string PreviousPresetTickerHash = "ef1cd5246b2500f5e4b3427a3ee4e7210425d4579cd7bd215f1a40aace4db76d";
    internal const string PriorPresetTickerHash = "5fc834bfeb24a94b59bcb72dac8af1b30d1cf790d60f7616ecbbb7f3a4d7fdd8";
    internal const string PreviousCurrentTickerHash = "7de7c515033d57f65cfe2775d69080079c8e281dbce412957e97c6472c59f4e4";
    internal static string BackupPath => Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
        "RocketSwapRS", "MenuTicker", "Backups", "GFxShell_SF.7586ff85.orig.upk");

    internal static string Hash(string path) {
        using var file = File.OpenRead(path);
        return Convert.ToHexString(SHA256.HashData(file)).ToLowerInvariant();
    }
    internal static (string Original, string Ticker) RevisionFor(string liveHash) {
        if (liveHash.Equals(Update60TickerHash, StringComparison.OrdinalIgnoreCase)) return (Update60OriginalHash, Update60TickerHash);
        if (liveHash.Equals(UpdatedTickerHash, StringComparison.OrdinalIgnoreCase)) return (UpdatedOriginalHash, UpdatedTickerHash);
        bool current = new[] { CurrentTickerHash, PreviousPresetTickerHash, PreviousCurrentTickerHash, PriorPresetTickerHash }
            .Any(hash => liveHash.Equals(hash, StringComparison.OrdinalIgnoreCase));
        return current ? (CurrentOriginalHash, liveHash) : (OriginalHash, TickerHash);
    }
    internal static void Restore(string cooked)
    {
        // Season rewards use this same menu package and can restore their
        // session backup after the game exits. Wait for that rollback before
        // removing the ticker, so it cannot be put back a moment later.
        using var rankOwner = new Mutex(false, @"Local\RocketSwapRS.Rank.Owner");
        bool owned = false;
        var clock = Stopwatch.StartNew();
        try {
            while (!owned) {
                GameSessionGuard.RequireClosed();
                try { owned = rankOwner.WaitOne(0); } catch (AbandonedMutexException) { owned = true; }
                if (!owned) {
                    if (clock.Elapsed >= TimeSpan.FromSeconds(15)) throw new IOException("Waiting for the other menu changes to finish restoring.");
                    Thread.Sleep(125);
                }
            }
            string live = Path.Combine(cooked, "GFxShell_SF.upk");
            string liveHash = File.Exists(live) ? Hash(live) : "";
            var (originalHash, tickerHash) = RevisionFor(liveHash);
            string backup = Path.Combine(Path.GetDirectoryName(BackupPath)!, "GFxShell_SF." + originalHash[..8] + ".orig.upk");
            RestoreVerified(cooked, backup, originalHash, tickerHash, GameSessionGuard.RequireClosed);
        } finally { if (owned) rankOwner.ReleaseMutex(); }
    }

    // Shared by the real restore and fixtures; only exact owned content can be
    // replaced, and an update or another tool's edits are never overwritten.
    internal static void RestoreVerified(string cooked, string backup, string originalHash, string tickerHash, Action requireClosed)
    {
        requireClosed();
        var directory = new DirectoryInfo(Path.GetFullPath(cooked));
        if (!directory.Name.Equals("CookedPCConsole", StringComparison.OrdinalIgnoreCase) ||
            directory.Parent?.Name.Equals("TAGame", StringComparison.OrdinalIgnoreCase) != true)
            throw new InvalidDataException("The game menu folder is invalid.");
        string live = Path.Combine(directory.FullName, "GFxShell_SF.upk");
        if (!File.Exists(live)) return;
        if ((File.GetAttributes(live) & FileAttributes.ReparsePoint) != 0)
            throw new IOException("The menu file is redirected; restoration was skipped.");
        if (!Hash(live).Equals(tickerHash, StringComparison.OrdinalIgnoreCase)) return;
        if (!File.Exists(backup) || (File.GetAttributes(backup) & FileAttributes.ReparsePoint) != 0 ||
            !Hash(backup).Equals(originalHash, StringComparison.OrdinalIgnoreCase))
            throw new IOException("The verified original menu backup is unavailable. Verify Rocket League's files in your launcher.");
        string stage = Path.Combine(directory.FullName, "GFxShell_SF.rocketswap-ticker-restore-" + Guid.NewGuid().ToString("N") + ".tmp");
        try {
            File.Copy(backup, stage);
            if (!Hash(stage).Equals(originalHash, StringComparison.OrdinalIgnoreCase)) throw new IOException("Menu recovery staging failed verification.");
            requireClosed();
            if (!Hash(live).Equals(tickerHash, StringComparison.OrdinalIgnoreCase))
                throw new IOException("The game menu changed during recovery; it was preserved.");
            File.Move(stage, live, overwrite: true);
            if (!Hash(live).Equals(originalHash, StringComparison.OrdinalIgnoreCase)) throw new IOException("The restored menu failed verification.");
        } finally { if (File.Exists(stage)) File.Delete(stage); }
    }

    internal static bool ShouldRestore(bool running, bool parentAlive, bool sawGame, TimeSpan elapsed, TimeSpan? lastRunning = null) =>
        !running && (!lastRunning.HasValue || elapsed - lastRunning.Value >= TimeSpan.FromSeconds(10)) &&
        (sawGame || !parentAlive || elapsed >= TimeSpan.FromMinutes(2));

    internal static void Watch(int parentId, string cooked, string readyEvent)
    {
        string key = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(Path.GetFullPath(cooked).ToUpperInvariant())));
        using var mutex = new Mutex(true, @"Local\RocketSwapRS.MenuTickerRecovery." + key, out bool owns);
        using var ready = EventWaitHandle.OpenExisting(readyEvent);
        // An existing watcher for this installation also covers the next exit.
        if (!owns) { ready.Set(); return; }
        Process? parent = null;
        try { parent = Process.GetProcessById(parentId); } catch (ArgumentException) { }
        try {
            ready.Set();
            var clock = Stopwatch.StartNew(); bool sawGame = false; TimeSpan? lastRunning = null;
            while (true) {
                bool running = GameSessionGuard.IsRunning(); sawGame |= running;
                if (running) lastRunning = clock.Elapsed;
                bool parentAlive;
                try { parentAlive = parent != null && !parent.HasExited; } catch { parentAlive = true; }
                if (ShouldRestore(running, parentAlive, sawGame, clock.Elapsed, lastRunning)) {
                    // A short retry covers file handles being released after exit.
                    for (int attempt = 0; attempt < 40; ++attempt) {
                        if (GameSessionGuard.IsRunning()) { sawGame = true; break; }
                        try { Restore(cooked); return; }
                        catch (IOException) when (attempt < 39) { Thread.Sleep(250); }
                        catch (InvalidOperationException) when (GameSessionGuard.IsRunning()) { sawGame = true; break; }
                    }
                }
                Thread.Sleep(125);
            }
        } finally { parent?.Dispose(); }
    }
}
