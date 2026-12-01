using System;
using System.IO;
using System.Net;
using System.Net.Security;
using System.Net.Sockets;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace Rocket_Swap.LocalProxy;

internal sealed class ProxyServer : IDisposable
{
    private static readonly byte[] ConnectOkResponse =
        Encoding.ASCII.GetBytes("HTTP/1.1 200 Connection Established\r\n\r\n");

    private readonly object stateLock = new object();
    private TcpListener? listener;
    private CancellationTokenSource? cts;
    private Task? acceptLoopTask;
    private volatile bool running;

    internal CertificateAuthority CertificateAuthority { get; }
    internal UpstreamProxyConfig UpstreamProxy { get; }
    internal int ListenPort { get; private set; }
    internal bool IsRunning => running;

    internal Action<ProxySession>? BeforeRequest { get; set; }
    internal Action<ProxySession>? BeforeResponse { get; set; }
    internal Action<string>? DiagnosticLog { get; set; }

    // Optional hooks for isolated automated tests (never set in production).
    internal Func<string, int, bool, bool, CancellationToken, Task<Stream>>? DialOriginOverride { get; set; }
    internal RemoteCertificateValidationCallback? UpstreamCertificateValidation { get; set; }
    internal Func<TcpClient, (int? Pid, string? ProcessName)>? ProcessResolverOverride { get; set; }

    internal ProxyServer(CertificateAuthority certificateAuthority, UpstreamProxyConfig? upstreamProxy = null)
    {
        CertificateAuthority = certificateAuthority ?? throw new ArgumentNullException(nameof(certificateAuthority));
        UpstreamProxy = upstreamProxy ?? UpstreamProxyConfig.Direct;
    }

    internal void Start(int port)
    {
        lock (stateLock)
        {
            if (running)
                throw new InvalidOperationException("ProxyServer is already running.");

            var tcpListener = new TcpListener(IPAddress.Loopback, port);
            tcpListener.Start();
            ListenPort = ((IPEndPoint)tcpListener.LocalEndpoint).Port;
            listener = tcpListener;
            cts = new CancellationTokenSource();
            running = true;
            CancellationToken token = cts.Token;
            acceptLoopTask = Task.Run(() => AcceptLoopAsync(tcpListener, token));
        }
    }

    internal void Stop()
    {
        TcpListener? activeListener;
        CancellationTokenSource? activeCts;
        Task? activeLoop;

        lock (stateLock)
        {
            if (!running && listener == null)
                return;
            running = false;
            activeListener = listener;
            activeCts = cts;
            activeLoop = acceptLoopTask;
            listener = null;
            cts = null;
            acceptLoopTask = null;
        }

        try { activeCts?.Cancel(); } catch { }
        try { activeListener?.Stop(); } catch { }
        try { activeLoop?.Wait(TimeSpan.FromSeconds(3)); } catch { }
        try { activeCts?.Dispose(); } catch { }
    }

    public void Dispose() => Stop();

    internal void InvokeBeforeRequest(ProxySession session) => BeforeRequest?.Invoke(session);

    internal void InvokeBeforeResponse(ProxySession session) => BeforeResponse?.Invoke(session);

    private async Task AcceptLoopAsync(TcpListener activeListener, CancellationToken ct)
    {
        while (!ct.IsCancellationRequested)
        {
            TcpClient client;
            try
            {
                client = await activeListener.AcceptTcpClientAsync(ct).ConfigureAwait(false);
            }
            catch (OperationCanceledException)
            {
                break;
            }
            catch (ObjectDisposedException)
            {
                break;
            }
            catch (SocketException)
            {
                if (ct.IsCancellationRequested)
                    break;
                continue;
            }

            client.NoDelay = true;
            (int? pid, string? processName) = ResolveClientProcess(client);
            _ = Task.Run(() => HandleClientAsync(client, pid, processName, ct));
        }
    }

    private (int? Pid, string? ProcessName) ResolveClientProcess(TcpClient client)
    {
        if (ProcessResolverOverride != null)
            return ProcessResolverOverride(client);

        int? pid = ProcessLookup.GetClientProcessId(client);
        string? name = ProcessLookup.TryGetProcessName(pid);
        return (pid, name);
    }

