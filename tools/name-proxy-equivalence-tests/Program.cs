using System.IO.Compression;
using System.Net;
using System.Net.Security;
using System.Net.Sockets;
using System.Security.Authentication;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Text;
using System.Text.Json;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;
using Rocket_Swap;
using Rocket_Swap.LocalProxy;

const string MineId = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
const string OtherId = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
const string FakeFriendId = "cccccccccccccccccccccccccccccccc";
const string SpoofName = "RocketSwapTestName";

string? baselinePath = null;
string? legacyDpapiPath = null;
string? legacyThumbprintPath = null;
for (int i = 0; i < args.Length; i++)
{
    if (args[i] == "--baseline" && i + 1 < args.Length)
        baselinePath = args[++i];
    else if (args[i] == "--legacy-dpapi" && i + 2 < args.Length)
    {
        legacyDpapiPath = args[++i];
        legacyThumbprintPath = args[++i];
    }
}

int checks = 0;
void Check(bool condition, string message)
{
    if (!condition) throw new Exception("FAIL: " + message);
    checks++;
}

static byte[] Gzip(byte[] data)
{
    using var ms = new MemoryStream();
    using (var gz = new GZipStream(ms, CompressionLevel.Optimal, true)) gz.Write(data);
    return ms.ToArray();
}
static byte[] DeflateRaw(byte[] data)
{
    using var ms = new MemoryStream();
    using (var df = new DeflateStream(ms, CompressionLevel.Optimal, true)) df.Write(data);
    return ms.ToArray();
}
static byte[] DeflateZlib(byte[] data)
{
    using var ms = new MemoryStream();
    using (var zl = new ZLibStream(ms, CompressionLevel.Optimal, true)) zl.Write(data);
    return ms.ToArray();
}
static byte[] Brotli(byte[] data)
{
    using var ms = new MemoryStream();
    using (var br = new BrotliStream(ms, CompressionLevel.Optimal, true)) br.Write(data);
    return ms.ToArray();
}
static byte[] Chunk(byte[] data, int chunkSize = 19)
{
    using var ms = new MemoryStream();
    for (int i = 0; i < data.Length; i += chunkSize)
    {
        int len = Math.Min(chunkSize, data.Length - i);
        ms.Write(Encoding.ASCII.GetBytes(len.ToString("x") + "\r\n"));
        ms.Write(data, i, len);
        ms.Write("\r\n"u8);
    }
    ms.Write("0\r\n\r\n"u8);
    return ms.ToArray();
}

static byte[] BuildRawResponse(
    string statusLine,
    (string Name, string Value)[] headers,
    byte[] body,
    bool chunked = false,
    bool keepAlive = false)
{
    var sb = new StringBuilder();
    sb.Append("HTTP/1.1 ").Append(statusLine).Append("\r\n");
    foreach (var (n, v) in headers)
        sb.Append(n).Append(": ").Append(v).Append("\r\n");
    byte[] wireBody = chunked ? Chunk(body) : body;
    if (chunked)
        sb.Append("Transfer-Encoding: chunked\r\n");
    else
        sb.Append("Content-Length: ").Append(wireBody.Length).Append("\r\n");
    sb.Append(keepAlive ? "Connection: keep-alive\r\n\r\n" : "Connection: close\r\n\r\n");
    byte[] head = Encoding.ASCII.GetBytes(sb.ToString());
    byte[] full = new byte[head.Length + wireBody.Length];
    Buffer.BlockCopy(head, 0, full, 0, head.Length);
    Buffer.BlockCopy(wireBody, 0, full, head.Length, wireBody.Length);
    return full;
}

static X509Certificate2 CreateOriginCert()
{
    using RSA originKey = RSA.Create(2048);
    var req = new CertificateRequest(
        "CN=api.epicgames.dev", originKey, HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1);
    var san = new SubjectAlternativeNameBuilder();
    san.AddDnsName("api.epicgames.dev");
    san.AddDnsName("friends-public-service-prod.ol.epicgames.com");
    san.AddDnsName("example.invalid");
    san.AddDnsName("bypass.direct.invalid");
    san.AddIpAddress(IPAddress.Loopback);
    req.CertificateExtensions.Add(san.Build());
    req.CertificateExtensions.Add(new X509BasicConstraintsExtension(false, false, 0, true));
    req.CertificateExtensions.Add(new X509KeyUsageExtension(
        X509KeyUsageFlags.DigitalSignature | X509KeyUsageFlags.KeyEncipherment, true));
    req.CertificateExtensions.Add(new X509EnhancedKeyUsageExtension(
        new OidCollection { new Oid("1.3.6.1.5.5.7.3.1") }, false));
    using var raw = req.CreateSelfSigned(DateTimeOffset.UtcNow.AddDays(-1), DateTimeOffset.UtcNow.AddDays(7));
    byte[] pfx = raw.Export(X509ContentType.Pkcs12, "test");
    try { return X509CertificateLoader.LoadPkcs12(pfx, "test", X509KeyStorageFlags.UserKeySet); }
    finally { CryptographicOperations.ZeroMemory(pfx); }
}

// 1. Build deterministic test fixtures matching the recorded FiddlerCore cases.
string accountsJson = new JArray(
    new JObject { ["accountId"] = OtherId, ["displayName"] = "OtherPlayer", ["cabinedMode"] = false },
    new JObject { ["accountId"] = MineId, ["displayName"] = "OriginalName", ["preferredLanguage"] = "en" }
).ToString(Formatting.None);

