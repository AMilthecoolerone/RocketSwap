namespace Rocket_Swap;

// The OS releases this handle after a crash. Unlike a Mutex, cleanup can run
// on a different managed thread from the one that started the session.
internal sealed class TitleProxySessionLease : IDisposable
{
    private readonly FileStream stream;
    private TitleProxySessionLease(FileStream stream) => this.stream = stream;

    internal static TitleProxySessionLease? TryAcquire(string directory)
    {
        Directory.CreateDirectory(directory);
        try {
            return new TitleProxySessionLease(new FileStream(
                Path.Combine(directory, "catalog-session.lock"), FileMode.OpenOrCreate,
                FileAccess.ReadWrite, FileShare.None));
        } catch (IOException) {
            // An unavailable lease never authorizes changing shared state.
            return null;
        }
    }

    public void Dispose() => stream.Dispose();
}
