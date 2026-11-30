namespace Rocket_Swap;

// All start/stop/crash-recovery paths share ownership. A retired watchdog or
// separate cleanup process must never restore a newer session's snapshot.
internal sealed class ProxySessionLease : IDisposable
{
    internal const string Name = @"Local\RocketSwapRS.NameSpoofBridge";
    internal const string StopName = Name + ".Stop";
    private readonly Mutex mutex;
    private ProxySessionLease(Mutex mutex) => this.mutex = mutex;

    internal static ProxySessionLease? TryAcquire(string name = Name, int timeoutMs = 0)
    {
        var mutex = new Mutex(false, name);
        bool acquired;
        try { acquired = mutex.WaitOne(timeoutMs); }
        catch (AbandonedMutexException) { acquired = true; }
        if (acquired) return new ProxySessionLease(mutex);
        mutex.Dispose();
        return null;
    }

    public void Dispose() { mutex.ReleaseMutex(); mutex.Dispose(); }
}