    private async Task HandleClientAsync(TcpClient client, int? pid, string? processName, CancellationToken ct)
    {
        using (client)
        {
            try
            {
                using NetworkStream netStream = client.GetStream();
                var clientReader = new BufferedHttpStream(netStream);
                HttpRequestHead? firstRequest = await HttpParser.ReadRequestHeadAsync(clientReader, ct).ConfigureAwait(false);
                if (firstRequest == null)
                    return;

                if (firstRequest.Method.Equals("CONNECT", StringComparison.OrdinalIgnoreCase))
                {
                    await HandleConnectAsync(clientReader, firstRequest, pid, processName, ct).ConfigureAwait(false);
                }
                else
                {
                    await HandlePlainHttpAsync(clientReader, firstRequest, pid, processName, ct).ConfigureAwait(false);
                }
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
            catch (Exception ex)
            {
                DiagnosticLog?.Invoke("[PROXY ERROR] " + ex.Message);
            }
        }
    }

    private async Task HandleConnectAsync(
        BufferedHttpStream clientReader,
        HttpRequestHead connectRequest,
        int? pid,
        string? processName,
        CancellationToken ct)
    {
        if (!HttpParser.TryParseAuthority(connectRequest.Target, 443, out string host, out int port))
        {
            await SendErrorResponseAsync(clientReader.InnerStream, 400, "Bad Request", ct).ConfigureAwait(false);
            return;
        }

        var session = new ProxySession
        {
            Method = "CONNECT",
            Host = host,
            Port = port,
            FullUrl = $"{host}:{port}",
            IsConnect = true,
            IsHttps = true,
            ProcessId = pid,
            ProcessName = processName,
            RequestHead = connectRequest
        };

        InvokeBeforeRequest(session);

        Stream clientTransport = clientReader.DetachAsStream();

        if (session.NoDecrypt)
        {
            TcpClient? upstreamTcp = null;
            Stream? upstreamStream = null;
            try
            {
                if (DialOriginOverride != null)
                {
                    upstreamStream = await DialOriginOverride(host, port, true, session.BypassGateway, ct).ConfigureAwait(false);
                }
                else
                {
                    ProxyEndpoint? upstreamProxy = session.BypassGateway
                        ? null
                        : UpstreamProxy.ResolveFor(host, isHttps: true, ListenPort);
                    (upstreamTcp, upstreamStream) = await UpstreamConnector.ConnectTunnelAsync(
                        host, port, upstreamProxy, ct).ConfigureAwait(false);
                }

                await clientTransport.WriteAsync(ConnectOkResponse, ct).ConfigureAwait(false);
                await clientTransport.FlushAsync(ct).ConfigureAwait(false);

                await TunnelRelay.RelayAsync(clientTransport, upstreamStream, ct).ConfigureAwait(false);
            }
            catch (Exception) when (!ct.IsCancellationRequested)
            {
                if (upstreamStream == null)
                {
                    try { await SendErrorResponseAsync(clientTransport, 502, "Bad Gateway", ct).ConfigureAwait(false); } catch { }
                }
                throw;
            }
            finally
            {
                try { upstreamStream?.Dispose(); } catch { }
                try { upstreamTcp?.Dispose(); } catch { }
            }
            return;
        }

        var mitm = new MitmConnection(this);
        await mitm.HandleAsync(clientTransport, host, port, pid, processName, session.BypassGateway, ct).ConfigureAwait(false);
    }

    private async Task HandlePlainHttpAsync(
        BufferedHttpStream clientReader,
        HttpRequestHead firstRequest,
        int? pid,
        string? processName,
        CancellationToken ct)
    {
        HttpRequestHead? request = firstRequest;
        while (request != null && !ct.IsCancellationRequested)
        {
            string host;
            int port;
            string originTarget;
            string fullUrl;

            if (Uri.TryCreate(request.Target, UriKind.Absolute, out Uri? absoluteUri)
                && (absoluteUri.Scheme.Equals("http", StringComparison.OrdinalIgnoreCase)
                    || absoluteUri.Scheme.Equals("https", StringComparison.OrdinalIgnoreCase)))
            {
                host = absoluteUri.Host;
                port = absoluteUri.Port;
                originTarget = absoluteUri.PathAndQuery;
                fullUrl = request.Target;
            }
            else
            {
                string? hostHeader = request.GetHeader("Host");
                if (string.IsNullOrWhiteSpace(hostHeader)
                    || !HttpParser.TryParseAuthority(hostHeader, 80, out host, out port))
                {
                    await SendErrorResponseAsync(clientReader.InnerStream, 400, "Bad Request", ct).ConfigureAwait(false);
                    return;
                }
                originTarget = request.Target.StartsWith("/", StringComparison.Ordinal) ? request.Target : "/" + request.Target;
                string authority = port == 80 ? host : $"{host}:{port}";
                fullUrl = "http://" + authority + originTarget;
            }

            var session = new ProxySession
            {
                Method = request.Method,
                Host = host,
                Port = port,
                FullUrl = fullUrl,
                IsConnect = false,
                IsHttps = false,
                ProcessId = pid,
                ProcessName = processName,
                RequestHead = request
            };

            InvokeBeforeRequest(session);

            TcpClient? upstreamTcp = null;
            Stream? upstreamStream = null;
            bool viaUpstreamProxy = false;
            try
            {
                if (DialOriginOverride != null)
                {
                    upstreamStream = await DialOriginOverride(host, port, false, session.BypassGateway, ct).ConfigureAwait(false);
                }
                else
                {
                    ProxyEndpoint? upstreamProxy = session.BypassGateway
                        ? null
                        : UpstreamProxy.ResolveFor(host, isHttps: false, ListenPort);
                    if (upstreamProxy != null)
                    {
                        viaUpstreamProxy = true;
                        upstreamTcp = await UpstreamConnector.ConnectDirectAsync(upstreamProxy.Host, upstreamProxy.Port, ct).ConfigureAwait(false);
                        upstreamStream = upstreamTcp.GetStream();
                    }
                    else
                    {
                        upstreamTcp = await UpstreamConnector.ConnectDirectAsync(host, port, ct).ConfigureAwait(false);
                        upstreamStream = upstreamTcp.GetStream();
                    }
                }

                byte[] headBytes = request.Serialize(
                    overrideTarget: viaUpstreamProxy ? fullUrl : originTarget,
                    stripProxyHeaders: !viaUpstreamProxy);
                await upstreamStream.WriteAsync(headBytes, ct).ConfigureAwait(false);
                await HttpParser.CopyRequestBodyAsync(clientReader, request, upstreamStream, ct).ConfigureAwait(false);
                await upstreamStream.FlushAsync(ct).ConfigureAwait(false);

                var upstreamReader = new BufferedHttpStream(upstreamStream);
                HttpResponseHead? responseHead;
                while (true)
                {
                    responseHead = await HttpParser.ReadResponseHeadAsync(upstreamReader, ct).ConfigureAwait(false);
                    if (responseHead == null)
                        return;
                    if (responseHead.StatusCode >= 100 && responseHead.StatusCode < 200 && responseHead.StatusCode != 101)
                    {
                        await clientReader.InnerStream.WriteAsync(responseHead.Serialize(), ct).ConfigureAwait(false);
                        await clientReader.InnerStream.FlushAsync(ct).ConfigureAwait(false);
                        continue;
                    }
                    break;
                }

                if (responseHead.StatusCode == 101)
                {
                    await clientReader.InnerStream.WriteAsync(responseHead.Serialize(), ct).ConfigureAwait(false);
                    await upstreamReader.DrainBufferedAsync(clientReader.InnerStream, ct).ConfigureAwait(false);
                    await clientReader.InnerStream.FlushAsync(ct).ConfigureAwait(false);
                    await clientReader.DrainBufferedAsync(upstreamStream, ct).ConfigureAwait(false);
                    await upstreamStream.FlushAsync(ct).ConfigureAwait(false);
                    await TunnelRelay.RelayAsync(clientReader.InnerStream, upstreamStream, ct).ConfigureAwait(false);
                    return;
                }

                bool upstreamCloseDelimited;
                if (session.BufferResponse)
                {
                    var (wireBody, transferBody, wasCloseDelimited) = await HttpParser.ReadResponseBodyBufferedAsync(
                        upstreamReader,
                        responseHead,
                        request.Method,
                        ct).ConfigureAwait(false);
                    upstreamCloseDelimited = wasCloseDelimited;

                    session.ResponseHead = responseHead;
                    session.RawResponseWireBody = wireBody;
                    session.ResponseTransferBody = transferBody;
                    InvokeBeforeResponse(session);

                    if (session.ResponseRewritten && session.RewrittenResponseHead != null && session.RewrittenResponseBody != null)
                    {
                        await clientReader.InnerStream.WriteAsync(session.RewrittenResponseHead.Serialize(), ct).ConfigureAwait(false);
                        if (session.RewrittenResponseBody.Length > 0)
                            await clientReader.InnerStream.WriteAsync(session.RewrittenResponseBody, ct).ConfigureAwait(false);
                    }
                    else
                    {
                        await clientReader.InnerStream.WriteAsync(responseHead.Serialize(), ct).ConfigureAwait(false);
                        if (wireBody.Length > 0)
                            await clientReader.InnerStream.WriteAsync(wireBody, ct).ConfigureAwait(false);
                    }
                }
                else
                {
                    await clientReader.InnerStream.WriteAsync(responseHead.Serialize(), ct).ConfigureAwait(false);
                    upstreamCloseDelimited = await HttpParser.CopyResponseBodyAsync(
                        upstreamReader,
                        responseHead,
                        request.Method,
                        clientReader.InnerStream,
                        ct).ConfigureAwait(false);
                }

                await clientReader.InnerStream.FlushAsync(ct).ConfigureAwait(false);

                if (request.ShouldClose || upstreamCloseDelimited || responseHead.ShouldClose(request.Method))
                    break;
            }
            finally
            {
                try { upstreamStream?.Dispose(); } catch { }
                try { upstreamTcp?.Dispose(); } catch { }
            }

            request = await HttpParser.ReadRequestHeadAsync(clientReader, ct).ConfigureAwait(false);
        }
    }

    private static Task SendErrorResponseAsync(Stream stream, int statusCode, string reason, CancellationToken ct)
    {
        byte[] response = Encoding.ASCII.GetBytes(
            $"HTTP/1.1 {statusCode} {reason}\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        return stream.WriteAsync(response, ct).AsTask();
    }
}
