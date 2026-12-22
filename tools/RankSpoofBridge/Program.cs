using System.Diagnostics;

bool restoring = (args.Length == 2 || args.Length == 3) && args[0].Equals("restore", StringComparison.OrdinalIgnoreCase);
string restoreScope = restoring && args.Length == 3 ? args[2] : "all";
if (restoring && restoreScope != "all" && restoreScope != "season" &&
    !new[] {"10","11","13","38","28","27","30","29"}.Contains(restoreScope)) return 2;
if (!restoring && ((args.Length < 5 || args.Length > 8) || !args[0].Equals("run", StringComparison.OrdinalIgnoreCase))) {
    Console.Error.WriteLine("Usage: run <cooked> <playlist> <tier> <mmr>"); return 2;
}
var cooked = Path.GetFullPath(args[1]);
int rewardLevel = -1;
if (!restoring && args.Length >= 6 && (!int.TryParse(args[5], out rewardLevel) || rewardLevel < -1 || rewardLevel > 8)) return 2;
bool rankEnabled = args.Length < 7 || args[6] == "1";
int rewardWins = -1;
if (!restoring && args.Length >= 8 && (!int.TryParse(args[7], out rewardWins) || rewardWins < -1 || rewardWins > 10)) return 2;
if (!File.Exists(Path.Combine(cooked, "GFX_PlayMenuV4_SF.upk"))) { Console.Error.WriteLine("Invalid CookedPCConsole folder."); return 2; }
var root = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "RocketSwapRS", "RankSpoofing");
var stage = Path.Combine(root, "Staged"); var backup = Path.Combine(root, "Backups"); var ready = Path.Combine(root, "ready");
Directory.CreateDirectory(stage); Directory.CreateDirectory(backup);
var reward = new RewardSession(root, cooked);
bool GameRunning() {
    var processes = Process.GetProcessesByName("RocketLeague");
    bool running = processes.Length != 0;
    foreach (var process in processes) process.Dispose();
    return running;
}
void RestoreFile() {
    var original = Path.Combine(backup, "GFX_PlayMenuV4_SF.upk.orig");
    var live = Path.Combine(cooked, "GFX_PlayMenuV4_SF.upk");
    RankFiles.Restore(original, live);
}
using var cancel = new EventWaitHandle(false, EventResetMode.ManualReset, @"Local\RocketSwapRS.Rank.Cancel");
using var owner = new Mutex(false, @"Local\RocketSwapRS.Rank.Owner");
if (GameRunning()) return 4;
if (restoring) cancel.Set();
bool acquired;
try { acquired = owner.WaitOne(restoring ? 15000 : 0); }
catch (AbandonedMutexException) { acquired = true; }
if (!acquired) return 5;
// The mutex handle remains owned for this process's lifetime, including rollback.
if (restoring) {
    try {
        if (GameRunning()) return 4;
        if (restoreScope == "season") { reward.Restore(); RestoreSelection.Save(root, restoreScope); return 0; }
        if (restoreScope == "all") reward.Restore();
        var originalBackup = Path.Combine(backup, "GFX_PlayMenuV4_SF.upk.orig");
        if (File.Exists(originalBackup)) { RestoreFile(); File.Delete(originalBackup); }
        else if (File.Exists(ready)) return 3;
        RestoreSelection.Save(root, restoreScope); File.Delete(ready); return 0;
    } catch { RocketSwap.PublicErrors.Report("Rank"); return 1; }
    finally { owner.ReleaseMutex(); }
}
cancel.Reset();
bool hadPendingSession = File.Exists(ready);
File.Delete(ready);
var engine = Path.Combine(AppContext.BaseDirectory, "backend", "rank_spoof.exe");
void Log(string message) { RocketSwap.PublicErrors.FromStatus("Rank", message); }
int Run(string command, string? executable = null) {
    executable ??= engine;
    if (!File.Exists(executable)) throw new FileNotFoundException("The bundled rank renderer is missing.");
    var start = new ProcessStartInfo(executable, command) { UseShellExecute = false, CreateNoWindow = true, WorkingDirectory = Path.GetDirectoryName(executable)!, RedirectStandardOutput = true, RedirectStandardError = true };
    start.Environment["ROCKETSWAP_RANK_BACKUP_DIR"] = backup;
    using var process = Process.Start(start) ?? throw new InvalidOperationException("Rank renderer could not start.");
    // Drain both redirected streams concurrently. Reading them one after the
    // other can deadlock when the renderer fills the pipe we are not currently
    // draining, leaving RocketSwap on "Preparing" forever.
    Task<string> stdoutTask = process.StandardOutput.ReadToEndAsync();
    Task<string> stderrTask = process.StandardError.ReadToEndAsync();
    process.WaitForExit();
    Task.WaitAll(stdoutTask, stderrTask);
    string stdout = stdoutTask.Result; string stderr = stderrTask.Result;
    if (process.ExitCode != 0) Log($"Renderer exited with code {process.ExitCode}. {stderr.Trim()} {stdout.Trim()}".Trim());
    return process.ExitCode;
}
bool applied = false;
try {
    reward.Restore();
    Log($"Preparing playlist {args[2]}, tier {args[3]}, MMR {args[4]}.");
    var quotedCooked = $"\"{cooked}\""; var quotedStage = $"\"{stage}\"";
    if (rankEnabled && Run($"apply --cooked {quotedCooked} --output-dir {quotedStage} --playlist-id {args[2]} --rank-tier {args[3]} --mmr {args[4]}") != 0) return 1;
    if (cancel.WaitOne(0) || GameRunning()) return 1;
    if (rewardLevel >= 0 || rewardWins >= 0) {
        var rewardEngine = Path.Combine(AppContext.BaseDirectory, "reward", "reward_level.exe");
        var shell = Path.Combine(cooked, "GFxShell_SF.upk");
        var rewardOutput = Path.Combine(stage, "GFxShell_SF.upk");
        var keys = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "custom-textures", "keys.txt"));
        var winsArgument = rewardWins >= 0 ? $" --wins {rewardWins}" : "";
        if (Run($"--input \"{shell}\" --output \"{rewardOutput}\" --keys \"{keys}\" --level {rewardLevel}" + winsArgument, rewardEngine) != 0) return 1;
        if (cancel.WaitOne(0) || GameRunning()) return 1;
        reward.Apply(rewardOutput);
    }
    var live = Path.Combine(cooked, "GFX_PlayMenuV4_SF.upk"); var original = Path.Combine(backup, "GFX_PlayMenuV4_SF.upk.orig");
    var prepared = Path.Combine(stage, "GFX_PlayMenuV4_SF.upk");
    if (rankEnabled) {
        if (!hadPendingSession || !File.Exists(original)) File.Copy(live, original, true);
        File.WriteAllText(ready, DateTime.UtcNow.ToString("O"));
        applied = true;
        File.Copy(prepared, live, true);
    } else {
        File.WriteAllText(ready, DateTime.UtcNow.ToString("O"));
    }
    var deadline = DateTime.UtcNow.AddMinutes(2);
    while (!GameRunning() && DateTime.UtcNow < deadline && !cancel.WaitOne(500)) { }
    while (GameRunning()) Thread.Sleep(1000);
    return 0;
} catch (Exception ex) {
    Log("ERROR " + ex.Message);
    return 1;
} finally {
    try { reward.Restore(); }
    catch { RocketSwap.PublicErrors.Report("Rank"); }
    try { if (applied) { RestoreFile(); File.Delete(Path.Combine(backup, "GFX_PlayMenuV4_SF.upk.orig")); } }
    catch { RocketSwap.PublicErrors.Report("Rank"); Environment.ExitCode = 1; }
    finally { File.Delete(ready); owner.ReleaseMutex(); }
}
