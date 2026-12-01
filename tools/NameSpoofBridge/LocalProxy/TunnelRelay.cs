using System;
using System.IO;
using System.Net.Sockets;
using System.Threading;
using System.Threading.Tasks;

namespace Rocket_Swap.LocalProxy;

internal static class TunnelRelay
{
    private const int BufferSize = 16384;

    internal static async Task RelayAsync(Stream clientStream, Stream upstreamStream, CancellationToken ct)
    {
        using var linked = CancellationTokenSource.CreateLinkedTokenSource(ct);
        Task clientToUpstream = PumpAsync(clientStream, upstreamStream, linked);
        Task upstreamToClient = PumpAsync(upstreamStream, clientStream, linked);

        try
        {
            await Task.WhenAll(clientToUpstream, upstreamToClient).ConfigureAwait(false);
        }
        catch (OperationCanceledException)
        {
        }
        catch (IOException)
        {
        }
        catch (SocketException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
    }

    private static async Task PumpAsync(Stream source, Stream destination, CancellationTokenSource linked)
    {
        try
        {
            await source.CopyToAsync(destination, BufferSize, linked.Token).ConfigureAwait(false);
            await destination.FlushAsync(linked.Token).ConfigureAwait(false);
            TryShutdownSend(destination);
        }
        catch (OperationCanceledException)
        {
        }
        catch (IOException)
        {
            linked.Cancel();
        }
        catch (SocketException)
        {
            linked.Cancel();
        }
        catch (ObjectDisposedException)
        {
            linked.Cancel();
        }
    }

    private static void TryShutdownSend(Stream stream)
    {
        try
        {
            if (stream is NetworkStream net)
                net.Socket.Shutdown(SocketShutdown.Send);
        }
        catch
        {
        }
    }
}
