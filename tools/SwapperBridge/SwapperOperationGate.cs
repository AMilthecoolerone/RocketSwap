using System.Security.Cryptography;
using System.Text;

// All app copies and detached cleanup helpers use the same recovery journal.
// Serialize the whole transaction, including its initial recovery reads.
internal sealed class SwapperOperationGate : IDisposable
{
    private readonly Mutex mutex;

    internal SwapperOperationGate(string dataRoot, TimeSpan? timeout = null)
    {
        string identity = Path.GetFullPath(dataRoot).TrimEnd(Path.DirectorySeparatorChar,
            Path.AltDirectorySeparatorChar).ToUpperInvariant();
        string hash = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(identity)));
        mutex = new Mutex(false, "Local\\RocketSwap.ItemRedirect." + hash);
        bool acquired;
        try { acquired = mutex.WaitOne(timeout ?? TimeSpan.FromMinutes(6)); }
        catch (AbandonedMutexException) {
            // Ownership transfers to us. The engine recovers its journal next.
            acquired = true;
        }
        if (!acquired) {
            mutex.Dispose();
            throw new TimeoutException("Another item swap is still being applied or restored. Wait for it to finish, then retry.");
        }
    }

    public void Dispose()
    {
        mutex.ReleaseMutex();
        mutex.Dispose();
    }
}