string expectedRewrittenAccounts = new JArray(
    new JObject { ["accountId"] = OtherId, ["displayName"] = "OtherPlayer", ["cabinedMode"] = false },
    new JObject { ["accountId"] = MineId, ["displayName"] = SpoofName, ["preferredLanguage"] = "en" }
).ToString(Formatting.None);

string alreadySpoofedJson = new JArray(
    new JObject { ["accountId"] = MineId, ["displayName"] = SpoofName }
).ToString(Formatting.None);

string friendsSummaryJson = new JObject
{
    ["friends"] = new JArray(new JObject { ["accountId"] = OtherId, ["created"] = "2025-01-01T00:00:00.000Z", ["favorite"] = false }),
    ["blocklist"] = new JArray()
}.ToString(Formatting.None);

string expectedRewrittenFriends = new JObject
{
    ["friends"] = new JArray(
        new JObject { ["accountId"] = OtherId, ["created"] = "2025-01-01T00:00:00Z", ["favorite"] = false },
        new JObject { ["accountId"] = FakeFriendId, ["created"] = "2026-01-01T00:00:00.000Z", ["favorite"] = true }),
    ["blocklist"] = new JArray()
}.ToString(Formatting.None);

string expectedCombined = new JArray(
    new JObject { ["accountId"] = OtherId, ["displayName"] = "OtherPlayer", ["cabinedMode"] = false },
    new JObject { ["accountId"] = MineId, ["displayName"] = SpoofName, ["preferredLanguage"] = "en" },
    new JObject { ["accountId"] = FakeFriendId, ["displayName"] = "FakeFriendOne", ["preferredLanguage"] = "en", ["linkedAccounts"] = new JArray() }
).ToString(Formatting.None);

string blocklistJson = new JArray(new JObject { ["accountId"] = OtherId }).ToString(Formatting.None);
string authErrorJson = "{\"errorCode\":\"errors.com.epicgames.common.authentication.authentication_failed\",\"numericErrorCode\":1031}";
string tokenJson = "{\"access_token\":\"secret-not-touched\",\"account_id\":\"" + MineId + "\"}";

byte[] utf8Accounts = Encoding.UTF8.GetBytes(accountsJson);
byte[] expectedAccountsBytes = Encoding.UTF8.GetBytes(expectedRewrittenAccounts);
byte[] unchangedGzipBytes = Gzip(Encoding.UTF8.GetBytes(alreadySpoofedJson));
byte[] tokenGzipBytes = Gzip(Encoding.UTF8.GetBytes(tokenJson));

