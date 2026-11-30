using System.Net.Sockets;

namespace Rocket_Swap;

internal enum CatalogRequestStage { Handshake, ReadingLocalRequest, Upstream, WritingLocalResponse }

internal static class CatalogTransportPolicy
{
    internal static bool IsConnectionReset(Exception error) {
        for (Exception? current = error; current != null; current = current.InnerException)
            if (current is SocketException socket && socket.SocketErrorCode is
                SocketError.ConnectionReset or SocketError.ConnectionAborted or SocketError.NetworkReset)
                return true;
        return false;
    }

    internal static bool IsClientDisconnect(Exception error, CatalogRequestStage stage) =>
        (stage is CatalogRequestStage.ReadingLocalRequest or CatalogRequestStage.WritingLocalResponse) &&
        (error is IOException or SocketException) && IsConnectionReset(error);

    internal static async Task<T> ReadAsync<T>(bool retryAllowed, Func<Task<T>> read, CancellationToken cancellation)
    {
        try { return await read().ConfigureAwait(false); }
        catch (Exception ex) when (retryAllowed && !cancellation.IsCancellationRequested && IsConnectionReset(ex)) {
            // Only a read-only catalog fetch can be repeated. The caller
            // constructs a fresh request and disposes an incomplete response.
            await Task.Delay(150, cancellation).ConfigureAwait(false);
            return await read().ConfigureAwait(false);
        }
    }
}
