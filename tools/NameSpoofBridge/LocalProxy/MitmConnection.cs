using System;
using System.Collections.Generic;
using System.IO;
using System.Net.Security;
using System.Net.Sockets;
using System.Security.Authentication;
using System.Security.Cryptography.X509Certificates;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace Rocket_Swap.LocalProxy;

internal sealed class MitmConnection
{
    private static readonly byte[] ConnectOkResponse =
        Encoding.ASCII.GetBytes("HTTP/1.1 200 Connection Established\r\n\r\n");

    private readonly ProxyServer server;

    internal MitmConnection(ProxyServer server)
    {
        this.server = server;
    }

    internal async Task HandleAsync(
        Stream clientTransport,
        string host,
        int port,
        int? processId,
        string? processName,
        bool bypassGateway,
        CancellationToken ct)
    {
        await clientTransport.WriteAsync(ConnectOkResponse, ct).ConfigureAwait(false);
        await clientTransport.FlushAsync(ct).ConfigureAwait(false);

        X509Certificate2 leafCert = server.CertificateAuthority.GetOrCreateLeafCertificate(host);

        using var clientSsl = new SslStream(clientTransport, leaveInnerStreamOpen: true);
        var serverOptions = new SslServerAuthenticationOptions
        {
            ServerCertificate = leafCert,
            ClientCertificateRequired = false,
            EnabledSslProtocols = SslProtocols.Tls12 | SslProtocols.Tls13,
            CertificateRevocationCheckMode = X509RevocationMode.NoCheck,
            ApplicationProtocols = new List<SslApplicationProtocol>
            {
                SslApplicationProtocol.Http11
            }
        };

        await clientSsl.AuthenticateAsServerAsync(serverOptions, ct).ConfigureAwait(false);

        var clientReader = new BufferedHttpStream(clientSsl);
        TcpClient? upstreamTcp = null;
        SslStream? upstreamSsl = null;
        BufferedHttpStream? upstreamReader = null;

        try
        {
            while (!ct.IsCancellationRequested)
            {
                HttpRequestHead? requestHead = await HttpParser.ReadRequestHeadAsync(clientReader, ct).ConfigureAwait(false);
                if (requestHead == null)
                    break;

                string authority = port == 443 ? host : $"{host}:{port}";
                string originTarget = requestHead.Target;
                string fullUrl = originTarget.StartsWith("https://", StringComparison.OrdinalIgnoreCase)
                    ? originTarget
                    : "https://" + authority + (originTarget.StartsWith("/", StringComparison.Ordinal) ? originTarget : "/" + originTarget);

                var session = new ProxySession
                {
                    Method = requestHead.Method,
                    Host = host,
                    Port = port,
                    FullUrl = fullUrl,
                    IsConnect = false,
                    IsHttps = true,
                    ProcessId = processId,
                    ProcessName = processName,
                    RequestHead = requestHead,
                    BypassGateway = bypassGateway
                };

                server.InvokeBeforeRequest(session);

                // Read any request body if present (buffer small request bodies only if needed for retry,
                // or stream directly once connected).
                bool hasRequestBody = requestHead.IsChunked || (requestHead.TryGetContentLength(out long reqLen) && reqLen > 0);
                byte[]? bufferedRequestBody = null;
                if (hasRequestBody && upstreamSsl != null)
                {
                    // Buffer request body when reusing a keep-alive upstream socket so we can transparently
                    // reconnect once if the server closed the idle connection.
                    using var reqBodyMs = new MemoryStream();
                    await HttpParser.CopyRequestBodyAsync(clientReader, requestHead, reqBodyMs, ct).ConfigureAwait(false);
                    bufferedRequestBody = reqBodyMs.ToArray();
                }

                HttpResponseHead? responseHead = null;
                for (int attempt = 0; attempt < 2; attempt++)
                {
                    bool reused = upstreamSsl != null;
                    if (upstreamSsl == null)
                    {
                        (upstreamTcp, upstreamSsl) = await ConnectUpstreamTlsAsync(host, port, session.BypassGateway, ct).ConfigureAwait(false);
                        upstreamReader = new BufferedHttpStream(upstreamSsl);
                    }

                    try
                    {
                        byte[] headBytes = requestHead.Serialize();
                        await upstreamSsl.WriteAsync(headBytes, ct).ConfigureAwait(false);
                        if (bufferedRequestBody != null)
                            await upstreamSsl.WriteAsync(bufferedRequestBody, ct).ConfigureAwait(false);
                        else if (hasRequestBody)
                            await HttpParser.CopyRequestBodyAsync(clientReader, requestHead, upstreamSsl, ct).ConfigureAwait(false);
                        await upstreamSsl.FlushAsync(ct).ConfigureAwait(false);

                        // Forward any 1xx interim responses (e.g. 100 Continue) until final response.
                        while (true)
                        {
                            responseHead = await HttpParser.ReadResponseHeadAsync(upstreamReader!, ct).ConfigureAwait(false);
                            if (responseHead == null)
                                break;
                            if (responseHead.StatusCode >= 100 && responseHead.StatusCode < 200 && responseHead.StatusCode != 101)
                            {
                                await clientSsl.WriteAsync(responseHead.Serialize(), ct).ConfigureAwait(false);
                                await clientSsl.FlushAsync(ct).ConfigureAwait(false);
                                continue;
                            }
                            break;
                        }

                        if (responseHead != null)
                            break;
                    }
                    catch (IOException) when (reused && attempt == 0 && (!hasRequestBody || bufferedRequestBody != null))
                    {
                    }

                    DisposeUpstream(ref upstreamTcp, ref upstreamSsl, ref upstreamReader);
                    if (!reused)
                        break;
                }

                if (responseHead == null || upstreamReader == null)
                    break;

                if (responseHead.StatusCode == 101)
                {
                    await clientSsl.WriteAsync(responseHead.Serialize(), ct).ConfigureAwait(false);
                    await upstreamReader.DrainBufferedAsync(clientSsl, ct).ConfigureAwait(false);
                    await clientSsl.FlushAsync(ct).ConfigureAwait(false);
                    await clientReader.DrainBufferedAsync(upstreamSsl!, ct).ConfigureAwait(false);
                    await upstreamSsl!.FlushAsync(ct).ConfigureAwait(false);
                    await TunnelRelay.RelayAsync(clientSsl, upstreamSsl!, ct).ConfigureAwait(false);
                    break;
                }

                bool upstreamCloseDelimited;
                if (session.BufferResponse)
                {
                    var (wireBody, transferBody, wasCloseDelimited) = await HttpParser.ReadResponseBodyBufferedAsync(
                        upstreamReader,
                        responseHead,
                        requestHead.Method,
                        ct).ConfigureAwait(false);
                    upstreamCloseDelimited = wasCloseDelimited;

                    session.ResponseHead = responseHead;
                    session.RawResponseWireBody = wireBody;
                    session.ResponseTransferBody = transferBody;

                    server.InvokeBeforeResponse(session);

                    if (session.ResponseRewritten && session.RewrittenResponseHead != null && session.RewrittenResponseBody != null)
                    {
                        await clientSsl.WriteAsync(session.RewrittenResponseHead.Serialize(), ct).ConfigureAwait(false);
                        if (session.RewrittenResponseBody.Length > 0)
                            await clientSsl.WriteAsync(session.RewrittenResponseBody, ct).ConfigureAwait(false);
                    }
                    else
                    {
                        await clientSsl.WriteAsync(responseHead.Serialize(), ct).ConfigureAwait(false);
                        if (wireBody.Length > 0)
                            await clientSsl.WriteAsync(wireBody, ct).ConfigureAwait(false);
                    }
                }
                else
                {
                    await clientSsl.WriteAsync(responseHead.Serialize(), ct).ConfigureAwait(false);
                    upstreamCloseDelimited = await HttpParser.CopyResponseBodyAsync(
                        upstreamReader,
                        responseHead,
                        requestHead.Method,
                        clientSsl,
                        ct).ConfigureAwait(false);
                }

                await clientSsl.FlushAsync(ct).ConfigureAwait(false);

                bool upstreamClosing = upstreamCloseDelimited || responseHead.ShouldClose(requestHead.Method);
                if (upstreamClosing)
                    DisposeUpstream(ref upstreamTcp, ref upstreamSsl, ref upstreamReader);

                if (requestHead.ShouldClose || upstreamClosing)
                    break;
            }
        }
        finally
        {
            DisposeUpstream(ref upstreamTcp, ref upstreamSsl, ref upstreamReader);
        }
    }