var testCases = new (string Name, string Host, string PathAndQuery, bool IsHttps, byte[] ServerResponse,
    bool ExpectMitm, string ExpectStatus, byte[] ExpectBody, bool ExpectGzipHeader, bool ExpectChunkedHeader)[]
{
    ("account_v1_plain", "api.epicgames.dev", $"/epic/id/v1/accounts?accountId={OtherId}&accountId={MineId}&case=1", true,
        BuildRawResponse("200 OK", new[]{("Content-Type","application/json; charset=utf-8"),("X-Test-Header","keep-me")}, utf8Accounts),
        true, "HTTP/1.1 200 OK", expectedAccountsBytes, false, false),
    ("account_v2_sdk_plain", "api.epicgames.dev", $"/epic/id/v2/sdk/accounts?accountId={MineId}&accountId={OtherId}&case=2", true,
        BuildRawResponse("200 OK", new[]{("Content-Type","application/json")}, utf8Accounts),
        true, "HTTP/1.1 200 OK", expectedAccountsBytes, false, false),
    ("account_v2_gzip", "api.epicgames.dev", $"/epic/id/v2/sdk/accounts?accountId={MineId}&case=3", true,
        BuildRawResponse("200 OK", new[]{("Content-Type","application/json"),("Content-Encoding","gzip")}, Gzip(utf8Accounts)),
        true, "HTTP/1.1 200 OK", expectedAccountsBytes, false, false),
    ("account_v2_deflate", "api.epicgames.dev", $"/epic/id/v2/sdk/accounts?accountId={MineId}&case=4", true,
        BuildRawResponse("200 OK", new[]{("Content-Type","application/json"),("Content-Encoding","deflate")}, DeflateRaw(utf8Accounts)),
        true, "HTTP/1.1 200 OK", expectedAccountsBytes, false, false),
    ("account_v2_deflate_zlib", "api.epicgames.dev", $"/epic/id/v2/sdk/accounts?accountId={MineId}&case=4b", true,
        BuildRawResponse("200 OK", new[]{("Content-Type","application/json"),("Content-Encoding","deflate")}, DeflateZlib(utf8Accounts)),
        true, "HTTP/1.1 200 OK", expectedAccountsBytes, false, false),
    ("account_v2_brotli", "api.epicgames.dev", $"/epic/id/v2/sdk/accounts?accountId={MineId}&case=5", true,
        BuildRawResponse("200 OK", new[]{("Content-Type","application/json"),("Content-Encoding","br")}, Brotli(utf8Accounts)),
        true, "HTTP/1.1 200 OK", expectedAccountsBytes, false, false),
    ("account_v2_chunked", "api.epicgames.dev", $"/epic/id/v2/sdk/accounts?accountId={MineId}&case=6", true,
        BuildRawResponse("200 OK", new[]{("Content-Type","application/json")}, utf8Accounts, chunked: true),
        true, "HTTP/1.1 200 OK", expectedAccountsBytes, false, false),
    ("account_v2_chunked_gzip", "api.epicgames.dev", $"/epic/id/v2/sdk/accounts?accountId={MineId}&case=7", true,
        BuildRawResponse("200 OK", new[]{("Content-Type","application/json"),("Content-Encoding","gzip")}, Gzip(utf8Accounts), chunked: true),
        true, "HTTP/1.1 200 OK", expectedAccountsBytes, false, false),
    ("account_v2_empty_content_type", "api.epicgames.dev", $"/epic/id/v2/sdk/accounts?accountId={MineId}&case=8", true,
        BuildRawResponse("200 OK", Array.Empty<(string,string)>(), utf8Accounts),
        true, "HTTP/1.1 200 OK", expectedAccountsBytes, false, false),
    ("account_v2_non_2xx", "api.epicgames.dev", $"/epic/id/v2/sdk/accounts?accountId={MineId}&case=9", true,
        BuildRawResponse("401 Unauthorized", new[]{("Content-Type","application/json")}, Encoding.UTF8.GetBytes(authErrorJson)),
        true, "HTTP/1.1 401 Unauthorized", Encoding.UTF8.GetBytes(authErrorJson), false, false),
    ("account_v2_non_json", "api.epicgames.dev", $"/epic/id/v2/sdk/accounts?accountId={MineId}&case=10", true,
        BuildRawResponse("200 OK", new[]{("Content-Type","text/plain")}, Encoding.UTF8.GetBytes("not json " + accountsJson)),
        true, "HTTP/1.1 200 OK", Encoding.UTF8.GetBytes("not json " + accountsJson), false, false),
    ("account_v2_unchanged_gzip", "api.epicgames.dev", $"/epic/id/v2/sdk/accounts?accountId={MineId}&case=11", true,
        BuildRawResponse("200 OK", new[]{("Content-Type","application/json"),("Content-Encoding","gzip")}, unchangedGzipBytes),
        true, "HTTP/1.1 200 OK", unchangedGzipBytes, true, false),
    ("friends_summary", "friends-public-service-prod.ol.epicgames.com", $"/epic/friends/v1/{MineId}/summary?case=12", true,
        BuildRawResponse("200 OK", new[]{("Content-Type","application/json")}, Encoding.UTF8.GetBytes(friendsSummaryJson)),
        true, "HTTP/1.1 200 OK", Encoding.UTF8.GetBytes(expectedRewrittenFriends), false, false),
    ("friends_blocklist", "friends-public-service-prod.ol.epicgames.com", $"/epic/friends/v1/{MineId}/blocklist", true,
        BuildRawResponse("200 OK", new[]{("Content-Type","application/json")}, Encoding.UTF8.GetBytes(blocklistJson)),
        true, "HTTP/1.1 200 OK", Encoding.UTF8.GetBytes(blocklistJson), false, false),
    ("friends_and_name_combined", "api.epicgames.dev", $"/epic/id/v2/sdk/accounts?accountId={FakeFriendId}&accountId={MineId}&case=14", true,
        BuildRawResponse("200 OK", new[]{("Content-Type","application/json")}, utf8Accounts),
        true, "HTTP/1.1 200 OK", Encoding.UTF8.GetBytes(expectedCombined), false, false),
    ("epic_non_target_gzip", "api.epicgames.dev", $"/epic/oauth/v1/token?accountId={MineId}&case=15", true,
        BuildRawResponse("200 OK", new[]{("Content-Type","application/json"),("Content-Encoding","gzip")}, tokenGzipBytes),
        true, "HTTP/1.1 200 OK", tokenGzipBytes, true, false),
    ("plain_http_forward", "example.invalid", "/plain-ping?case=16", false,
        BuildRawResponse("200 OK", new[]{("Content-Type","text/plain"),("X-Plain","yes")}, Encoding.UTF8.GetBytes("hello plain http")),
        false, "HTTP/1.1 200 OK", Encoding.UTF8.GetBytes("hello plain http"), false, false),
    ("non_epic_tunnel", "example.invalid", "/secret?case=17", true,
        BuildRawResponse("200 OK", new[]{("Content-Type","application/json")}, Encoding.UTF8.GetBytes("{\"tunneled\":true}")),
        false, "HTTP/1.1 200 OK", Encoding.UTF8.GetBytes("{\"tunneled\":true}"), false, false),
};

var responseByPath = testCases.ToDictionary(c => c.PathAndQuery, c => c.ServerResponse, StringComparer.Ordinal);
responseByPath[$"/epic/id/v2/sdk/accounts?accountId={MineId}&keepalive=1"] =
    BuildRawResponse("200 OK", new[]{("Content-Type","application/json")}, utf8Accounts, keepAlive: true);
responseByPath["/epic/oauth/v1/keepalive-check"] =
    BuildRawResponse("200 OK", new[]{("Content-Type","application/json")}, Encoding.UTF8.GetBytes(tokenJson), keepAlive: true);
responseByPath[$"/epic/id/v2/sdk/accounts?accountId={MineId}&keepalive=3"] =
    BuildRawResponse("200 OK", new[]{("Content-Type","application/json"),("Content-Encoding","gzip")}, Gzip(utf8Accounts), keepAlive: false);

using X509Certificate2 originCert = CreateOriginCert();
using var cts = new CancellationTokenSource(TimeSpan.FromSeconds(60));

