// RocketSwap menu-ribbon helper.
//
// Rocket League's in-menu ad "ribbon" is a JPEG it downloads from
// rl-cdn.psyonix.com/Ads/Prod/<ver>/<name>ribb.jpg and caches locally. That
// cached file is wrapped in a UE3 container with a proprietary checksum, so it
// can't be hand-edited. This tool instead intercepts the download: it redirects
// rl-cdn.psyonix.com to a local HTTPS listener (hosts file + trusted cert),
// serves the RocketSwap banner for any *ribb.jpg ad request, and passes every
// other request through to the real CDN untouched. Rocket League then caches the
// banner itself (computing its own valid checksum) and shows it as its own ad.
//
// RocketSwap starts this helper immediately before launching Rocket League.
// Everything is removed when the game exits or RocketSwap asks it to stop.
//
// Adapted from the proven cert/hosts/cleanup logic in TitleCatalogProxy.cs.

using System.Net;
using System.Net.Http;
using System.Net.Security;
using System.Net.Sockets;
using System.Security.Authentication;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Security.Principal;
using System.Text;
using System.Diagnostics;

const string Host = "rl-cdn.psyonix.com";
const int HttpsPort = 443;
const string HostsStart = "# === RocketSwap banner proxy begin ===";
const string HostsEnd = "# === RocketSwap banner proxy end ===";
const string CertOid = "2.25.11567408693616370001"; // marks our short-lived cert
const string StopEventName = @"Local\RocketSwapRS.BannerProxy.Stop";
const int MaxHeaderBytes = 64 * 1024;

string dataDir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "RocketSwapRS");
string bannerPath = args.Length > 0 ? Path.GetFullPath(args[0]) : Path.Combine(AppContext.BaseDirectory, "banner-ribbon.jpg");
string readyPath = Path.Combine(dataDir, "BannerProxy", "ready");
string webCache = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments),
    "My Games", "Rocket League", "TAGame", "Cache", "WebCache");

Directory.CreateDirectory(dataDir);
void Info(string m) { RocketSwap.PublicErrors.FromStatus("Banner", m); }

if (args.Length > 0 && args[0].Equals("cleanup", StringComparison.OrdinalIgnoreCase))
{
    try { using var stop = EventWaitHandle.OpenExisting(StopEventName); stop.Set(); } catch { }
    RemoveHostsBlock();
    RemoveMarkedCertificates();
    try { File.Delete(readyPath); } catch { }
    Flush();
    return 0;
}

if (!IsAdmin()) { Info("ERROR: run this as administrator (it edits the hosts file + trusts a temp cert)."); return 1; }
if (!File.Exists(bannerPath)) { Info($"ERROR: banner image not found at {bannerPath}"); return 1; }

byte[] banner = File.ReadAllBytes(bannerPath);
Info($"Loaded banner: {banner.Length} bytes from {bannerPath}");

// Resolve the real CDN IPs BEFORE redirecting the hostname, so passthrough can
// reach the genuine CDN without looping back into our own listener.
IPAddress[] upstream = Dns.GetHostAddresses(Host)
    .Where(a => !IPAddress.IsLoopback(a))
    .OrderBy(a => a.AddressFamily == AddressFamily.InterNetwork ? 0 : 1)
    .ToArray();
if (upstream.Length == 0) { Info("ERROR: could not resolve the real rl-cdn.psyonix.com."); return 1; }
Info($"Real CDN resolved: {string.Join(", ", upstream.Select(a => a.ToString()))}");

X509Certificate2 cert = CreateAndTrustCert();
Info("Trusted a temporary certificate for rl-cdn.psyonix.com.");

using var http = new HttpClient(new SocketsHttpHandler
{
    UseProxy = false,
    AllowAutoRedirect = false,
    AutomaticDecompression = DecompressionMethods.None,
    ConnectTimeout = TimeSpan.FromSeconds(12),
    ConnectCallback = async (ctx, ct) =>
    {
        Exception? last = null;
        foreach (IPAddress ip in upstream)
        {
            var c = new TcpClient(ip.AddressFamily);
            try { await c.ConnectAsync(ip, ctx.DnsEndPoint.Port, ct); return c.GetStream(); }
            catch (Exception ex) { last = ex; c.Dispose(); }
        }
        throw new HttpRequestException("Could not reach the real CDN.", last);
    }
}) { Timeout = TimeSpan.FromSeconds(25) };

var cts = new CancellationTokenSource();
var listener = new TcpListener(IPAddress.Loopback, HttpsPort);
using var stopEvent = new EventWaitHandle(false, EventResetMode.ManualReset, StopEventName);
stopEvent.Reset();
bool cleaned = false;

