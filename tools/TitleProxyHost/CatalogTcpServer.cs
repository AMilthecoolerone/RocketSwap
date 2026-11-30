using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;

namespace Rocket_Swap;

// Reserve the actual listener before changing shared hosts/certificate state.
// Each session owns its own socket, cancellation token and accepted clients.
internal sealed class CatalogTcpServer : IDisposable
{
    private readonly object gate = new();
    private readonly TcpListener listener;
    private readonly CancellationTokenSource cancellation = new();
    private readonly HashSet<TcpClient> clients = new();
    private bool started, disposed, shutdownComplete, loopFinished = true;
    internal Task Completion { get; private set; } = Task.CompletedTask;
    internal IPEndPoint EndPoint => (IPEndPoint)listener.LocalEndpoint;

    internal CatalogTcpServer(int port)
    {
        try { listener = Bind(port); }
        catch { cancellation.Dispose(); throw; }
    }

    private static TcpListener Bind(int port)
    {
        for (int attempt = 0; ; attempt++)
        {
            var candidate = new TcpListener(IPAddress.Loopback, port);
            candidate.Server.ExclusiveAddressUse = true;
            try { candidate.Start(32); return candidate; }
            catch (SocketException ex)
            {
                candidate.Stop();
                bool? occupied = ListenerPresent(port);
                // A previous session's accepted sockets can briefly retain the
                // port. Retry only when there is no actual listening service.
                if (occupied == false && attempt < 9 &&
                    ex.SocketErrorCode is SocketError.AddressAlreadyInUse or SocketError.AccessDenied)
                {
                    Thread.Sleep(100);
                    continue;
                }
                throw PortFailure(port, ex, occupied);
            }
            catch { candidate.Stop(); throw; }
        }
    }

    private static bool? ListenerPresent(int port)
    {
        try {
            return IPGlobalProperties.GetIPGlobalProperties().GetActiveTcpListeners().Any(endpoint =>
                endpoint.Port == port && (endpoint.Address.Equals(IPAddress.Loopback) ||
                    endpoint.Address.Equals(IPAddress.Any) || endpoint.Address.Equals(IPAddress.IPv6Any)));
        } catch { return null; } // A failed query never proves that a port is free.
    }

    internal static Exception PortFailure(int port, SocketException error, bool? occupied)
    {
        string detail = $"SocketError={error.SocketErrorCode}, NativeError={error.NativeErrorCode}";
        if (occupied == true)
            return new InvalidOperationException($"Local port {port} is already in use by a listening service ({detail}).", error);
        if (error.SocketErrorCode == SocketError.AccessDenied)
            return new UnauthorizedAccessException($"Windows blocked the required local port {port} ({detail}).", error);
        return new InvalidOperationException($"Local port {port} could not be opened ({detail}, listenerDetected={occupied?.ToString() ?? "unknown"}).", error);
    }

    internal void Start(Func<TcpClient, CancellationToken, Task> handle, Action<Exception> report)
    {
        lock (gate)
        {
            ObjectDisposedException.ThrowIf(disposed, this);
            if (started) throw new InvalidOperationException("The catalog listener already started.");
            started = true;
            loopFinished = false;
            Completion = AcceptAsync(handle, report);
        }
    }

    private async Task AcceptAsync(Func<TcpClient, CancellationToken, Task> handle, Action<Exception> report)
    {
        var token = cancellation.Token;
        try
        {
            while (!token.IsCancellationRequested)
            {
                var client = await listener.AcceptTcpClientAsync(token).ConfigureAwait(false);
                lock (gate)
                {
                    if (disposed) { client.Dispose(); return; }
                    clients.Add(client);
                }
                _ = HandleAsync(client, token, handle, report);
            }
        }
        catch (Exception ex) when (token.IsCancellationRequested &&
            ex is OperationCanceledException or ObjectDisposedException or SocketException) { }
        catch (Exception ex) { report(ex); }
        finally { lock (gate) { loopFinished = true; ReleaseCancellation(); } }
    }

    private async Task HandleAsync(TcpClient client, CancellationToken token,
        Func<TcpClient, CancellationToken, Task> handle, Action<Exception> report)
    {
        try { await handle(client, token).ConfigureAwait(false); }
        catch (Exception ex) { if (!token.IsCancellationRequested) report(ex); }
        finally
        {
            client.Dispose();
            lock (gate) { clients.Remove(client); ReleaseCancellation(); }
        }
    }

    private void ReleaseCancellation()
    {
        if (shutdownComplete && loopFinished && clients.Count == 0) cancellation.Dispose();
    }

    public void Dispose()
    {
        TcpClient[] accepted;
        lock (gate)
        {
            if (disposed) return;
            disposed = true;
            accepted = clients.ToArray();
        }
        try { cancellation.Cancel(); }
        finally
        {
            listener.Stop();
            // Stop() alone leaves accepted sockets alive, including clients
            // stalled before/during TLS. Close them before the next startup.
            foreach (var client in accepted) client.Dispose();
            lock (gate) { shutdownComplete = true; ReleaseCancellation(); }
        }
    }
}