var httpsListener = new TcpListener(IPAddress.Loopback, 0);
httpsListener.Start();
int fakeHttpsPort = ((IPEndPoint)httpsListener.LocalEndpoint).Port;

var httpListener = new TcpListener(IPAddress.Loopback, 0);
httpListener.Start();
int fakeHttpPort = ((IPEndPoint)httpListener.LocalEndpoint).Port;

async Task ServeFakeOriginAsync(Stream stream, CancellationToken ct)
{
    var reader = new BufferedHttpStream(stream);
    while (!ct.IsCancellationRequested)
    {
        HttpRequestHead? req = await HttpParser.ReadRequestHeadAsync(reader, ct);
        if (req == null) break;
        string target = req.Target;
        if (target.StartsWith("http://", StringComparison.OrdinalIgnoreCase))
            target = new Uri(target).PathAndQuery;
        byte[] resp = responseByPath.TryGetValue(target, out byte[]? r)
            ? r
            : BuildRawResponse("404 Not Found", new[]{("Content-Type","text/plain")}, Encoding.UTF8.GetBytes("missing:" + target));
        await stream.WriteAsync(resp, ct);
        await stream.FlushAsync(ct);
        if (req.ShouldClose || Encoding.ASCII.GetString(resp).Contains("Connection: close", StringComparison.OrdinalIgnoreCase))
            break;
    }
}

_ = Task.Run(async () =>
{
    while (!cts.IsCancellationRequested)
    {
        try
        {
            TcpClient c = await httpsListener.AcceptTcpClientAsync(cts.Token);
            _ = Task.Run(async () =>
            {
                using (c)
                using (var ssl = new SslStream(c.GetStream(), false))
                {
                    await ssl.AuthenticateAsServerAsync(new SslServerAuthenticationOptions
                    {
                        ServerCertificate = originCert,
                        EnabledSslProtocols = SslProtocols.Tls12 | SslProtocols.Tls13,
                        ApplicationProtocols = new List<SslApplicationProtocol> { SslApplicationProtocol.Http11 }
                    }, cts.Token);
                    await ServeFakeOriginAsync(ssl, cts.Token);
                }
            });
        }
        catch { break; }
    }
});

_ = Task.Run(async () =>
{
    while (!cts.IsCancellationRequested)
    {
        try
        {
            TcpClient c = await httpListener.AcceptTcpClientAsync(cts.Token);
            _ = Task.Run(async () =>
            {
                using (c)
                using (var net = c.GetStream())
                    await ServeFakeOriginAsync(net, cts.Token);
            });
        }
        catch { break; }
    }
});

// Helper to send a single HTTP or HTTPS-over-CONNECT request through a proxy port.
async Task<(string StatusLine, Dictionary<string, string> Headers, byte[] Body, string PeerThumbprint, bool VerifiedAgainstRoot)>
    SendThroughProxyAsync(
        int proxyPort,
        string host,
        string pathAndQuery,
        bool isHttps,
        X509Certificate2? trustRoot = null)
{
    using var tcp = new TcpClient { NoDelay = true };
    await tcp.ConnectAsync(IPAddress.Loopback, proxyPort, cts.Token);
    using NetworkStream net = tcp.GetStream();
    Stream io = net;
    string peerThumbprint = string.Empty;
    bool verifiedAgainstRoot = false;
    SslStream? ssl = null;

    try
    {
        if (isHttps)
        {
            byte[] connectReq = Encoding.ASCII.GetBytes($"CONNECT {host}:443 HTTP/1.1\r\nHost: {host}:443\r\n\r\n");
            await net.WriteAsync(connectReq, cts.Token);
            await net.FlushAsync(cts.Token);

            var cReader = new BufferedHttpStream(net);
            HttpResponseHead? connectResp = await HttpParser.ReadResponseHeadAsync(cReader, cts.Token);
            Check(connectResp != null && connectResp.StatusCode == 200, $"CONNECT to {host} must return 200");

            ssl = new SslStream(cReader.DetachAsStream(), false, (_, cert, _, _) =>
            {
                if (cert != null)
                {
                    using var x509 = new X509Certificate2(cert);
                    peerThumbprint = x509.Thumbprint;
                    if (trustRoot != null)
                    {
                        using var chain = new X509Chain();
                        chain.ChainPolicy.TrustMode = X509ChainTrustMode.CustomRootTrust;
                        chain.ChainPolicy.CustomTrustStore.Add(trustRoot);
                        chain.ChainPolicy.RevocationMode = X509RevocationMode.NoCheck;
                        chain.ChainPolicy.DisableCertificateDownloads = true;
                        verifiedAgainstRoot = chain.Build(x509);
                    }
                }
                return true;
            });
            await ssl.AuthenticateAsClientAsync(new SslClientAuthenticationOptions
            {
                TargetHost = host,
                EnabledSslProtocols = SslProtocols.Tls12 | SslProtocols.Tls13,
                ApplicationProtocols = new List<SslApplicationProtocol> { SslApplicationProtocol.Http11 }
            }, cts.Token);
            io = ssl;

            byte[] req = Encoding.ASCII.GetBytes($"GET {pathAndQuery} HTTP/1.1\r\nHost: {host}\r\nConnection: close\r\n\r\n");
            await io.WriteAsync(req, cts.Token);
            await io.FlushAsync(cts.Token);
        }
        else
        {
            byte[] req = Encoding.ASCII.GetBytes($"GET http://{host}{pathAndQuery} HTTP/1.1\r\nHost: {host}\r\nConnection: close\r\n\r\n");
            await io.WriteAsync(req, cts.Token);
            await io.FlushAsync(cts.Token);
        }

        using var ms = new MemoryStream();
        await io.CopyToAsync(ms, cts.Token);
        byte[] raw = ms.ToArray();
        int split = raw.AsSpan().IndexOf("\r\n\r\n"u8);
        Check(split > 0, $"Missing HTTP header terminator for {host}{pathAndQuery}");
        string headText = Encoding.ASCII.GetString(raw, 0, split);
        byte[] body = raw[(split + 4)..];
        string[] lines = headText.Split("\r\n");
        var headers = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        for (int i = 1; i < lines.Length; i++)
        {
            int colon = lines[i].IndexOf(':');
            if (colon > 0) headers[lines[i][..colon].Trim()] = lines[i][(colon + 1)..].Trim();
        }
        return (lines[0], headers, body, peerThumbprint, verifiedAgainstRoot);
    }
    finally
    {
        ssl?.Dispose();
    }
}