void Cleanup()
{
    if (cleaned) return;
    cleaned = true;
    try { RemoveHostsBlock(); Flush(); } catch { }
    try { RemoveCert(cert); } catch { }
    try { File.Delete(readyPath); } catch { }
    try { listener.Stop(); } catch { }
    Info("Restored hosts file and removed the temporary certificate.");
}
AppDomain.CurrentDomain.ProcessExit += (_, _) => Cleanup();
Console.CancelKeyPress += (_, e) => { e.Cancel = true; cts.Cancel(); };

try
{
    listener.Start(32);
    ClearCachedRibbons();
    AddHostsBlock();
    Flush();
    Directory.CreateDirectory(Path.GetDirectoryName(readyPath)!);
    File.WriteAllText(readyPath, Environment.ProcessId.ToString());
    Info("Banner proxy running. Launch Rocket League — the bottom ad ribbon will show the RocketSwap banner.");
    Info("The helper will restore Windows networking when Rocket League closes.");

    _ = Task.Run(async () =>
    {
        while (!cts.IsCancellationRequested)
        {
            TcpClient client;
            try { client = await listener.AcceptTcpClientAsync(cts.Token); }
            catch { return; }
            _ = Task.Run(() => Handle(client, cts.Token));
        }
    });

    // Run until Ctrl+C, or exit shortly after Rocket League closes if it was seen.
    bool sawGame = false;
    while (!cts.IsCancellationRequested)
    {
        if (stopEvent.WaitOne(0)) break;
        bool running = Process.GetProcessesByName("RocketLeague").Length > 0;
        sawGame |= running;
        if (sawGame && !running) { Info("Rocket League closed — shutting down."); break; }
        await Task.Delay(1000);
    }
}
finally { Cleanup(); }
return 0;

// ---- request handling ---------------------------------------------------

async Task Handle(TcpClient client, CancellationToken token)
{
    using (client)
    using (var ssl = new SslStream(client.GetStream(), false))
    {
        try
        {
            await ssl.AuthenticateAsServerAsync(new SslServerAuthenticationOptions
            {
                ServerCertificate = cert,
                EnabledSslProtocols = SslProtocols.Tls12 | SslProtocols.Tls13,
                CertificateRevocationCheckMode = X509RevocationMode.NoCheck
            }, token);

            (string method, string path, List<KeyValuePair<string, string>> headers, byte[] body) = await ReadRequest(ssl, token);
            if (method.Length == 0) return;

            string cleanPath = path.Split('?')[0];
            bool isRibbon = cleanPath.IndexOf("/Ads/", StringComparison.OrdinalIgnoreCase) >= 0 &&
                            cleanPath.IndexOf("ribb", StringComparison.OrdinalIgnoreCase) >= 0 &&
                            cleanPath.EndsWith(".jpg", StringComparison.OrdinalIgnoreCase);

            if (isRibbon)
            {
                Info($"Serving RocketSwap banner for {cleanPath}");
                await WriteRaw(ssl, 200, "OK", "image/jpeg", method == "HEAD" ? Array.Empty<byte>() : banner, banner.Length, token);
                return;
            }

            // Passthrough everything else to the genuine CDN.
            using var req = new HttpRequestMessage(new HttpMethod(method), $"https://{Host}{path}")
            { Version = HttpVersion.Version11, VersionPolicy = HttpVersionPolicy.RequestVersionExact };
            if (body.Length > 0) req.Content = new ByteArrayContent(body);
            foreach (var h in headers)
            {
                if (Skip(h.Key)) continue;
                if (!req.Headers.TryAddWithoutValidation(h.Key, h.Value))
                    req.Content?.Headers.TryAddWithoutValidation(h.Key, h.Value);
            }
            using HttpResponseMessage resp = await http.SendAsync(req, HttpCompletionOption.ResponseHeadersRead, token);
            byte[] respBody = resp.Content == null ? Array.Empty<byte>() : await resp.Content.ReadAsByteArrayAsync(token);
            string ctype = resp.Content?.Headers.ContentType?.ToString() ?? "application/octet-stream";
            await WriteRaw(ssl, (int)resp.StatusCode, resp.ReasonPhrase ?? "", ctype, method == "HEAD" ? Array.Empty<byte>() : respBody, respBody.Length, token);
        }
        catch (Exception ex) when (ex is not OperationCanceledException) { Info("request error: " + ex.Message); }
    }
}