    private async Task<(TcpClient?, SslStream)> ConnectUpstreamTlsAsync(
        string host,
        int port,
        bool bypassGateway,
        CancellationToken ct)
    {
        TcpClient? tcp = null;
        Stream transport;
        if (server.DialOriginOverride != null)
        {
            transport = await server.DialOriginOverride(host, port, true, bypassGateway, ct).ConfigureAwait(false);
        }
        else
        {
            ProxyEndpoint? upstreamProxy = bypassGateway
                ? null
                : server.UpstreamProxy.ResolveFor(host, isHttps: true, server.ListenPort);
            (tcp, transport) = await UpstreamConnector.ConnectTunnelAsync(host, port, upstreamProxy, ct).ConfigureAwait(false);
        }

        SslStream? ssl = null;
        try
        {
            ssl = new SslStream(
                transport,
                leaveInnerStreamOpen: false,
                server.UpstreamCertificateValidation);
            var clientOptions = new SslClientAuthenticationOptions
            {
                TargetHost = host,
                EnabledSslProtocols = SslProtocols.Tls12 | SslProtocols.Tls13,
                ApplicationProtocols = new List<SslApplicationProtocol>
                {
                    SslApplicationProtocol.Http11
                }
            };
            await ssl.AuthenticateAsClientAsync(clientOptions, ct).ConfigureAwait(false);
            return (tcp, ssl);
        }
        catch
        {
            ssl?.Dispose();
            if (ssl == null)
                transport.Dispose();
            tcp?.Dispose();
            throw;
        }
    }

    private static void DisposeUpstream(
        ref TcpClient? upstreamTcp,
        ref SslStream? upstreamSsl,
        ref BufferedHttpStream? upstreamReader)
    {
        upstreamReader = null;
        try { upstreamSsl?.Dispose(); } catch { }
        upstreamSsl = null;
        try { upstreamTcp?.Dispose(); } catch { }
        upstreamTcp = null;
    }
}