// Configure NameSpoofingProxy rules (no Windows proxy or trust store touched).
NameSpoofingProxy.ConfigureRulesForTest(
    MineId,
    SpoofName,
    new[]
    {
        new FakeFriendEntry { AccountId = FakeFriendId, DisplayName = "FakeFriendOne", Favorite = true }
    });

// Load optional recorded FiddlerCore baseline for direct comparison.
Dictionary<string, JsonElement>? baselineByName = null;
if (!string.IsNullOrEmpty(baselinePath) && File.Exists(baselinePath))
{
    using var doc = JsonDocument.Parse(File.ReadAllText(baselinePath));
    baselineByName = new Dictionary<string, JsonElement>(StringComparer.Ordinal);
    foreach (JsonElement el in doc.RootElement.EnumerateArray())
        baselineByName[el.GetProperty("Name").GetString()!] = el.Clone();
}

// --- Test Group 1: Core MITM / rewrite / passthrough / tunnel equivalence ---
using (var ca = new CertificateAuthority())
{
    using X509Certificate2 root = ca.CreateNewRoot();
    using var proxy = new ProxyServer(ca, UpstreamProxyConfig.Direct)
    {
        DialOriginOverride = async (_, _, isHttps, _, ct) =>
        {
            var tcp = new TcpClient { NoDelay = true };
            await tcp.ConnectAsync(IPAddress.Loopback, isHttps ? fakeHttpsPort : fakeHttpPort, ct);
            return tcp.GetStream();
        },
        UpstreamCertificateValidation = (_, cert, _, _) =>
            cert != null && new X509Certificate2(cert).Thumbprint == originCert.Thumbprint,
        ProcessResolverOverride = _ => (9999, "RocketLeague")
    };
    NameSpoofingProxy.AttachHandlers(proxy);
    proxy.Start(0);

    foreach (var tc in testCases)
    {
        var result = await SendThroughProxyAsync(proxy.ListenPort, tc.Host, tc.PathAndQuery, tc.IsHttps, root);
        Check(result.StatusLine == tc.ExpectStatus, $"[{tc.Name}] status '{result.StatusLine}' != '{tc.ExpectStatus}'");

        if (tc.IsHttps)
        {
            if (tc.ExpectMitm)
            {
                Check(result.PeerThumbprint != originCert.Thumbprint, $"[{tc.Name}] expected MITM cert, got origin cert");
                Check(result.VerifiedAgainstRoot, $"[{tc.Name}] MITM leaf cert did not chain to proxy root");
            }
            else
            {
                Check(result.PeerThumbprint == originCert.Thumbprint, $"[{tc.Name}] expected blind tunnel origin cert");
            }
        }

        Check(result.Body.SequenceEqual(tc.ExpectBody),
            $"[{tc.Name}] body mismatch.\nExpected: {Convert.ToBase64String(tc.ExpectBody)}\nActual:   {Convert.ToBase64String(result.Body)}");

        Check(result.Headers.ContainsKey("Content-Encoding") == tc.ExpectGzipHeader,
            $"[{tc.Name}] Content-Encoding presence mismatch");
        Check(result.Headers.ContainsKey("Transfer-Encoding") == tc.ExpectChunkedHeader,
            $"[{tc.Name}] Transfer-Encoding presence mismatch");

        if (!tc.ExpectChunkedHeader)
        {
            Check(result.Headers.TryGetValue("Content-Length", out string? cl)
                && int.Parse(cl) == result.Body.Length,
                $"[{tc.Name}] Content-Length header mismatch");
        }

        if (tc.Name == "account_v1_plain")
            Check(result.Headers.TryGetValue("X-Test-Header", out string? xh) && xh == "keep-me",
                "[account_v1_plain] custom header must be preserved");
        if (tc.Name == "plain_http_forward")
            Check(result.Headers.TryGetValue("X-Plain", out string? xp) && xp == "yes",
                "[plain_http_forward] custom plain HTTP header must be preserved");

        // Compare directly against recorded FiddlerCore baseline if provided.
        if (baselineByName != null && baselineByName.TryGetValue(tc.Name, out JsonElement baseline))
        {
            Check(result.StatusLine == baseline.GetProperty("StatusLine").GetString(),
                $"[{tc.Name}] baseline status mismatch");
            Check((tc.IsHttps && result.PeerThumbprint != originCert.Thumbprint) == baseline.GetProperty("WasMitm").GetBoolean(),
                $"[{tc.Name}] baseline MITM flag mismatch");

            byte[] baselineBody = Convert.FromBase64String(baseline.GetProperty("BodyBase64").GetString()!);
            if (tc.Name == "account_v2_unchanged_gzip")
            {
                // New proxy preserves untouched gzip bytes when unchanged; decompressed bytes must match baseline.
                byte[] decoded = HttpParser.DecodeContentEncoding(result.Body, result.Headers["Content-Encoding"]);
                Check(decoded.SequenceEqual(baselineBody), "[account_v2_unchanged_gzip] decoded body mismatch vs baseline");
            }
            else
            {
                Check(result.Body.SequenceEqual(baselineBody), $"[{tc.Name}] wire body bytes differ from FiddlerCore baseline");
                foreach (JsonProperty hp in baseline.GetProperty("Headers").EnumerateObject())
                {
                    if (hp.Name.Equals("Date", StringComparison.OrdinalIgnoreCase)
                        || hp.Name.Equals("Connection", StringComparison.OrdinalIgnoreCase)
                        || hp.Name.Equals("Proxy-Connection", StringComparison.OrdinalIgnoreCase))
                        continue;
                    Check(result.Headers.TryGetValue(hp.Name, out string? actualVal) && actualVal == hp.Value.GetString(),
                        $"[{tc.Name}] header '{hp.Name}' mismatch vs FiddlerCore baseline: expected '{hp.Value.GetString()}', got '{actualVal}'");
                }
            }
        }
    }

    // --- Test Group 2: Persistent HTTP/1.1 keep-alive over a single decrypted TLS tunnel ---
    {
        using var tcp = new TcpClient { NoDelay = true };
        await tcp.ConnectAsync(IPAddress.Loopback, proxy.ListenPort, cts.Token);
        using NetworkStream net = tcp.GetStream();
        await net.WriteAsync(Encoding.ASCII.GetBytes("CONNECT api.epicgames.dev:443 HTTP/1.1\r\nHost: api.epicgames.dev:443\r\n\r\n"), cts.Token);
        var cReader = new BufferedHttpStream(net);
        HttpResponseHead? cResp = await HttpParser.ReadResponseHeadAsync(cReader, cts.Token);
        Check(cResp?.StatusCode == 200, "Keep-alive CONNECT failed");

        using var ssl = new SslStream(cReader.DetachAsStream(), false, (_, _, _, _) => true);
        await ssl.AuthenticateAsClientAsync(new SslClientAuthenticationOptions
        {
            TargetHost = "api.epicgames.dev",
            EnabledSslProtocols = SslProtocols.Tls12 | SslProtocols.Tls13,
            ApplicationProtocols = new List<SslApplicationProtocol> { SslApplicationProtocol.Http11 }
        }, cts.Token);
        var reader = new BufferedHttpStream(ssl);

        string[] paths =
        {
            $"/epic/id/v2/sdk/accounts?accountId={MineId}&keepalive=1",
            "/epic/oauth/v1/keepalive-check",
            $"/epic/id/v2/sdk/accounts?accountId={MineId}&keepalive=3"
        };
        for (int i = 0; i < paths.Length; i++)
        {
            string conn = i == paths.Length - 1 ? "close" : "keep-alive";
            await ssl.WriteAsync(Encoding.ASCII.GetBytes($"GET {paths[i]} HTTP/1.1\r\nHost: api.epicgames.dev\r\nConnection: {conn}\r\n\r\n"), cts.Token);
            await ssl.FlushAsync(cts.Token);
            HttpResponseHead? head = await HttpParser.ReadResponseHeadAsync(reader, cts.Token);
            Check(head != null && head.StatusCode == 200, $"Keep-alive request #{i + 1} failed");
            var (_, body, _) = await HttpParser.ReadResponseBodyBufferedAsync(reader, head!, "GET", cts.Token);
            if (i == 0 || i == 2)
                Check(body.SequenceEqual(expectedAccountsBytes), $"Keep-alive request #{i + 1} rewrite mismatch");
            else
                Check(Encoding.UTF8.GetString(body) == tokenJson, "Keep-alive non-target request mismatch");
        }
    }

    proxy.Stop();
}