static bool Skip(string name) =>
    name.Equals("Host", StringComparison.OrdinalIgnoreCase) ||
    name.Equals("Connection", StringComparison.OrdinalIgnoreCase) ||
    name.Equals("Content-Length", StringComparison.OrdinalIgnoreCase) ||
    name.Equals("Transfer-Encoding", StringComparison.OrdinalIgnoreCase) ||
    name.Equals("Accept-Encoding", StringComparison.OrdinalIgnoreCase);

async Task<(string, string, List<KeyValuePair<string, string>>, byte[])> ReadRequest(Stream s, CancellationToken token)
{
    var buf = new MemoryStream(); byte[] one = new byte[1]; int term = 0;
    while (buf.Length < MaxHeaderBytes)
    {
        int r = await s.ReadAsync(one.AsMemory(0, 1), token);
        if (r == 0) return ("", "", new(), Array.Empty<byte>());
        byte v = one[0]; buf.WriteByte(v);
        term = (term, v) switch { (0, 13) => 1, (1, 10) => 2, (2, 13) => 3, (3, 10) => 4, (_, 13) => 1, _ => 0 };
        if (term == 4) break;
    }
    string[] lines = Encoding.ASCII.GetString(buf.ToArray()).Split("\r\n");
    string[] rl = (lines.FirstOrDefault() ?? "").Split(' ', 3, StringSplitOptions.RemoveEmptyEntries);
    if (rl.Length != 3) return ("", "", new(), Array.Empty<byte>());
    var headers = new List<KeyValuePair<string, string>>(); int len = 0;
    foreach (string line in lines.Skip(1))
    {
        if (line.Length == 0) break;
        int c = line.IndexOf(':'); if (c <= 0) continue;
        string n = line[..c].Trim(), val = line[(c + 1)..].Trim();
        headers.Add(new(n, val));
        if (n.Equals("Content-Length", StringComparison.OrdinalIgnoreCase)) int.TryParse(val, out len);
    }
    byte[] body = new byte[Math.Max(0, len)]; int off = 0;
    while (off < body.Length) { int r = await s.ReadAsync(body.AsMemory(off), token); if (r == 0) break; off += r; }
    return (rl[0], rl[1], headers, body);
}

async Task WriteRaw(Stream s, int status, string reason, string contentType, byte[] body, int len, CancellationToken token)
{
    var sb = new StringBuilder();
    sb.Append("HTTP/1.1 ").Append(status).Append(' ').Append(reason.Replace("\r", "").Replace("\n", "")).Append("\r\n");
    sb.Append("Content-Type: ").Append(contentType).Append("\r\n");
    sb.Append("Content-Length: ").Append(len).Append("\r\n");
    sb.Append("Connection: close\r\n\r\n");
    await s.WriteAsync(Encoding.ASCII.GetBytes(sb.ToString()).AsMemory(), token);
    if (body.Length > 0) await s.WriteAsync(body.AsMemory(), token);
    await s.FlushAsync(token);
}

// ---- cache / hosts / cert -----------------------------------------------

void ClearCachedRibbons()
{
    try
    {
        if (!Directory.Exists(webCache)) return;
        int n = 0;
        foreach (string f in Directory.GetFiles(webCache))
        {
            string dec;
            try { dec = Encoding.UTF8.GetString(Convert.FromBase64String(Path.GetFileName(f))); } catch { continue; }
            string stem = Path.GetFileNameWithoutExtension(dec);
            bool ribbon = stem.EndsWith("ribb", StringComparison.OrdinalIgnoreCase) ||
                          stem.EndsWith("ri", StringComparison.OrdinalIgnoreCase);
            if (ribbon && dec.IndexOf("/Ads/", StringComparison.OrdinalIgnoreCase) >= 0)
            { try { File.Delete(f); n++; } catch { } }
        }
        Info($"Cleared {n} cached ad ribbon(s) so Rocket League re-fetches through the proxy.");
    }
    catch { }
}

string HostsPath() => Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "drivers", "etc", "hosts");

void AddHostsBlock()
{
    string p = HostsPath(); string text = File.Exists(p) ? File.ReadAllText(p) : "";
    text = StripHostsBlock(text);
    string sep = text.Contains("\r\n") ? "\r\n" : "\n";
    File.WriteAllText(p, text.TrimEnd('\r', '\n') + sep + HostsStart + sep + "127.0.0.1 " + Host + sep + HostsEnd + sep, new UTF8Encoding(false));
}

void RemoveHostsBlock()
{
    string p = HostsPath(); if (!File.Exists(p)) return;
    File.WriteAllText(p, StripHostsBlock(File.ReadAllText(p)), new UTF8Encoding(false));
}

