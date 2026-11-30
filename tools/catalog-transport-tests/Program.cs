using System.Net.Http;
using System.Net.Sockets;
using System.Security.Authentication;
using Rocket_Swap;

void Check(bool ok, string message) { if (!ok) throw new Exception(message); }
Exception Reset() => new IOException("transport closed", new SocketException((int)SocketError.ConnectionReset));
int calls = 0;
var result = await CatalogTransportPolicy.ReadAsync(true, () => {
    if (++calls == 1) throw new HttpRequestException("catalog receive failed", Reset());
    return Task.FromResult("signed catalog");
}, CancellationToken.None);
Check(result == "signed catalog" && calls == 2, "Read-only reset was not recovered");
foreach (bool retry in new[] { false, true }) {
    calls = 0;
    try {
        await CatalogTransportPolicy.ReadAsync<string>(retry, () => { calls++; throw Reset(); }, CancellationToken.None);
        throw new Exception("Persistent failure reported success");
    } catch (IOException) { Check(calls == (retry ? 2 : 1), "Incorrect retry limit / side-effecting request repeated"); }
}
calls = 0;
try {
    await CatalogTransportPolicy.ReadAsync<string>(true, () => { calls++; throw new AuthenticationException("untrusted"); }, CancellationToken.None);
    throw new Exception("Untrusted response reported success");
} catch (AuthenticationException) { Check(calls == 1, "Authentication failure retried"); }
using (var cancellation = new CancellationTokenSource()) {
    calls = 0;
    try {
        await CatalogTransportPolicy.ReadAsync<string>(true, () => { calls++; cancellation.Cancel(); throw Reset(); }, cancellation.Token);
        throw new Exception("Cancelled failure reported success");
    } catch (IOException) { Check(calls == 1, "Cancelled request retried"); }
}
Check(CatalogTransportPolicy.IsClientDisconnect(Reset(), CatalogRequestStage.ReadingLocalRequest), "Closed game read was treated as engine failure");
Check(CatalogTransportPolicy.IsClientDisconnect(Reset(), CatalogRequestStage.WritingLocalResponse), "Closed game write was treated as engine failure");
Check(!CatalogTransportPolicy.IsClientDisconnect(Reset(), CatalogRequestStage.Upstream), "Upstream reset was silently discarded");
Check(!CatalogTransportPolicy.IsClientDisconnect(Reset(), CatalogRequestStage.Handshake), "TLS reset was discarded");
Check(!CatalogTransportPolicy.IsClientDisconnect(new AuthenticationException("untrusted", Reset()), CatalogRequestStage.ReadingLocalRequest), "Authentication failure was hidden");
Check(!CatalogTransportPolicy.IsClientDisconnect(new IOException("disk error"), CatalogRequestStage.WritingLocalResponse), "Unrelated IO error was hidden");
Console.WriteLine("PASS: catalog GET reconnect, one-retry limit, no POST/RPC replay, authentication/cancellation preservation, local disconnect versus upstream failure classification.");