// --- Test Group 3: Epic Games Launcher blind tunnel + Upstream proxy chaining ---
{
    int upstreamConnectHits = 0;
    int upstreamHttpHits = 0;
    var upstreamListener = new TcpListener(IPAddress.Loopback, 0);
    upstreamListener.Start();
    int upstreamPort = ((IPEndPoint)upstreamListener.LocalEndpoint).Port;

    _ = Task.Run(async () =>
    {
        while (!cts.IsCancellationRequested)
        {
            try
            {
                TcpClient uc = await upstreamListener.AcceptTcpClientAsync(cts.Token);
                _ = Task.Run(async () =>
                {
                    using (uc)
                    using (NetworkStream unet = uc.GetStream())
                    {
                        var r = new BufferedHttpStream(unet);
                        HttpRequestHead? req = await HttpParser.ReadRequestHeadAsync(r, cts.Token);
                        if (req == null) return;
                        if (req.Method.Equals("CONNECT", StringComparison.OrdinalIgnoreCase))
                        {
                            Interlocked.Increment(ref upstreamConnectHits);
                            using var originTcp = new TcpClient { NoDelay = true };
                            await originTcp.ConnectAsync(IPAddress.Loopback, fakeHttpsPort, cts.Token);
                            await unet.WriteAsync("HTTP/1.1 200 Connection Established\r\n\r\n"u8.ToArray(), cts.Token);
                            await unet.FlushAsync(cts.Token);
                            await TunnelRelay.RelayAsync(r.DetachAsStream(), originTcp.GetStream(), cts.Token);
                        }
                        else
                        {
                            Interlocked.Increment(ref upstreamHttpHits);
                            using var originTcp = new TcpClient { NoDelay = true };
                            await originTcp.ConnectAsync(IPAddress.Loopback, fakeHttpPort, cts.Token);
                            using NetworkStream onet = originTcp.GetStream();
                            var u = new Uri(req.Target);
                            await onet.WriteAsync(req.Serialize(overrideTarget: u.PathAndQuery, stripProxyHeaders: true), cts.Token);
                            await onet.FlushAsync(cts.Token);
                            await onet.CopyToAsync(unet, cts.Token);
                        }
                    }
                });
            }
            catch { break; }
        }
    });

    try
    {
        using var ca = new CertificateAuthority();
        using X509Certificate2 root = ca.CreateNewRoot();
        string simulatedProcess = "RocketLeague";

        UpstreamProxyConfig upstreamCfg = UpstreamProxyConfig.ParseWindowsProxySettings(
            proxyEnabled: true,
            proxyServer: $"127.0.0.1:{upstreamPort}",
            proxyOverride: "<local>;*.direct.invalid",
            localListenPort: 8866);

        // Verify bypass rules & self-loopback protection
        Check(upstreamCfg.ResolveFor("api.epicgames.dev", true, 8866)?.Port == upstreamPort, "Upstream must apply to Epic host");
        Check(upstreamCfg.ResolveFor("bypass.direct.invalid", true, 8866) == null, "Wildcard ProxyOverride must bypass upstream");
        Check(upstreamCfg.ResolveFor("localhost", true, 8866) == null, "<local> ProxyOverride must bypass upstream");
        UpstreamProxyConfig selfCfg = UpstreamProxyConfig.ParseWindowsProxySettings(true, "127.0.0.1:8866", null, 8866);
        Check(selfCfg.ResolveFor("api.epicgames.dev", true, 8866) == null, "Self loopback proxy must be ignored");

        using var chainedProxy = new ProxyServer(ca, upstreamCfg)
        {
            UpstreamCertificateValidation = (_, cert, _, _) =>
                cert != null && new X509Certificate2(cert).Thumbprint == originCert.Thumbprint,
            ProcessResolverOverride = _ => (4242, simulatedProcess)
        };
        NameSpoofingProxy.AttachHandlers(chainedProxy);
        chainedProxy.Start(0);

        // 3a. Normal game HTTPS request chains through upstream proxy and gets rewritten.
        var gameResp = await SendThroughProxyAsync(
            chainedProxy.ListenPort, "api.epicgames.dev",
            $"/epic/id/v2/sdk/accounts?accountId={MineId}&case=3", true, root);
        Check(gameResp.PeerThumbprint != originCert.Thumbprint && gameResp.VerifiedAgainstRoot,
            "Game request via upstream must be MITM decrypted");
        Check(gameResp.Body.SequenceEqual(expectedAccountsBytes), "Game request via upstream must be rewritten");
        Check(Volatile.Read(ref upstreamConnectHits) == 1, "Game request must chain through upstream CONNECT proxy");

        // 3b. Non-Epic HTTPS tunnel chains through upstream proxy untouched.
        var tunnelResp = await SendThroughProxyAsync(
            chainedProxy.ListenPort, "example.invalid", "/secret?case=17", true, root);
        Check(tunnelResp.PeerThumbprint == originCert.Thumbprint, "Non-Epic tunnel via upstream must not be decrypted");
        Check(Volatile.Read(ref upstreamConnectHits) == 2, "Non-Epic tunnel must chain through upstream CONNECT proxy");

        // 3c. Plain HTTP chains through upstream proxy untouched.
        var plainResp = await SendThroughProxyAsync(
            chainedProxy.ListenPort, "example.invalid", "/plain-ping?case=16", false);
        Check(Encoding.UTF8.GetString(plainResp.Body) == "hello plain http", "Plain HTTP via upstream mismatch");
        Check(Volatile.Read(ref upstreamHttpHits) == 1, "Plain HTTP must chain through upstream proxy");

        chainedProxy.Stop();

        // 3d. EpicGamesLauncher / EpicWebHelper / EpicGamesUpdater bypasses BOTH decryption AND upstream gateway!
        foreach (string launcherProc in new[] { "EpicGamesLauncher", "EpicWebHelper", "EpicGamesUpdater" })
        {
            bool sawBypassFlag = false;
            int hitsBefore = Volatile.Read(ref upstreamConnectHits);
            using var launcherProxy = new ProxyServer(ca, upstreamCfg)
            {
                DialOriginOverride = async (_, _, _, bypassGateway, ct) =>
                {
                    sawBypassFlag = bypassGateway;
                    var tcp = new TcpClient { NoDelay = true };
                    await tcp.ConnectAsync(IPAddress.Loopback, fakeHttpsPort, ct);
                    return tcp.GetStream();
                },
                ProcessResolverOverride = _ => (7777, launcherProc)
            };
            NameSpoofingProxy.AttachHandlers(launcherProxy);
            launcherProxy.Start(0);

            var launcherResp = await SendThroughProxyAsync(
                launcherProxy.ListenPort, "api.epicgames.dev",
                $"/epic/id/v2/sdk/accounts?accountId={MineId}&accountId={OtherId}&case=2", true, root);
            Check(launcherResp.PeerThumbprint == originCert.Thumbprint,
                $"[{launcherProc}] must get blind tunnel with untouched origin certificate");
            Check(launcherResp.Body.SequenceEqual(utf8Accounts),
                $"[{launcherProc}] response body must NOT be rewritten");
            Check(sawBypassFlag, $"[{launcherProc}] must set BypassGateway = true");
            Check(Volatile.Read(ref upstreamConnectHits) == hitsBefore,
                $"[{launcherProc}] must NOT hit upstream proxy");

            launcherProxy.Stop();
        }
    }
    finally
    {
        upstreamListener.Stop();
    }
}

