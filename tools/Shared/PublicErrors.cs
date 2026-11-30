using System;
using System.Threading;

namespace RocketSwap;
internal static class PublicErrors
{
    // Fixed feature signals only: no payloads, paths, method names or stack traces.
    internal static void Report(string feature)
    {
        if (feature is not ("Titles" or "Name" or "Rank" or "Tracker" or "Banner")) return;
        try { using var signal = EventWaitHandle.OpenExisting(@"Local\RocketSwapRS.Error." + feature); signal.Set(); }
        catch { }
    }
    internal static void FromStatus(string feature, string message)
    {
        if (message.Contains("error", StringComparison.OrdinalIgnoreCase) ||
            message.Contains("fail", StringComparison.OrdinalIgnoreCase) ||
            message.Contains("could not", StringComparison.OrdinalIgnoreCase))
            Report(feature);
    }
}
