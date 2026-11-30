using System.Net;
using System.Net.Sockets;
using Rocket_Swap;

static void Check(bool ok, string message) { if (!ok) throw new Exception(message); }
var errors = new System.Collections.Concurrent.ConcurrentQueue<Exception>();
void Report(Exception error) => errors.Enqueue(error);

// Reserving a port must preserve another listening service, including wildcard
// listeners, and retain the original Windows socket error for private diagnostics.
foreach (var address in new[] { IPAddress.Loopback, IPAddress.Any })
{
    var other = new TcpListener(address, 0);
    other.Server.ExclusiveAddressUse = true;
    other.Start();
    int port = ((IPEndPoint)other.LocalEndpoint).Port;
    try {
        try { using var duplicate = new CatalogTcpServer(port); throw new Exception("Occupied port was acquired."); }
        catch (InvalidOperationException ex) {
            Check(ex.Message.Contains($"Local port {port}") && ex.InnerException is SocketException,
                "Port failure lost its actual endpoint/socket cause.");
        }
        using var client = new TcpClient();
        await client.ConnectAsync(IPAddress.Loopback, port);
        using var accepted = await other.AcceptTcpClientAsync().WaitAsync(TimeSpan.FromSeconds(3));
    } finally { other.Stop(); }
}

// A live accepted connection can outlive TcpListener.Stop(). Prove our shutdown
// closes it even when a request handler ignores cancellation entirely.
for (int cycle = 0; cycle < 12; cycle++)
{
    var server = new CatalogTcpServer(0);
    int port = server.EndPoint.Port;
    var entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
    var release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
    server.Start(async (client, token) => { entered.SetResult(); await release.Task; }, Report);
    using var connected = new TcpClient();
    await connected.ConnectAsync(IPAddress.Loopback, port);
    await entered.Task.WaitAsync(TimeSpan.FromSeconds(3));
    server.Dispose();
    server.Dispose();
    await server.Completion.WaitAsync(TimeSpan.FromSeconds(3));
    // Send FIN from the peer too, avoiding a synthetic CLOSE_WAIT hold on some
    // Windows versions. No handler completion is needed to release the port.
    connected.Dispose();
    using (var replacement = new CatalogTcpServer(port))
    {
        var received = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        replacement.Start((client, token) => { received.TrySetResult(); return Task.CompletedTask; }, Report);
        using var next = new TcpClient();
        await next.ConnectAsync(IPAddress.Loopback, port);
        await received.Task.WaitAsync(TimeSpan.FromSeconds(3));
    }
    release.SetResult();
}

// The same numeric Windows bind denial can mean an existing exclusive socket
// or an OS restriction. Do not invent another process when no listener exists.
var denied = new SocketException((int)SocketError.AccessDenied);
Check(CatalogTcpServer.PortFailure(443, denied, false) is UnauthorizedAccessException,
    "Windows denial was reported as another proxy.");
Check(CatalogTcpServer.PortFailure(443, denied, true) is InvalidOperationException,
    "An actual listener was reported as a Windows policy denial.");
Check(errors.IsEmpty, "Expected shutdown raised a background failure: " + string.Join("; ", errors));
Console.WriteLine("PASS: occupied/wildcard listeners retained; 12 start/accepted-client/stop/rebind cycles; original socket errors; Windows denial distinguished. No hosts or trust stores used.");