// --- Test Group 4: Certificate identity save/load & legacy BCCertMaker DPAPI compatibility ---
{
    string tempDir = Path.Combine(Path.GetTempPath(), "rs-equiv-cert-" + Guid.NewGuid().ToString("N"));
    Directory.CreateDirectory(tempDir);
    try
    {
        string dpapiPath = Path.Combine(tempDir, "root-identity.dpapi");
        string markerPath = Path.Combine(tempDir, "created-root.thumbprint");

        string createdThumbprint;
        using (var ca1 = new CertificateAuthority())
        {
            using var root1 = ca1.CreateNewRoot();
            createdThumbprint = root1.Thumbprint;
            File.WriteAllText(markerPath, createdThumbprint);
            CertificateIdentityStore.Save(dpapiPath, ca1);
            byte[] encrypted = File.ReadAllBytes(dpapiPath);
            Check(encrypted.AsSpan().IndexOf(root1.RawData) < 0, "Root cert must be DPAPI encrypted on disk");
        }

        using (var ca2 = new CertificateAuthority())
        {
            CertificateIdentityStore.Load(dpapiPath, markerPath, ca2);
            using var root2 = ca2.GetRootCertificateCopy();
            Check(root2 != null && root2.Thumbprint == createdThumbprint, "Reloaded root must keep exact thumbprint");
            var leaf = ca2.GetOrCreateLeafCertificate("api.epicgames.dev");
            Check(leaf.HasPrivateKey && leaf.Issuer == root2!.Subject, "Reloaded root must issue valid leaf cert");
        }

        if (!string.IsNullOrEmpty(legacyDpapiPath) && !string.IsNullOrEmpty(legacyThumbprintPath))
        {
            string expectedLegacyThumbprint = File.ReadAllText(legacyThumbprintPath).Trim();
            using var legacyCa = new CertificateAuthority();
            CertificateIdentityStore.Load(legacyDpapiPath, legacyThumbprintPath, legacyCa);
            using var legacyRoot = legacyCa.GetRootCertificateCopy();
            Check(legacyRoot != null && legacyRoot.Thumbprint.Equals(expectedLegacyThumbprint, StringComparison.OrdinalIgnoreCase),
                "Legacy BCCertMaker DPAPI root must load with exact same thumbprint");
            var legacyLeaf = legacyCa.GetOrCreateLeafCertificate("api.epicgames.dev");
            using var chain = new X509Chain();
            chain.ChainPolicy.TrustMode = X509ChainTrustMode.CustomRootTrust;
            chain.ChainPolicy.CustomTrustStore.Add(legacyRoot!);
            chain.ChainPolicy.RevocationMode = X509RevocationMode.NoCheck;
            chain.ChainPolicy.DisableCertificateDownloads = true;
            Check(chain.Build(legacyLeaf), "Leaf signed by legacy BCCertMaker root must chain cleanly");
            Console.WriteLine($"PASS: legacy BCCertMaker DPAPI root loaded with identical thumbprint {legacyRoot!.Thumbprint} and signed valid TLS leaf.");
        }
    }
    finally
    {
        Directory.Delete(tempDir, true);
    }
}

