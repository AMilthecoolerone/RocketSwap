using System.Diagnostics;
using Rocket_Swap;

if (args.Length > 0) {
    using var lease = ProxySessionLease.TryAcquire(args[1]);
    if (args[0] == "recover") {
        if (lease != null) File.WriteAllText(args[2], "restored");
        return lease == null ? 3 : 0;
    }
    if (lease == null) return 4;
    File.WriteAllText(args[2], "ready");
    if (args[0] == "abandon") Process.GetCurrentProcess().Kill();
    using var stop = new EventWaitHandle(false, EventResetMode.ManualReset, args[1] + ".Stop");
    return stop.WaitOne(15000) ? 0 : 5;
}

string folder = Path.Combine(Path.GetTempPath(), "rs-session-test-" + Guid.NewGuid().ToString("N"));
Directory.CreateDirectory(folder);
string name = @"Local\RocketSwapRS.Test." + Guid.NewGuid().ToString("N"), state = Path.Combine(folder, "state");
Process Start(params string[] arguments) {
    var info = new ProcessStartInfo(Environment.ProcessPath!) { UseShellExecute = false, CreateNoWindow = true };
    foreach (string arg in arguments) info.ArgumentList.Add(arg);
    return Process.Start(info)!;
}
void Check(bool condition, string label) { if (!condition) throw new Exception(label); }
try {
    File.WriteAllText(state, "new-session");
    using (var live = ProxySessionLease.TryAcquire(name)) {
        Check(live != null, "Initial ownership");
        using var oldWatchdog = Start("recover", name, state);
        oldWatchdog.WaitForExit();
        Check(oldWatchdog.ExitCode == 3 && File.ReadAllText(state) == "new-session", "Retired watchdog must preserve active replacement");
    }
    using (var recovery = Start("recover", name, state)) {
        recovery.WaitForExit();
        Check(recovery.ExitCode == 0 && File.ReadAllText(state) == "restored", "Unowned session must recover");
    }
    string ready = Path.Combine(folder, "ready");
    using (var owner = Start("hold", name, ready)) {
        for (int i=0; i<200 && !File.Exists(ready) && !owner.HasExited; ++i) Thread.Sleep(25);
        Check(File.Exists(ready), "Owner became ready");
        Check(ProxySessionLease.TryAcquire(name) == null, "Duplicate startup cannot take ownership");
        using var stop = new EventWaitHandle(false, EventResetMode.ManualReset, name + ".Stop");
        stop.Set();
        using var cleanup = ProxySessionLease.TryAcquire(name, 5000);
        Check(cleanup != null, "Cleanup waits for normal helper shutdown");
        owner.WaitForExit(); Check(owner.ExitCode == 0, "Normal shutdown completed");
    }
    File.Delete(ready);
    // Keep a handle open while the owner dies so this tests abandoned ownership,
    // rather than destruction and recreation of the named Windows mutex.
    using (var retained = new Mutex(false, name)) {
        using var crashed = Start("abandon", name, ready);
        crashed.WaitForExit();
        using var recovery = ProxySessionLease.TryAcquire(name);
        Check(recovery != null, "Abandoned mutex must permit crash recovery");
    }
    Console.WriteLine("PASS: duplicate startup, retired watchdog, normal shutdown, unowned cleanup and abandoned-owner recovery; isolated mutexes and files only.");
    return 0;
} finally { Directory.Delete(folder, true); }
