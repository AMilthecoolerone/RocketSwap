using System.Diagnostics;

namespace Rocket_Swap;

internal static class GameSessionGuard
{
    // A failed process query is not evidence that the game has exited.
    internal static bool IsRunning()
    {
        try
        {
            var processes = Process.GetProcessesByName("RocketLeague");
            try { return processes.Length != 0; }
            finally { foreach (var process in processes) process.Dispose(); }
        }
        catch { return true; }
    }

    // The 20-second default covers a game that is restarting or still being
    // launched. Callers that know the game never ran can pass a shorter grace.
    internal static void WaitUntilClosed(Action? onPoll = null, TimeSpan? grace = null)
    {
        var clock = Stopwatch.StartNew();
        TimeSpan? missingSince = null;
        while (!ClosedForGracePeriod(IsRunning(), clock.Elapsed, ref missingSince, grace))
        {
            onPoll?.Invoke();
            Thread.Sleep(250);
        }
    }

    internal static bool ClosedForGracePeriod(bool running, TimeSpan now, ref TimeSpan? missingSince, TimeSpan? grace = null)
    {
        if (running) { missingSince = null; return false; }
        missingSince ??= now;
        return now - missingSince.Value >= (grace ?? TimeSpan.FromSeconds(20));
    }

    internal static void RequireClosed()
    {
        if (IsRunning()) throw new InvalidOperationException("Proxy cleanup is deferred until Rocket League has closed.");
    }
}