string StripHostsBlock(string text)
{
    if (string.IsNullOrEmpty(text)) return text ?? "";
    var keep = new List<string>(); bool inBlock = false;
    foreach (string line in text.Split('\n'))
    {
        string t = line.TrimEnd('\r').Trim();
        if (t == HostsStart) { inBlock = true; continue; }
        if (t == HostsEnd) { inBlock = false; continue; }
        if (inBlock) continue;
        // also drop any stray direct redirect of our host
        string active = line.Split('#')[0].Trim();
        string[] f = active.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
        if (f.Length == 2 && f[0] == "127.0.0.1" && f[1].Equals(Host, StringComparison.OrdinalIgnoreCase)) continue;
        keep.Add(line.TrimEnd('\r'));
    }
    return string.Join("\n", keep);
}

X509Certificate2 CreateAndTrustCert()
{
    DateTimeOffset now = DateTimeOffset.UtcNow;
    using RSA key = RSA.Create(2048);
    var reqc = new CertificateRequest("CN=" + Host, key, HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1);
    var san = new SubjectAlternativeNameBuilder(); san.AddDnsName(Host); reqc.CertificateExtensions.Add(san.Build());
    reqc.CertificateExtensions.Add(new X509BasicConstraintsExtension(false, false, 0, true));
    reqc.CertificateExtensions.Add(new X509KeyUsageExtension(X509KeyUsageFlags.DigitalSignature | X509KeyUsageFlags.KeyEncipherment, true));
    reqc.CertificateExtensions.Add(new X509EnhancedKeyUsageExtension(new OidCollection { new Oid("1.3.6.1.5.5.7.3.1") }, true));
    reqc.CertificateExtensions.Add(new X509SubjectKeyIdentifierExtension(reqc.PublicKey, false));
    reqc.CertificateExtensions.Add(new X509Extension(new Oid(CertOid), new byte[] { 0x05, 0x00 }, false));
    using X509Certificate2 mem = reqc.CreateSelfSigned(now.AddMinutes(-5), now.AddDays(1));
    string pw = Convert.ToHexString(RandomNumberGenerator.GetBytes(24));
    byte[] pfx = mem.Export(X509ContentType.Pkcs12, pw);
    X509Certificate2 server = X509CertificateLoader.LoadPkcs12(pfx, pw, X509KeyStorageFlags.UserKeySet);
    CryptographicOperations.ZeroMemory(pfx);
    byte[] pub = server.Export(X509ContentType.Cert);
    foreach (StoreLocation loc in new[] { StoreLocation.LocalMachine, StoreLocation.CurrentUser })
    {
        using var store = new X509Store(StoreName.Root, loc);
        store.Open(OpenFlags.ReadWrite);
        using var pubCert = X509CertificateLoader.LoadCertificate(pub);
        store.Add(pubCert);
    }
    return server;
}

void RemoveCert(X509Certificate2 server)
{
    string thumb = server.Thumbprint;
    foreach (StoreLocation loc in new[] { StoreLocation.LocalMachine, StoreLocation.CurrentUser })
    {
        try
        {
            using var store = new X509Store(StoreName.Root, loc);
            store.Open(OpenFlags.ReadWrite);
            foreach (X509Certificate2 c in store.Certificates.Find(X509FindType.FindByThumbprint, thumb, false))
            { store.Remove(c); c.Dispose(); }
        }
        catch { }
    }
}

void RemoveMarkedCertificates()
{
    foreach (StoreLocation loc in new[] { StoreLocation.LocalMachine, StoreLocation.CurrentUser })
    {
        try
        {
            using var store = new X509Store(StoreName.Root, loc);
            store.Open(OpenFlags.ReadWrite);
            var marked = store.Certificates.Cast<X509Certificate2>()
                .Where(c => c.Extensions.Cast<X509Extension>().Any(e => e.Oid?.Value == CertOid))
                .ToArray();
            foreach (X509Certificate2 c in marked)
            {
                store.Remove(c);
                c.Dispose();
            }
        }
        catch { }
    }
}

static bool IsAdmin()
{
    try { using var id = WindowsIdentity.GetCurrent(); return new WindowsPrincipal(id).IsInRole(WindowsBuiltInRole.Administrator); }
    catch { return false; }
}

void Flush()
{
    try
    {
        using Process? p = Process.Start(new ProcessStartInfo
        { FileName = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "ipconfig.exe"),
          Arguments = "/flushdns", UseShellExecute = false, CreateNoWindow = true });
        p?.WaitForExit(5000);
    }
    catch { }
}