// --- Test Group 5: Real Windows GetExtendedTcpTable loopback PID lookup ---
{
    var probeListener = new TcpListener(IPAddress.Loopback, 0);
    probeListener.Start();
    try
    {
        int probePort = ((IPEndPoint)probeListener.LocalEndpoint).Port;
        using var client = new TcpClient { NoDelay = true };
        ValueTask connectTask = client.ConnectAsync(IPAddress.Loopback, probePort, cts.Token);
        using TcpClient accepted = await probeListener.AcceptTcpClientAsync(cts.Token);
        await connectTask;
        int? pid = ProcessLookup.GetClientProcessId(accepted);
        Check(pid == Environment.ProcessId,
            $"ProcessLookup returned PID {pid?.ToString() ?? "null"}, expected current process {Environment.ProcessId}");
        string? procName = ProcessLookup.TryGetProcessName(pid);
        Check(!string.IsNullOrWhiteSpace(procName), "ProcessLookup.TryGetProcessName returned empty");
    }
    finally
    {
        probeListener.Stop();
    }
}

cts.Cancel();
httpsListener.Stop();
httpListener.Stop();
NameSpoofingProxy.ConfigureRulesForTest(null, null, Array.Empty<FakeFriendEntry>());

Console.WriteLine($"PASS: {checks} equivalence, tunneling, upstream chaining, keep-alive, and certificate checks passed (baseline={(baselineByName != null ? "compared" : "built-in")}); no network, trust store, or proxy settings modified.");
