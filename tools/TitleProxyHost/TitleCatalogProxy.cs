using Newtonsoft.Json;
using Newtonsoft.Json.Linq;
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Security;
using System.Net.Sockets;
using System.Security.Authentication;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Security.Principal;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;

namespace Rocket_Swap
{
    internal sealed class TitleCatalogSwap
    {
        public string SourceId { get; set; } = "";
        public string SourceText { get; set; } = "";
        public string VisualId { get; set; } = "";
        public string VisualText { get; set; } = "";
        public string VisualCategory { get; set; } = "";
        public string VisualColor { get; set; } = "";
        public string VisualGlow { get; set; } = "";
        public int VisualSortPriority { get; set; }
    }

    internal sealed class ArenaThemeSwap { public bool Enabled { get; set; } public string Name { get; set; } = "Neon Split"; public string BlueColor { get; set; } = "#00C8FF"; public string OrangeColor { get; set; } = "#FF2D91"; }
    internal sealed class PlaylistReskinSwap { public bool Enabled { get; set; } public int PlaylistId { get; set; } = 11; public string Name { get; set; } = "RocketSwap Doubles"; public string Description { get; set; } = "Custom local playlist presentation by RocketSwap."; }
    internal sealed class ExtendedCameraSwap { public bool Enabled { get; set; } }
    internal sealed class MainMenuBackgroundSwap { public bool Enabled { get; set; } public bool Extra { get; set; } public string ID { get; set; } = "MMBG_FuturaNight"; }
    internal sealed class LocalLoadoutOverrideConfig
    {
        public bool Enabled { get; set; }
        public List<int> ProductIds { get; set; } = new List<int>();
        public List<int> PaintFinishIds { get; set; } = new List<int>();
    }
    internal sealed class CatalogProxyConfig
    {
        public bool DiscoveryCapture { get; set; }
        public bool LiveInventoryEnabled { get; set; }
        public List<TitleCatalogSwap> Titles { get; set; } = new List<TitleCatalogSwap>();
        public List<TitleCatalogSwap> CustomTitles { get; set; } = new List<TitleCatalogSwap>();
        public ArenaThemeSwap ArenaTheme { get; set; } = new ArenaThemeSwap();
        public PlaylistReskinSwap PlaylistReskin { get; set; } = new PlaylistReskinSwap();
        public ExtendedCameraSwap ExtendedCamera { get; set; } = new ExtendedCameraSwap();
        public MainMenuBackgroundSwap MainMenuBackground { get; set; } = new MainMenuBackgroundSwap();
        public LocalLoadoutOverrideConfig LocalLoadoutOverride { get; set; } = new LocalLoadoutOverrideConfig();
        [JsonIgnore] public bool HasChanges => LiveInventoryEnabled || Titles.Count > 0 || CustomTitles.Count > 0 || ArenaTheme.Enabled ||
                                               ExtendedCamera.Enabled || MainMenuBackground.Enabled ||
                                               (LocalLoadoutOverride.Enabled && LocalLoadoutOverride.ProductIds.Count > 0);
        public static CatalogProxyConfig Parse(string json) { JToken root = JToken.Parse(json); if (root is JArray legacy) return new CatalogProxyConfig { Titles = legacy.ToObject<List<TitleCatalogSwap>>() ?? new List<TitleCatalogSwap>() }; return root.ToObject<CatalogProxyConfig>() ?? new CatalogProxyConfig(); }
    }

    /// <summary>
    /// Launch-scoped reverse HTTPS proxy for Rocket League's signed BattleCars catalog.
    /// Only config.psynet.gg is redirected, and only PlayerTitleConfig entries are changed.
    /// </summary>
    internal static class TitleCatalogProxy
    {
        private const string CatalogHost = "config.psynet.gg";
        private const string LocalPsyNetOrigin = "http://127.0.0.1:8025";
        private const string BattleCarsPathMarker = "/v2/Config/BattleCars/";
        private const string HostsBlockStart = "# === Rocket Swap title proxy begin ===";
        private const string HostsBlockEnd = "# === Rocket Swap title proxy end ===";
        private const string LegacySpawnerBlockStart = "# === RocketSwap Local Spawner begin ===";
        private const string LegacySpawnerBlockEnd = "# === RocketSwap Local Spawner end ===";
        private const string LegacyCertificateCommonName = "Rocket Swap Temporary Title Proxy";
        // Keep the final 2.25 arc within Windows CryptoAPI's 64-bit limit. Larger
        // UUID-sized arcs round-trip as an extension with an empty OID, which makes
        // CertificateRequest.Create(issuerCertificate, ...) fail on .NET 10. This is
        // the low 64 bits of Rocket Swap's original marker value.
        private const string ManagedCertificateExtensionOid =
            "2.25.11567408693616369662";
        private const string SignatureHeader = "Psysignature";
        private const string ConfigSigningKey = "cqhyz50f3c3j2pxhwo6b1kypxikah0wh";
        private const int HttpsPort = 443;
        private const int MaximumRequestHeaderBytes = 64 * 1024;
        private const int MaximumRequestBodyBytes = 2 * 1024 * 1024;
        // The game reports its official inventory to RocketSwap through this proxy.
        // It never leaves this PC, and thousands of items exceed the usual limit.
        private const int MaximumLocalReportBytes = 16 * 1024 * 1024;

        private static readonly object LifecycleLock = new object();
        private static readonly object HostsLock = new object();
        private static readonly object CaptureLock = new object();
        private static readonly HashSet<string> CapturedSchemaPaths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        private static bool capturedBattleCarsSnapshot;
        private static int captureSequence;
        private static readonly UTF8Encoding Utf8NoBom = new UTF8Encoding(false);
        private static readonly StoreLocation[] TrustedRootStoreLocations =
        {
            StoreLocation.LocalMachine,
            StoreLocation.CurrentUser
        };
        private static readonly Regex ManagedHostsBlock = new Regex(
            @"(?ms)^\s*" + Regex.Escape(HostsBlockStart) + @"\s*\r?\n.*?^\s*" +
            Regex.Escape(HostsBlockEnd) + @"\s*(?:\r?\n)?",
            RegexOptions.CultureInvariant,
            TimeSpan.FromSeconds(1));
        private static readonly Regex LegacySpawnerHostsBlock = new Regex(
            @"(?ms)^\s*" + Regex.Escape(LegacySpawnerBlockStart) + @"\s*\r?\n.*?^\s*" +
            Regex.Escape(LegacySpawnerBlockEnd) + @"\s*(?:\r?\n)?",
            RegexOptions.CultureInvariant,
            TimeSpan.FromSeconds(1));

        private static readonly string DataDirectory = Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
            "RocketSwapRS",
            "TitleProxy");
        private static readonly string CertificateMarkerPath = Path.Combine(
            DataDirectory,
            "trusted-root.thumbprint");

        private static CatalogTcpServer catalogServer;
        private static Task acceptLoop;
        private static HttpClient upstreamClient;
        private static HttpClient localPsyNetClient;
        private static ProductDeliveryRelay productRelay;
        private static X509Certificate2 serverCertificate;
        private static DateTimeOffset? certificateCreatedAt;
        private static CatalogProxyConfig activeConfig = new CatalogProxyConfig();
        private static Action<string, bool> activeLog;
        private static bool started;
        private static TitleProxySessionLease sessionLease;

        static TitleCatalogProxy()
        {
            // Merely using a catalog parser or a menu helper must not clean up
            // another process's active proxy when this process exits.
            AppDomain.CurrentDomain.ProcessExit += (_, _) => { if (started) StopSilently(); };
        }

        internal static bool IsStarted
        {
            get
            {
                lock (LifecycleLock)
                    return started;
            }
        }

        internal static bool HasPendingCleanup
        {
            get
            {
                lock (LifecycleLock)
                {
                    return started ||
                           File.Exists(CertificateMarkerPath) ||
                           File.Exists(Path.Combine(DataDirectory, "openssl-endpoint.json")) ||
                           HostsContainsManagedBlock();
                }
            }
        }

        internal static void Start(
            IReadOnlyCollection<TitleCatalogSwap> swaps,
            Action<string, bool> log = null)
            => Start(new CatalogProxyConfig { Titles = (swaps ?? Array.Empty<TitleCatalogSwap>()).ToList() }, log);

        internal static void Start(CatalogProxyConfig config, Action<string, bool> log = null)
        {
            config ??= new CatalogProxyConfig();
            config.Titles = NormalizeSwaps(config.Titles);
            config.CustomTitles = ValidateCustomTitles(config.CustomTitles);
            if (!config.HasChanges)
            {
                Stop(log);
                return;
            }

            lock (LifecycleLock)
            {
                if (started)
                {
                    activeConfig = config;
                    activeLog = log;
                    if (config.LiveInventoryEnabled || config.LocalLoadoutOverride?.Enabled == true)
                        EnsureProductRelay(config.LocalLoadoutOverride?.ProductIds?.FirstOrDefault() ?? 0);
                    Log("Catalog: live proxy settings updated.", false);
                    return;
                }

                if (GameSessionGuard.IsRunning())
                    throw new InvalidOperationException("Close Rocket League, then launch it through RocketSwap to prepare items and titles. [RS-H01]");

                if (!IsAdministrator())
                {
                    throw new InvalidOperationException(
                        "The live title catalog needs administrator access to temporarily update the Windows hosts file. " +
                        "Close Rocket Swap, run it as administrator, and try the launch again.");
                }

                activeConfig = config;
                activeLog = log;
                Directory.CreateDirectory(DataDirectory);
                sessionLease = TitleProxySessionLease.TryAcquire(DataDirectory);
                if (sessionLease == null)
                    throw new InvalidOperationException("Another RocketSwap session owns the item/title proxy. Close the other instance before retrying.");
                // Reserve the real port before changing shared trust/hosts state.
                // A bind denial does not establish that another proxy owns it.
                try { catalogServer = new CatalogTcpServer(HttpsPort); }
                catch {
                    sessionLease.Dispose(); sessionLease = null;
                    throw;
                }

                try
                {
                    // Every start/cleanup path holds the same cross-process lease.
                    CleanupStaleCore(throwOnFailure: true, ownsCatalogPort: true);
                    ThrowIfUnmanagedHostsEntry();
                    IPAddress[] upstreamAddresses = ResolveUpstreamAddresses();
                    CreateAndTrustCertificates();
                    upstreamClient = CreateUpstreamClient(upstreamAddresses);
                    localPsyNetClient = new HttpClient(new SocketsHttpHandler
                    {
                        UseProxy = false,
                        AutomaticDecompression = DecompressionMethods.None,
                        AllowAutoRedirect = false,
                        ConnectTimeout = TimeSpan.FromSeconds(5)
                    }) { Timeout = TimeSpan.FromSeconds(30) };
                    if (config.LiveInventoryEnabled || config.LocalLoadoutOverride?.Enabled == true)
                        EnsureProductRelay(config.LocalLoadoutOverride?.ProductIds?.FirstOrDefault() ?? 0);
                    catalogServer.Start(HandleClientAsync, ex => Log("Titles: Catalog listener failed: " + ex, true));
                    acceptLoop = catalogServer.Completion;

                    // Prove that Schannel can acquire the generated private key and
                    // build the local chain before redirecting the game's hostname.
                    // A certificate can report HasPrivateKey=true yet still be
                    // unusable by SslStream when its key has no Windows provider info.
                    ValidateLoopbackTls();

                    AddManagedHostsBlock();
                    FlushDnsCache();

                    started = true;
                    Log(
                        $"Catalog: live signed proxy ready ({config.Titles.Count:N0} title swaps, arena {(config.ArenaTheme.Enabled ? "on" : "off")}, camera {(config.ExtendedCamera.Enabled ? "extended" : "stock")}).",
                        false);
                }
                catch
                {
                    started = false;
                    TryStopListener();
                    DisposeNetworkState();
                    try { CleanupStaleCore(throwOnFailure: false); }
                    finally { sessionLease.Dispose(); sessionLease = null; }
                    activeConfig = new CatalogProxyConfig();
                    acceptLoop = null;
                    activeLog = null;
                    throw;
                }
            }
        }

        internal static void Stop(Action<string, bool> log = null)
        {
            Task loopToWait;
            lock (LifecycleLock)
            {
                GameSessionGuard.RequireClosed();
                // A retired watchdog is a different process: it must acquire
                // ownership before removing hosts entries or certificates.
                bool transientLease = sessionLease == null;
                using var cleanupLease = transientLease ? TitleProxySessionLease.TryAcquire(DataDirectory) : null;
                if (transientLease && (cleanupLease == null || HasExternalCatalogListener())) return;
                activeLog = log ?? activeLog;
                bool hadState = started ||
                                File.Exists(CertificateMarkerPath) ||
                           File.Exists(Path.Combine(DataDirectory, "openssl-endpoint.json")) ||
                                HostsContainsManagedBlock();

                // Keep the listener and its certificate alive until the redirect has
                // definitely been removed. If hosts cleanup is denied or interrupted,
                // config.psynet.gg must not be left pointing at a dead local port.
                try
                {
                    RemoveManagedHostsBlock();
                    FlushDnsCache();
                }
                catch (Exception ex)
                {
                    throw new InvalidOperationException(
                        "Rocket Swap could not remove its config.psynet.gg hosts entry; " +
                        "the title proxy was kept running so the redirect does not point at a dead port.",
                        ex);
                }

                started = false;
                loopToWait = acceptLoop;
                TryStopListener();
                DisposeNetworkState();

                try
                {
                    CleanupStaleCore(throwOnFailure: true);
                }
                finally
                {
                    activeConfig = new CatalogProxyConfig();
                    acceptLoop = null;
                }

                if (hadState)
                    Log("Titles: Live catalog proxy stopped; hosts and certificate state were restored.", false);

                activeLog = null;
                sessionLease?.Dispose(); sessionLease = null;
            }

            if (loopToWait != null && !loopToWait.IsCompleted)
            {
                try
                {
                    loopToWait.Wait(TimeSpan.FromSeconds(2));
                }
                catch
                {
                }
            }
        }

        internal static void StopSilently()
        {
            try
            {
                Stop();
            }
            catch
            {
            }
        }

        internal static void CleanupStale()
        {
            lock (LifecycleLock)
            {
                if (started || GameSessionGuard.IsRunning()) return;
                bool transientLease = sessionLease == null;
                using var cleanupLease = transientLease ? TitleProxySessionLease.TryAcquire(DataDirectory) : null;
                if (transientLease && (cleanupLease == null || HasExternalCatalogListener())) return;
                CleanupStaleCore(throwOnFailure: true);
                sessionLease?.Dispose(); sessionLease = null;
            }
        }

        private static bool HasExternalCatalogListener()
        {
            var probe = new TcpListener(IPAddress.Loopback, HttpsPort);
            probe.Server.ExclusiveAddressUse = true;
            try { probe.Start(1); return false; }
            catch (SocketException) { return true; }
            finally { probe.Stop(); }
        }

        internal static void CheckRecoveryPorts()
        {
            foreach (int port in new[] { HttpsPort, 8025 })
            {
                using var probe = new CatalogTcpServer(port);
            }
        }

        // The watchdog runs in a separate process after RocketSwap dies. The
        // game's current connection may still be alive, but a hosts redirect to
        // the now-dead loopback listener would break future service requests.
        // Never remove a redirect while another listener owns the port.
        internal static bool ReleaseOrphanedRedirect()
        {
            lock (LifecycleLock)
            {
                if (started) return false;
                using var cleanupLease = TitleProxySessionLease.TryAcquire(DataDirectory);
                if (cleanupLease == null) return false;
                if (!File.Exists(HostsFilePath) ||
                    !File.ReadAllText(HostsFilePath).Contains(HostsBlockStart, StringComparison.Ordinal)) return true;
                TcpListener probe = null;
                try
                {
                    probe = new TcpListener(IPAddress.Loopback, HttpsPort);
                    probe.Server.ExclusiveAddressUse = true;
                    probe.Start(1);
                }
                catch (SocketException) { return false; }
                finally { try { probe?.Stop(); } catch { } }

                RemoveManagedHostsBlock();
                FlushDnsCache();
                return !File.ReadAllText(HostsFilePath).Contains(HostsBlockStart, StringComparison.Ordinal);
            }
        }

        private static List<TitleCatalogSwap> ValidateCustomTitles(IReadOnlyCollection<TitleCatalogSwap> definitions) {
            foreach (var item in definitions ?? Array.Empty<TitleCatalogSwap>()) {
                if (item == null || !Regex.IsMatch(item.SourceId ?? "", @"^RS_Custom_[0-9a-fA-F]{32}$") ||
                    item.VisualId != "custom-spawn" || string.IsNullOrWhiteSpace(item.VisualText) || item.VisualText.Length > 32 ||
                    item.VisualText.Any(char.IsControl) || !Regex.IsMatch(item.VisualColor ?? "", @"^#[0-9a-fA-F]{6}$") ||
                    !Regex.IsMatch(item.VisualGlow ?? "", @"^#[0-9a-fA-F]{6}$"))
                    throw new ArgumentException("Invalid custom title definition.");
            }
            return NormalizeSwaps(definitions);
        }

        private static List<TitleCatalogSwap> NormalizeSwaps(
            IReadOnlyCollection<TitleCatalogSwap> swaps)
        {
            List<TitleCatalogSwap> normalized = (swaps ?? Array.Empty<TitleCatalogSwap>())
                .Where(swap => swap != null)
                .Select(swap => new TitleCatalogSwap
                {
                    SourceId = (swap.SourceId ?? "").Trim(),
                    SourceText = (swap.SourceText ?? "").Trim(),
                    VisualId = (swap.VisualId ?? "").Trim(),
                    VisualText = (swap.VisualText ?? "").Trim(),
                    VisualCategory = (swap.VisualCategory ?? "").Trim(),
                    VisualColor = (swap.VisualColor ?? "").Trim(),
                    VisualGlow = (swap.VisualGlow ?? "").Trim(),
                    VisualSortPriority = swap.VisualSortPriority
                })
                .Where(swap => swap.SourceId.Length > 0 &&
                               swap.VisualId.Length > 0 &&
                               swap.VisualText.Length > 0)
                .ToList();

            foreach (IGrouping<string, TitleCatalogSwap> group in normalized
                .GroupBy(swap => swap.SourceId, StringComparer.OrdinalIgnoreCase))
            {
                List<TitleCatalogSwap> distinct = group
                    .GroupBy(
                        swap => swap.VisualId + "\0" + swap.VisualText + "\0" + swap.VisualCategory + "\0" +
                                swap.VisualColor + "\0" + swap.VisualGlow + "\0" + swap.VisualSortPriority,
                        StringComparer.OrdinalIgnoreCase)
                    .Select(item => item.First())
                    .ToList();
                if (distinct.Count > 1)
                {
                    string source = group.First().SourceText;
                    throw new InvalidOperationException(
                        $"More than one display title is selected for {(string.IsNullOrWhiteSpace(source) ? group.Key : source)}. " +
                        "Keep only one generated swap for each source title.");
                }
            }

            return normalized
                .GroupBy(swap => swap.SourceId, StringComparer.OrdinalIgnoreCase)
                .Select(group => group.Last())
                .OrderBy(swap => swap.SourceId, StringComparer.OrdinalIgnoreCase)
                .ToList();
        }

        private static IPAddress[] ResolveUpstreamAddresses()
        {
            IPAddress[] resolved;
            try
            {
                resolved = Dns.GetHostAddresses(CatalogHost);
            }
            catch (Exception ex)
            {
                throw new InvalidOperationException(
                    "Rocket Swap could not resolve config.psynet.gg before enabling the title proxy. stage=upstream_dns result=failed",
                    ex);
            }
            return UsableUpstreamAddresses(resolved);
        }

        // Loopback answers are this PC, never the real service. When every answer
        // is loopback, something on this PC redirects the name (report 31).
        internal static IPAddress[] UsableUpstreamAddresses(IPAddress[] resolved)
        {
            IPAddress[] usable = resolved
                .Where(address => !IPAddress.IsLoopback(address) && !address.Equals(IPAddress.Any) &&
                                  !address.Equals(IPAddress.IPv6Any))
                .OrderBy(address => address.AddressFamily == AddressFamily.InterNetwork ? 0 : 1)
                .ToArray();
            if (usable.Length > 0) return usable;
            int local = resolved.Length - usable.Length;
            throw new InvalidOperationException(
                "The real config.psynet.gg address could not be resolved. " +
                (resolved.Length > 0 && local == resolved.Length
                    ? "stage=upstream_dns result=local_only answers=" + resolved.Length
                    : "stage=upstream_dns result=empty answers=0"));
        }

        private static HttpClient CreateUpstreamClient(IReadOnlyList<IPAddress> addresses)
        {
            var handler = new SocketsHttpHandler
            {
                UseProxy = false,
                AutomaticDecompression = DecompressionMethods.None,
                AllowAutoRedirect = false,
                ConnectTimeout = TimeSpan.FromSeconds(12),
                PooledConnectionLifetime = TimeSpan.FromMinutes(2),
                ConnectCallback = async (context, token) =>
                {
                    Exception lastError = null;
                    foreach (IPAddress address in addresses)
                    {
                        var client = new TcpClient(address.AddressFamily);
                        try
                        {
                            await client.ConnectAsync(address, context.DnsEndPoint.Port, token).ConfigureAwait(false);
                            return client.GetStream();
                        }
                        catch (Exception ex)
                        {
                            lastError = ex;
                            client.Dispose();
                        }
                    }

                    throw new HttpRequestException(
                        "Could not connect to the verified config.psynet.gg upstream.",
                        lastError);
                }
            };

            return new HttpClient(handler, disposeHandler: true)
            {
                Timeout = TimeSpan.FromSeconds(25)
            };
        }

        private static void CreateAndTrustCertificates()
        {
            DateTimeOffset now = DateTimeOffset.UtcNow;
            certificateCreatedAt = now;
            using RSA endpointKey = RSA.Create(2048);
            var endpointRequest = new CertificateRequest(
                "CN=" + CatalogHost,
                endpointKey,
                HashAlgorithmName.SHA256,
                RSASignaturePadding.Pkcs1);
            var san = new SubjectAlternativeNameBuilder();
            san.AddDnsName(CatalogHost);
            endpointRequest.CertificateExtensions.Add(san.Build());
            endpointRequest.CertificateExtensions.Add(new X509BasicConstraintsExtension(false, false, 0, true));
            endpointRequest.CertificateExtensions.Add(new X509KeyUsageExtension(
                X509KeyUsageFlags.DigitalSignature | X509KeyUsageFlags.KeyEncipherment,
                true));
            endpointRequest.CertificateExtensions.Add(new X509EnhancedKeyUsageExtension(
                new OidCollection { new Oid("1.3.6.1.5.5.7.3.1") },
                true));
            endpointRequest.CertificateExtensions.Add(new X509SubjectKeyIdentifierExtension(endpointRequest.PublicKey, false));
            endpointRequest.CertificateExtensions.Add(new X509Extension(
                new Oid(ManagedCertificateExtensionOid),
                new byte[] { 0x05, 0x00 },
                critical: false));

            // Trust only the exact config.psynet.gg endpoint certificate instead of
            // creating a general-purpose CA plus a revocable leaf. Rocket League asks
            // Schannel for online revocation checking and rejects a CA-issued leaf
            // without a CRL distribution point (CRYPT_E_NO_REVOCATION_CHECK). A
            // directly trusted, self-signed endpoint is the one-element trust anchor,
            // so there is no non-root certificate whose revocation must be checked.
            using X509Certificate2 inMemoryCertificate = endpointRequest.CreateSelfSigned(
                now.AddMinutes(-5),
                now.AddDays(1));

            // CreateSelfSigned can leave the key purely in memory. On Windows,
            // Schannel can then reject it as a TLS server credential even though
            // HasPrivateKey is true. A PKCS#12 round-trip into the user key set gives
            // the certificate the provider metadata SslStream requires. Do not use
            // EphemeralKeySet here; disposal removes this temporary imported key.
            string keyPassword = Convert.ToHexString(RandomNumberGenerator.GetBytes(24));
            byte[] pkcs12 = inMemoryCertificate.Export(X509ContentType.Pkcs12, keyPassword);
            try
            {
                serverCertificate = X509CertificateLoader.LoadPkcs12(
                    pkcs12,
                    keyPassword,
                    X509KeyStorageFlags.UserKeySet);
            }
            finally
            {
                CryptographicOperations.ZeroMemory(pkcs12);
            }

            if (!serverCertificate.HasPrivateKey)
                throw new InvalidOperationException("The temporary title-proxy certificate did not retain its private key.");
            using (RSA privateKey = serverCertificate.GetRSAPrivateKey())
            {
                if (privateKey == null)
                    throw new InvalidOperationException("The temporary title-proxy RSA key could not be opened.");
            }

            string thumbprint = NormalizeThumbprint(serverCertificate.Thumbprint);
            if (thumbprint.Length != 40)
                throw new InvalidOperationException("The temporary title-proxy certificate had an invalid thumbprint.");

            // Record the exact certificate before trusting it. If store insertion or
            // any later startup step fails, the normal rollback path can still remove
            // only this certificate by thumbprint.
            WriteCertificateMarker(thumbprint);
            // Rocket League's catalog HTTP stack resolves trust from the machine
            // root store, while other clients involved in the launch can use the
            // current-user store. Trust this exact short-lived endpoint in both and
            // keep one exact thumbprint marker so every rollback path can remove it.
            byte[] publicCertificateBytes = serverCertificate.Export(X509ContentType.Cert);
            foreach (StoreLocation storeLocation in TrustedRootStoreLocations)
                AddTrustedRoot(storeLocation, publicCertificateBytes);
            // Recover an earlier trust-bundle trial without adding new trust.
            OpenSslEndpointTrust.Recover(Path.Combine(DataDirectory, "openssl-endpoint.json"), OpenSslEndpointTrust.BundlePath);
        }

        private static void ValidateLoopbackTls()
        {
            // Report 28: on a busy or emulated PC (an ARM laptop running x64
            // code) the first local handshake can take longer than 8 seconds.
            var timeLimit = TimeSpan.FromSeconds(30);
            using var timeout = new CancellationTokenSource(timeLimit);
            var elapsed = Stopwatch.StartNew();
            try
            {
                using var client = new TcpClient(AddressFamily.InterNetwork);
                client.ConnectAsync(IPAddress.Loopback, HttpsPort, timeout.Token)
                    .GetAwaiter()
                    .GetResult();

                SslPolicyErrors validationErrors = SslPolicyErrors.None;
                using var ssl = new SslStream(
                    client.GetStream(),
                    leaveInnerStreamOpen: false,
                    (_, _, _, errors) =>
                    {
                        validationErrors = errors;
                        return errors == SslPolicyErrors.None;
                    });
                var options = new SslClientAuthenticationOptions
                {
                    TargetHost = CatalogHost,
                    EnabledSslProtocols = SslProtocols.Tls12,
                    // Match Rocket League's Schannel policy. The launch must stop
                    // before the hosts redirect is installed if online validation
                    // rejects the temporary endpoint certificate.
                    CertificateRevocationCheckMode = X509RevocationMode.Online,
                    ApplicationProtocols = new List<SslApplicationProtocol>
                    {
                        SslApplicationProtocol.Http11
                    }
                };
                ssl.AuthenticateAsClientAsync(options, timeout.Token)
                    .GetAwaiter()
                    .GetResult();

                if (!ssl.IsAuthenticated || !ssl.IsEncrypted || validationErrors != SslPolicyErrors.None)
                {
                    throw new AuthenticationException(
                        "The temporary title-proxy certificate failed its local TLS validation.");
                }
            }
            catch (OperationCanceledException ex) when (timeout.IsCancellationRequested)
            {
                throw new InvalidOperationException(
                    "stage=loopback_tls_timeout elapsed_ms=" + elapsed.ElapsedMilliseconds +
                    " limit_ms=" + (long)timeLimit.TotalMilliseconds +
                    ": the local connection check did not finish in time.", ex);
            }
            catch (Exception ex) when (ex is not InvalidOperationException)
            {
                throw new InvalidOperationException(
                    "Windows could not start a trusted TLS session with the temporary title-proxy certificate.",
                    ex);
            }
        }

        private static async Task HandleClientAsync(TcpClient client, CancellationToken token)
        {
            // Which program connected, read before it can reject and close.
            int? clientProcessId = LocalTlsDiagnostics.ClientProcessId(client);
            using (client)
            using (var ssl = new SslStream(client.GetStream(), leaveInnerStreamOpen: false))
            {
                var stage = CatalogRequestStage.Handshake;
                try
                {
                    var options = new SslServerAuthenticationOptions
                    {
                        ServerCertificate = serverCertificate,
                        ClientCertificateRequired = false,
                        EnabledSslProtocols = SslProtocols.Tls12 | SslProtocols.Tls13,
                        CertificateRevocationCheckMode = X509RevocationMode.NoCheck,
                        ApplicationProtocols = new List<SslApplicationProtocol>
                        {
                            SslApplicationProtocol.Http11
                        }
                    };
                    await ssl.AuthenticateAsServerAsync(options, token).ConfigureAwait(false);

                    stage = CatalogRequestStage.ReadingLocalRequest;
                    ProxyRequest request = await ReadRequestAsync(ssl, token).ConfigureAwait(false);
                    if (request == null)
                        return;

                    Log("Catalog capture: request " + SafeRequestPath(request.Target), false);

                    stage = CatalogRequestStage.Upstream;
                    var fetched = await FetchCatalogResponseAsync(request, token).ConfigureAwait(false);
                    using HttpResponseMessage response = fetched.Response;
                    byte[] body = fetched.Body;

                    CaptureConfigResponse(request.Target, response, body);

                    bool rewritten = false;
                    if (IsBattleCarsRequest(request.Target))
                    {
                        string upstreamSignature = response.Headers.TryGetValues(
                            SignatureHeader,
                            out IEnumerable<string> signatureValues)
                            ? signatureValues.FirstOrDefault()
                            : null;
                        if (!VerifySignature(body, upstreamSignature))
                        {
                            Log(
                                "Titles: The live catalog signature was missing or invalid; the response was left unchanged.",
                                true);
                        }
                        else
                        {
                            rewritten = TryRewriteCatalogResponse(
                                body,
                                response.Content?.Headers.ContentEncoding,
                                Volatile.Read(ref activeConfig),
                                out byte[] updatedBody,
                                out int changed);
                            if (rewritten)
                            {
                                body = updatedBody;
                                Log(
                                    $"Titles: Rewrote and re-signed {changed:N0} live catalog entr{(changed == 1 ? "y" : "ies")}.",
                                    false);
                            }
                        }
                    }

                    stage = CatalogRequestStage.WritingLocalResponse;
                    await WriteResponseAsync(ssl, request.Method, response, body, rewritten, token)
                        .ConfigureAwait(false);
                }
                catch (OperationCanceledException)
                {
                }
                catch (AuthenticationException ex)
                {
                    // The outer AuthenticationException omits Schannel's real
                    // error. Retain the exception chain for consented reports.
                    // Structured facts first (client category, trust state,
                    // certificate age), then the exception chain.
                    Log("Titles: Local TLS handshake failed: " + LocalTlsDiagnostics.Describe(ex,
                        LocalTlsDiagnostics.ClientCategory(clientProcessId), serverCertificate, certificateCreatedAt) + " " + ex, true);
                }
                catch (Exception ex) when (CatalogTransportPolicy.IsClientDisconnect(ex, stage))
                {
                    // The game can close/reconnect before consuming a response.
                    // This says nothing about the health of the catalog engine.
                    Log("Titles: Game connection closed during " + stage + ".", false);
                }
                catch (Exception ex)
                {
                    Log("Titles: Catalog proxy request failed during " + stage + ": " + ex, true);
                    await TryWriteBadGatewayAsync(ssl, token).ConfigureAwait(false);
                }
            }
        }

        private static Task<(HttpResponseMessage Response, byte[] Body)> FetchCatalogResponseAsync(
            ProxyRequest request, CancellationToken token)
        {
            bool psyNetRpc = IsPsyNetRpcRequest(request.Target);
            bool retry = !psyNetRpc && string.Equals(request.Method, "GET", StringComparison.OrdinalIgnoreCase);
            return CatalogTransportPolicy.ReadAsync(retry, async () => {
                using HttpRequestMessage upstreamRequest = BuildUpstreamRequest(request);
                HttpResponseMessage response = null;
                try {
                    response = await (psyNetRpc ? localPsyNetClient : upstreamClient)
                        .SendAsync(upstreamRequest, HttpCompletionOption.ResponseHeadersRead, token).ConfigureAwait(false);
                    byte[] body = response.Content == null ? Array.Empty<byte>() :
                        await response.Content.ReadAsByteArrayAsync(token).ConfigureAwait(false);
                    return (response, body);
                } catch { response?.Dispose(); throw; }
            }, token);
        }

        private static async Task<ProxyRequest> ReadRequestAsync(Stream stream, CancellationToken token)
        {
            using var headerBuffer = new MemoryStream();
            byte[] one = new byte[1];
            int terminatorState = 0;
            while (headerBuffer.Length < MaximumRequestHeaderBytes)
            {
                int read = await stream.ReadAsync(one.AsMemory(0, 1), token).ConfigureAwait(false);
                if (read == 0)
                    return null;

                byte value = one[0];
                headerBuffer.WriteByte(value);
                terminatorState = (terminatorState, value) switch
                {
                    (0, 13) => 1,
                    (1, 10) => 2,
                    (2, 13) => 3,
                    (3, 10) => 4,
                    (_, 13) => 1,
                    _ => 0
                };
                if (terminatorState == 4)
                    break;
            }

            if (terminatorState != 4)
                throw new InvalidDataException("The proxy request header was incomplete or too large.");

            string headerText = Encoding.ASCII.GetString(headerBuffer.ToArray());
            string[] lines = headerText.Split(new[] { "\r\n" }, StringSplitOptions.None);
            string[] requestLine = (lines.FirstOrDefault() ?? "")
                .Split(new[] { ' ' }, 3, StringSplitOptions.RemoveEmptyEntries);
            if (requestLine.Length != 3)
                throw new InvalidDataException("The proxy received an invalid HTTP request line.");

            var headers = new List<KeyValuePair<string, string>>();
            int contentLength = 0;
            foreach (string line in lines.Skip(1))
            {
                if (line.Length == 0)
                    break;
                int separator = line.IndexOf(':');
                if (separator <= 0)
                    continue;

                string name = line.Substring(0, separator).Trim();
                string value = line.Substring(separator + 1).Trim();
                headers.Add(new KeyValuePair<string, string>(name, value));
                if (name.Equals("Content-Length", StringComparison.OrdinalIgnoreCase))
                    int.TryParse(value, out contentLength);
            }

            int maximumBody = requestLine[1].Contains("/rpc/RocketSwap/", StringComparison.OrdinalIgnoreCase)
                ? MaximumLocalReportBytes : MaximumRequestBodyBytes;
            if (contentLength < 0 || contentLength > maximumBody)
                throw new InvalidDataException("The proxy request body was too large.");

            byte[] body = new byte[contentLength];
            int offset = 0;
            while (offset < body.Length)
            {
                int read = await stream.ReadAsync(body.AsMemory(offset), token).ConfigureAwait(false);
                if (read == 0)
                    throw new EndOfStreamException("The proxy request body ended unexpectedly.");
                offset += read;
            }

            return new ProxyRequest
            {
                Method = requestLine[0],
                Target = requestLine[1],
                Headers = headers,
                Body = body
            };
        }

        private static HttpRequestMessage BuildUpstreamRequest(ProxyRequest request)
        {
            Uri uri;
            if (Uri.TryCreate(request.Target, UriKind.Absolute, out Uri absolute))
            {
                if (!absolute.Host.Equals(CatalogHost, StringComparison.OrdinalIgnoreCase))
                    throw new InvalidDataException("The title proxy refused a request for a different host.");
                uri = IsPsyNetRpcRequest(absolute.PathAndQuery)
                    ? new Uri(LocalPsyNetOrigin + absolute.PathAndQuery, UriKind.Absolute)
                    : absolute;
            }
            else
            {
                string target = request.Target.StartsWith("/", StringComparison.Ordinal)
                    ? request.Target
                    : "/" + request.Target;
                uri = IsPsyNetRpcRequest(target)
                    ? new Uri(LocalPsyNetOrigin + target, UriKind.Absolute)
                    : new Uri("https://" + CatalogHost + target, UriKind.Absolute);
            }

            var message = new HttpRequestMessage(new HttpMethod(request.Method), uri)
            {
                Version = HttpVersion.Version11,
                VersionPolicy = HttpVersionPolicy.RequestVersionExact
            };

            if (request.Body.Length > 0)
                message.Content = new ByteArrayContent(request.Body);

            foreach (KeyValuePair<string, string> header in request.Headers)
            {
                if (IsSkippedRequestHeader(header.Key))
                    continue;

                if (!message.Headers.TryAddWithoutValidation(header.Key, header.Value))
                    message.Content?.Headers.TryAddWithoutValidation(header.Key, header.Value);
            }

            // A fresh 200 response is required so its signed body can be rewritten.
            message.Headers.Remove("Accept-Encoding");
            message.Headers.TryAddWithoutValidation("Accept-Encoding", "identity");
            message.Headers.ConnectionClose = true;
            return message;
        }

        private static bool IsPsyNetRpcRequest(string requestTarget)
        {
            if (Uri.TryCreate(requestTarget, UriKind.Absolute, out Uri absolute))
                return absolute.AbsolutePath.StartsWith("/rpc/", StringComparison.OrdinalIgnoreCase) ||
                       absolute.AbsolutePath.Equals("/rpc", StringComparison.OrdinalIgnoreCase);
            string path = (requestTarget ?? "").Split('?')[0];
            return path.StartsWith("/rpc/", StringComparison.OrdinalIgnoreCase) ||
                   path.Equals("/rpc", StringComparison.OrdinalIgnoreCase);
        }

        private static bool IsSkippedRequestHeader(string name)
        {
            return name.Equals("Host", StringComparison.OrdinalIgnoreCase) ||
                   name.Equals("Connection", StringComparison.OrdinalIgnoreCase) ||
                   name.Equals("Proxy-Connection", StringComparison.OrdinalIgnoreCase) ||
                   name.Equals("Content-Length", StringComparison.OrdinalIgnoreCase) ||
                   name.Equals("Transfer-Encoding", StringComparison.OrdinalIgnoreCase) ||
                   name.Equals("If-None-Match", StringComparison.OrdinalIgnoreCase) ||
                   name.Equals("If-Modified-Since", StringComparison.OrdinalIgnoreCase) ||
                   name.Equals("If-Range", StringComparison.OrdinalIgnoreCase) ||
                   name.Equals("Range", StringComparison.OrdinalIgnoreCase) ||
                   name.Equals("Accept-Encoding", StringComparison.OrdinalIgnoreCase);
        }

        private static bool IsBattleCarsRequest(string requestTarget)
        {
            if (Uri.TryCreate(requestTarget, UriKind.Absolute, out Uri absolute))
            {
                return absolute.Host.Equals(CatalogHost, StringComparison.OrdinalIgnoreCase) &&
                       absolute.AbsolutePath.IndexOf(BattleCarsPathMarker, StringComparison.OrdinalIgnoreCase) >= 0;
            }

            string path = (requestTarget ?? "").Split('?')[0];
            return path.IndexOf(BattleCarsPathMarker, StringComparison.OrdinalIgnoreCase) >= 0;
        }

        internal static bool TryRewriteCatalogJson(
            string json,
            IReadOnlyCollection<TitleCatalogSwap> swaps,
            out string updatedJson,
            out int changed)
            => TryRewriteCatalogJson(json, new CatalogProxyConfig { Titles = (swaps ?? Array.Empty<TitleCatalogSwap>()).ToList() }, out updatedJson, out changed);

        internal static bool TryRewriteCatalogJson(string json, CatalogProxyConfig config, out string updatedJson, out int changed)
        {
            updatedJson = json;
            changed = 0;
            if (string.IsNullOrWhiteSpace(json) || config == null || !config.HasChanges)
                return false;

            JObject root;
            try
            {
                root = JObject.Parse(json);
            }
            catch (JsonException)
            {
                return false;
            }

            CaptureRelevantSchema(root);
            CaptureBattleCarsSnapshot(root);

            if (root["PlayerTitleConfig"] is JObject titleConfig && titleConfig["Titles"] is JArray titles && (config.Titles.Count > 0 || config.CustomTitles.Count > 0))
            {

            // Rocket League colours titles through PlayerTitleConfig.Categories.
            // _Color/_GlowColor on an individual title are not consumed by the
            // game, so custom titles need a real category entry of their own.
            JArray categories = titleConfig["Categories"] as JArray;
            if (categories == null)
            {
                categories = new JArray();
                titleConfig["Categories"] = categories;
            }

            var customDefinitions = ValidateCustomTitles(config.CustomTitles);
            foreach (var definition in customDefinitions) {
                if (!titles.OfType<JObject>().Any(entry => string.Equals(entry.Value<string>("ID"), definition.SourceId, StringComparison.OrdinalIgnoreCase))) {
                    titles.Add(new JObject { ["ID"] = definition.SourceId, ["Text"] = definition.VisualText,
                        ["Category"] = "Default", ["SortPriority"] = 0 });
                    changed++;
                }
            }

            Dictionary<string, JObject> byId = titles
                .OfType<JObject>()
                .Select(entry => new
                {
                    Entry = entry,
                    Id = entry.Value<string>("ID")?.Trim() ?? ""
                })
                .Where(item => item.Id.Length > 0)
                .GroupBy(item => item.Id, StringComparer.OrdinalIgnoreCase)
                .ToDictionary(group => group.Key, group => group.First().Entry, StringComparer.OrdinalIgnoreCase);

            foreach (TitleCatalogSwap swap in customDefinitions.Concat(config.Titles))
            {
                if (swap == null ||
                    !byId.TryGetValue(swap.SourceId ?? "", out JObject source))
                {
                    continue;
                }

                byId.TryGetValue(swap.VisualId ?? "", out JObject liveVisual);
                bool customVisual = (swap.VisualId ?? "")
                    .StartsWith("custom-", StringComparison.OrdinalIgnoreCase);
                string visualText = liveVisual?.Value<string>("Text") ?? swap.VisualText ?? "";
                string visualCategory = liveVisual?.Value<string>("Category") ?? swap.VisualCategory ?? "";
                JToken livePriority = liveVisual?["SortPriority"];
                int visualPriority = livePriority?.Value<int?>() ?? swap.VisualSortPriority;

                bool entryChanged = SetStringIfDifferent(source, "Text", visualText);
                if (customVisual)
                {
                    string customColor = NormalizeCatalogColor(swap.VisualColor, "FFFFFF");
                    string customGlow = NormalizeCatalogColor(swap.VisualGlow, "000000");
                    string categoryId = BuildCustomCategoryId(customColor, customGlow);
                    entryChanged |= UpsertCustomCategory(
                        categories,
                        categoryId,
                        customColor,
                        customGlow);
                    entryChanged |= SetStringIfDifferent(source, "Category", categoryId);
                    // Categories drive in-game title styling, while the resolved
                    // fields keep every catalog consumer consistent. Write both
                    // explicitly; Rocket League's live catalog uses bare RRGGBB.
                    entryChanged |= SetStringIfDifferent(source, "_Color", customColor);
                    entryChanged |= SetStringIfDifferent(source, "_GlowColor", customGlow);
                }
                else if (!string.IsNullOrWhiteSpace(visualCategory))
                {
                    entryChanged |= SetStringIfDifferent(source, "Category", visualCategory);
                }

                entryChanged |= SetIntegerIfDifferent(source, "SortPriority", visualPriority);

                foreach (string property in new[] { "_Color", "_GlowColor" })
                {
                    if (liveVisual?[property] != null &&
                        !JToken.DeepEquals(source[property], liveVisual[property]))
                    {
                        source[property] = liveVisual[property].DeepClone();
                        entryChanged = true;
                    }
                }

                if (!customVisual && liveVisual?["_Color"] == null && !string.IsNullOrWhiteSpace(swap.VisualColor))
                    entryChanged |= SetStringIfDifferent(source, "_Color", NormalizeCatalogColor(swap.VisualColor, "FFFFFF"));
                if (!customVisual && liveVisual?["_GlowColor"] == null && !string.IsNullOrWhiteSpace(swap.VisualGlow))
                    entryChanged |= SetStringIfDifferent(source, "_GlowColor", NormalizeCatalogColor(swap.VisualGlow, "000000"));

                if (customVisual)
                    Log($"Titles: wrote custom '{swap.SourceId}' -> Text '{source.Value<string>("Text")}', " +
                        $"Category '{source.Value<string>("Category")}', _Color '{source.Value<string>("_Color")}', " +
                        $"_GlowColor '{source.Value<string>("_GlowColor")}'.", false);

                if (entryChanged)
                    changed++;
            }
            }

            if (config.ArenaTheme?.Enabled == true) {
                changed += RewritePlaylistTeamColors(root, config.ArenaTheme);
            }
            if (config.LiveInventoryEnabled)
            {
                // Route the game's inventory connection to the relay before
                // the first item is spawned. Enabling this only after an item
                // exists leaves an already-open lobby on its original socket.
                changed += RewritePsyNetEndpoints(root);
                // Titles are product 3036 with a TitleId attribute. Register
                // its owning-client restore rule before the first live spawn.
                changed += RewriteOwningClientProductRules(root, LiveInventoryProductIds());
                changed += PreserveSpawnedTitleAttributes(root);
            }
            if (config.LocalLoadoutOverride?.Enabled == true)
            {
                if (!config.LiveInventoryEnabled) changed += RewritePsyNetEndpoints(root);
                // Dedicated servers replace invented online instances with the
                // slot default. PRI_TA.ValidateReplicatedLoadout already has a
                // client-only exception for prohibited products that are
                // visible to their owning client. Put locally spawned products
                // through that native path; playlist overrides create a forced
                // loadout and are not appropriate for separate inventory items.
                changed += RewriteOwningClientProductRules(
                    root,
                    config.LocalLoadoutOverride.ProductIds);
                changed += RewritePaintFinishRestoreRules(
                    root,
                    config.LocalLoadoutOverride.ProductIds,
                    config.LocalLoadoutOverride.PaintFinishIds);
            }
            if (config.ExtendedCamera?.Enabled == true) changed += RewriteExtendedCameraLimits(root);
            if (config.MainMenuBackground?.Enabled == true)
                changed += RewriteMainMenuBackground(root, config.MainMenuBackground.ID, config.MainMenuBackground.Extra);

            if (changed == 0)
                return false;

            updatedJson = root.ToString(Formatting.None);
            return true;
        }

        private static int RewritePsyNetEndpoints(JObject root)
        {
            if (root["PsyNetUrl"] is not JObject urls)
            {
                urls = new JObject { ["Class"] = "PsyNetUrl_X" };
                root["PsyNetUrl"] = urls;
            }
            int changed = 0;
            const string services = "https://config.psynet.gg/Services";
            const string rpc = "https://config.psynet.gg/rpc";
            if (!string.Equals(urls.Value<string>("URL"), services, StringComparison.Ordinal))
            {
                urls["URL"] = services;
                changed++;
            }
            if (!string.Equals(urls.Value<string>("URLv2"), rpc, StringComparison.Ordinal))
            {
                urls["URLv2"] = rpc;
                changed++;
            }
            return changed;
        }

        private static bool TryRewriteCatalogResponse(
            byte[] body,
            ICollection<string> contentEncodings,
            CatalogProxyConfig config,
            out byte[] updatedBody,
            out int changed)
        {
            updatedBody = body;
            changed = 0;
            if (body == null || body.Length == 0)
                return false;

            List<string> encodings = (contentEncodings ?? Array.Empty<string>())
                .SelectMany(value => (value ?? "").Split(','))
                .Select(value => value.Trim())
                .Where(value => value.Length > 0 &&
                                !value.Equals("identity", StringComparison.OrdinalIgnoreCase))
                .ToList();
            if (encodings.Count > 1 ||
                (encodings.Count == 1 &&
                 !encodings[0].Equals("gzip", StringComparison.OrdinalIgnoreCase)))
            {
                return false;
            }

            bool gzip = encodings.Count == 1;
            byte[] decoded = body;
            try
            {
                if (gzip)
                {
                    using var input = new MemoryStream(body);
                    using var gzipStream = new GZipStream(input, CompressionMode.Decompress);
                    using var output = new MemoryStream();
                    gzipStream.CopyTo(output);
                    decoded = output.ToArray();
                }
            }
            catch (InvalidDataException)
            {
                return false;
            }

            string json;
            try
            {
                json = Encoding.UTF8.GetString(decoded);
            }
            catch
            {
                return false;
            }

            if (!TryRewriteCatalogJson(json, config, out string updatedJson, out changed))
                return false;

            byte[] encoded = Encoding.UTF8.GetBytes(updatedJson);
            try
            {
                if (gzip)
                {
                    using var output = new MemoryStream();
                    using (var gzipStream = new GZipStream(output, CompressionLevel.SmallestSize, leaveOpen: true))
                        gzipStream.Write(encoded, 0, encoded.Length);
                    encoded = output.ToArray();
                }
            }
            catch (InvalidDataException)
            {
                return false;
            }

            updatedBody = encoded;
            return true;
        }

        private static IEnumerable<JToken> AllTokens(JToken token) => token is JContainer container ? container.Descendants().Prepend(token) : new[] { token };
        private static int RewriteMainMenuBackground(JObject root, string requested, bool extra)
        {
            var allowed = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
            {
                // Current menu package only wires these enum outputs to both
                // scene setup and streaming. Legacy enums can leave the lobby black.
                "MMBG_EuroDusk", "MMBG_AquaGrass", "MMBG_BeachNightGrass", "MMBG_Woods",
                "MMBG_TokyoArcade", "MMBG_FutureUtopia", "MMBG_Anniversary", "MMBG_Mall",
                "MMBG_Paris", "MMBG_FuturaNight",
                "MMBG_UtopiaSnow", "MMBG_ParkSnowy", "MMBG_FireAndIce", "MMBG_Oasis", "MMBG_Vida", "MMBG_TokyoHax", "MMBG_WoodsNight"
            };
            if (string.IsNullOrWhiteSpace(requested) || !allowed.Contains(requested)) return 0;
            JObject ui = root["UIConfig"] as JObject;
            if (ui == null)
            {
                ui = new JObject { ["Class"] = "UIConfig_TA" };
                root["UIConfig"] = ui;
            }
            if (string.Equals(ui.Value<string>("MainMenuBG"), requested, StringComparison.OrdinalIgnoreCase))
                return 0;
            ui["MainMenuBG"] = requested;
            return 1;
        }

        private static int RewriteExtendedCameraLimits(JObject root)
        {
            JObject classConfig = root["ClassPropertyConfig"] as JObject;
            if (classConfig == null)
            {
                classConfig = new JObject { ["Class"] = "ClassPropertyConfig_X", ["Overrides"] = new JArray() };
                root["ClassPropertyConfig"] = classConfig;
            }
            JArray overrides = classConfig["Overrides"] as JArray;
            if (overrides == null) { overrides = new JArray(); classConfig["Overrides"] = overrides; }
            var limits = new Dictionary<string, string>(StringComparer.Ordinal)
            {
                ["FOVLimits"] = "(Min=60.0,Max=624.0,interval=1.0)",
                ["DistanceLimits"] = "(Min=100.0,Max=1000.0,interval=10.0)",
                ["HeightLimits"] = "(Min=40.0,Max=1000.0,interval=10.0)",
                ["AngleLimits"] = "(Min=-180.0,Max=360.0,interval=1.0)",
                ["StiffnessLimits"] = "(Min=0.0,Max=500.0,interval=0.05)",
                ["SwivelSpeedLimits"] = "(Min=0.1,Max=100.0,interval=0.1)",
                ["TransitionSpeedLimits"] = "(Min=0.1,Max=100.0,interval=0.1)"
            };
            int changed = 0;
            // Camera_TA owned these limits in older BattleCars builds.  Current
            // builds resolve the settings through CameraSettingsActor_TA.  Emit
            // both overrides so the same signed response works across either
            // layout; ClassPropertyConfig safely ignores an unknown owner.
            string[] cameraClasses = { "Camera_TA", "CameraSettingsActor_TA" };
            foreach (string cameraClass in cameraClasses)
            foreach (var pair in limits)
            {
                JObject entry = overrides.OfType<JObject>().FirstOrDefault(item =>
                    string.Equals(item.Value<string>("Class"), cameraClass, StringComparison.OrdinalIgnoreCase) &&
                    string.Equals(item.Value<string>("Property"), pair.Key, StringComparison.OrdinalIgnoreCase));
                if (entry == null)
                {
                    overrides.Add(new JObject { ["Class"] = cameraClass, ["Property"] = pair.Key, ["Value"] = pair.Value });
                    changed++;
                }
                else if (!string.Equals(entry.Value<string>("Value"), pair.Value, StringComparison.Ordinal))
                {
                    entry["Value"] = pair.Value; changed++;
                }
            }
            if (changed > 0) Log($"Camera: expanded {changed:N0} native camera limit properties.", false);
            return changed;
        }
        private static int RewritePlaylistTeamColors(JObject root, ArenaThemeSwap theme)
        {
            JObject blue = BuildTeamColor(theme.BlueColor);
            JObject orange = BuildTeamColor(theme.OrangeColor);
            JArray replacement = new JArray(blue, orange);
            int changed = 0;

            // Current Rocket League builds can accept TeamColors from the
            // playlist and still deliberately render stock blue/orange. These
            // preferences are consulted by TeamColorPreferences_TA for matches
            // and freeplay respectively, so disable both stock-color gates in
            // the same signed ClassPropertyConfig response.
            JObject classConfig = root["ClassPropertyConfig"] as JObject;
            if (classConfig == null)
            {
                classConfig = new JObject { ["Class"] = "ClassPropertyConfig_X", ["Overrides"] = new JArray() };
                root["ClassPropertyConfig"] = classConfig;
            }
            JArray overrides = classConfig["Overrides"] as JArray;
            if (overrides == null) { overrides = new JArray(); classConfig["Overrides"] = overrides; }
            // Leave accessibility preferences alone. Use the original playlist
            // route; colorblind mode intentionally takes precedence over it.
            foreach (string property in new[] { "bForceDefaultColors", "bFreeplayDefaultTeamColors" })
            {
                JObject entry = overrides.OfType<JObject>().FirstOrDefault(item =>
                    string.Equals(item.Value<string>("Class"), "TeamColorPreferences_TA", StringComparison.OrdinalIgnoreCase) &&
                    string.Equals(item.Value<string>("Property"), property, StringComparison.OrdinalIgnoreCase));
                if (entry == null)
                {
                    overrides.Add(new JObject
                    {
                        ["Class"] = "TeamColorPreferences_TA",
                        ["Property"] = property,
                        ["Value"] = "false"
                    });
                    changed++;
                }
                else if (!string.Equals(entry.Value<string>("Value"), "false", StringComparison.OrdinalIgnoreCase))
                {
                    entry["Value"] = "false";
                    changed++;
                }
            }

            var patched = new List<string>();
            foreach (JObject playlist in root.Properties().Select(property => property.Value).OfType<JObject>())
            {
                bool isPlaylist = string.Equals(playlist.Value<string>("Class"), "PlaylistSettings_TA", StringComparison.OrdinalIgnoreCase);
                int? playlistId = playlist.Value<int?>("PlaylistID");
                // Assignment rules are not color rules: private matches and
                // tournaments still have two colored sides. Never change the
                // assignment flag itself (or any gameplay settings).
                if (!isPlaylist || playlistId == null) continue;
                if (JToken.DeepEquals(playlist["TeamColors"], replacement)) continue;
                playlist["TeamColors"] = replacement.DeepClone();
                changed++;
                patched.Add($"{playlist.Path}({playlistId.Value})");
            }
            if (patched.Count > 0) Log("Arena colors: configuration prepared for the game. Visual confirmation is still required.", false);
            return changed;
        }

        private static IEnumerable<int> LiveInventoryProductIds()
        {
            // Only titles are pre-armed. Item rules come from the actual local
            // spawn registry, not every owned boost or finish in the catalog.
            return new[] { 3036 };
        }

        private static int PreserveSpawnedTitleAttributes(JObject root)
        {
            if (root["ProductsConfig"] is not JObject products) return 0;
            // ProductsConfig_TA.Apply copies only permitted attributes when
            // duplicating an online product. The installed default permits
            // Quality, but drops TitleId from the generic title product.
            // Keep that ID through duplication, rather than displaying an
            // unqualified 3036 in the owning client's replicated loadout.
            JArray allowed = products["AllowedAttributeNamesForOnlineDuplication"] as JArray;
            int changed = 0;
            if (allowed == null) {
                allowed = new JArray("Quality");
                products["AllowedAttributeNamesForOnlineDuplication"] = allowed;
                changed++;
            }
            if (!allowed.Values<string>().Any(name => string.Equals(name, "TitleId", StringComparison.OrdinalIgnoreCase))) {
                allowed.Add("TitleId"); changed++;
            }
            return changed;
        }

        private static int RewriteOwningClientProductRules(JObject root, IEnumerable<int> requestedIds)
        {
            int[] productIds = (requestedIds ?? Array.Empty<int>())
                .Where(id => id > 0)
                .Distinct()
                .ToArray();
            if (productIds.Length == 0) return 0;

            JObject productsConfig = root["ProductsConfig"] as JObject;
            if (productsConfig == null)
            {
                productsConfig = new JObject { ["Class"] = "ProductsConfig_TA" };
                root["ProductsConfig"] = productsConfig;
            }

            JArray prohibited = productsConfig["ProhibitedProducts"] as JArray;
            if (prohibited == null)
            {
                prohibited = new JArray();
                productsConfig["ProhibitedProducts"] = prohibited;
            }

            int changed = 0;
            foreach (int productId in productIds)
            {
                JObject entry = prohibited.OfType<JObject>().FirstOrDefault(item =>
                    item.Value<int?>("ProhibitedID") == productId);
                if (entry == null)
                {
                    entry = new JObject { ["ProhibitedID"] = productId };
                    prohibited.Add(entry);
                    changed++;
                }

                if (entry.Value<bool?>("bShowForOwningClient") != true)
                {
                    entry["bShowForOwningClient"] = true;
                    changed++;
                }

                JObject replacement = entry["Replacement"] as JObject;
                if (replacement == null)
                {
                    replacement = new JObject();
                    entry["Replacement"] = replacement;
                    changed++;
                }
                // Zero asks ProductsConfig_TA.Apply for the slot default. That
                // works unless the local item is itself the default product:
                // a painted Octane would become the same unpainted Octane, so
                // PRI_TA sees no ProductID difference and never restores its
                // local Painted attribute. Use another stock body for that one
                // case so the owning-client restore branch is guaranteed to
                // run and copy both the Octane ID and its paint attribute.
                int replacementProductId = productId == 23 ? 24 : 0;
                // Preserve the older stock-default policy for boosts/finishes.
                // Cross-replacements create cycles when both products are
                // armed (63 -> 64 -> 63, 270 -> 273 -> 270).
                if (replacement.Value<int?>("ProductID") != replacementProductId)
                {
                    replacement["ProductID"] = replacementProductId;
                    changed++;
                }
            }

            if (changed > 0)
                Log($"Items: enabled Rocket League's owning-client loadout restore for {productIds.Length:N0} local product(s).", false);
            return changed;
        }

        private static int RewritePaintFinishRestoreRules(JObject root, IEnumerable<int> requestedIds,
                                                            IEnumerable<int> paintFinishIds)
        {
            // A zero/default replacement can leave a paint-finish slot with no
            // distinct product for the owning-client restore to compare. Force
            // an actual stock finish in that slot. Keep the fallback chain
            // acyclic even when Spawn All has armed every finish.
            HashSet<int> requested = new HashSet<int>(requestedIds ?? Array.Empty<int>());
            JArray? prohibited = root["ProductsConfig"]?["ProhibitedProducts"] as JArray;
            if (prohibited == null) return 0;
            int changed = 0;
            foreach (int productId in (paintFinishIds ?? Array.Empty<int>()).Where(requested.Contains).Distinct())
            {
                JObject? entry = prohibited.OfType<JObject>().FirstOrDefault(item =>
                    item.Value<int?>("ProhibitedID") == productId);
                if (entry == null) continue;
                JObject? replacement = entry["Replacement"] as JObject;
                if (replacement == null) continue;
                // Glossy (270) and Matte (273) are stock finish products.
                // The chain  other -> 270 -> 273 -> 0 cannot loop.
                int fallbackId = productId == 270 ? 273 : productId == 273 ? 0 : 270;
                if (replacement.Value<int?>("ProductID") == fallbackId) continue;
                replacement["ProductID"] = fallbackId;
                changed++;
            }
            if (changed > 0)
                Log($"Items: enabled distinct paint-finish restoration for {changed:N0} product(s).", false);
            return changed;
        }

        private static int RewritePlaylistLoadoutOverrides(JObject root, IEnumerable<int> requestedIds)
        {
            int[] productIds = (requestedIds ?? Array.Empty<int>())
                .Where(id => id > 0).Distinct().ToArray();
            if (productIds.Length == 0) return 0;

            int changed = 0;
            int playlists = 0;
            foreach (JObject playlist in root.Properties().Select(property => property.Value).OfType<JObject>())
            {
                if (!string.Equals(playlist.Value<string>("Class"), "PlaylistSettings_TA", StringComparison.OrdinalIgnoreCase))
                    continue;
                bool isPrivate = playlist.Value<bool?>("bPrivate") == true ||
                                 string.Equals(playlist.Value<string>("bPrivate"), "true", StringComparison.OrdinalIgnoreCase);
                if (!isPrivate) continue;

                JArray teams = playlist["LoadoutOverrides"] as JArray;
                if (teams == null)
                {
                    teams = new JArray(new JObject(), new JObject());
                    playlist["LoadoutOverrides"] = teams;
                }
                while (teams.Count < 2) teams.Add(new JObject());

                bool playlistChanged = false;
                for (int team = 0; team < 2; team++)
                {
                    JObject teamOverride = teams[team] as JObject;
                    if (teamOverride == null)
                    {
                        teamOverride = new JObject();
                        teams[team] = teamOverride;
                    }
                    JArray products = teamOverride["Products"] as JArray;
                    if (products == null)
                    {
                        products = new JArray();
                        teamOverride["Products"] = products;
                    }
                    HashSet<int> existing = products
                        .Where(value => value.Type == JTokenType.Integer)
                        .Select(value => value.Value<int>())
                        .Where(id => id > 0)
                        .ToHashSet();
                    foreach (int productId in productIds)
                    {
                        if (existing.Add(productId))
                        {
                            products.Add(productId);
                            playlistChanged = true;
                        }
                    }
                }
                if (playlistChanged) { changed++; playlists++; }
            }
            if (playlists > 0)
                Log($"Items: armed {productIds.Length:N0} real product ID(s) for both teams in {playlists:N0} private-match playlist(s).", false);
            return changed;
        }

        private static JObject BuildTeamColor(string color)
        {
            string hex = NormalizeCatalogColor(color, "FFFFFF");
            double r = Convert.ToInt32(hex.Substring(0, 2), 16) / 255.0;
            double g = Convert.ToInt32(hex.Substring(2, 2), 16) / 255.0;
            double b = Convert.ToInt32(hex.Substring(4, 2), 16) / 255.0;
            JObject value = new JObject { ["R"] = r, ["G"] = g, ["B"] = b };
            return new JObject
            {
                ["FontColor"] = value.DeepClone(),
                ["Colors"] = new JArray(value.DeepClone(), value.DeepClone(), value.DeepClone())
            };
        }
        private static string SafeRequestPath(string target)
        {
            if (Uri.TryCreate(target, UriKind.Absolute, out Uri absolute)) return absolute.AbsolutePath;
            return (target ?? "/").Split('?')[0];
        }

        private static void CaptureRelevantSchema(JObject root)
        {
            if (Environment.GetEnvironmentVariable("ROCKETSWAP_DIAGNOSTICS") != "1") return;
            string[] terms = { "arena", "stadium", "team", "color", "colour", "playlist", "menu", "map" };
            List<string> discovered = AllTokens(root).OfType<JProperty>()
                .Where(property => terms.Any(term => property.Name.IndexOf(term, StringComparison.OrdinalIgnoreCase) >= 0))
                .Select(property => property.Path)
                .Where(path => !string.IsNullOrWhiteSpace(path))
                .Distinct(StringComparer.OrdinalIgnoreCase)
                .OrderBy(path => path, StringComparer.OrdinalIgnoreCase)
                .Take(160)
                .ToList();
            lock (CaptureLock)
            {
                foreach (string path in discovered)
                    if (CapturedSchemaPaths.Add(path)) Log("Catalog capture: schema " + path, false);
            }
        }

        private static void CaptureBattleCarsSnapshot(JObject root)
        {
            if (Environment.GetEnvironmentVariable("ROCKETSWAP_DIAGNOSTICS") != "1") return;
            lock (CaptureLock)
            {
                if (capturedBattleCarsSnapshot) return;
                try
                {
                    string folder = Path.Combine(
                        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                        "RocketSwapRS");
                    Directory.CreateDirectory(folder);
                    string destination = Path.Combine(folder, "battlecars-upstream.json");
                    string temporary = destination + ".tmp";
                    File.WriteAllText(temporary, root.ToString(Formatting.Indented), Utf8NoBom);
                    File.Move(temporary, destination, true);
                    capturedBattleCarsSnapshot = true;
                    Log("Catalog capture: saved complete upstream BattleCars configuration.", false);
                }
                catch (Exception ex)
                {
                    Log("Catalog capture: could not save BattleCars configuration: " + ex.Message, true);
                }
            }
        }

        private static void CaptureConfigResponse(string target, HttpResponseMessage response, byte[] body)
        {
            // Public builds never write diagnostic response captures.
        }
        private static int RewriteNamedColorTables(JToken token, string tableName, string color) { int changed = 0; string hex = NormalizeCatalogColor(color, "FFFFFF"); foreach (JProperty property in AllTokens(token).OfType<JProperty>().Where(p => p.Name.Equals(tableName, StringComparison.OrdinalIgnoreCase)).ToList()) changed += RewriteColorValues(property.Value, hex); return changed; }
        private static int RewriteColorValues(JToken token, string hex) { int changed = 0; foreach (JValue value in AllTokens(token).OfType<JValue>().ToList()) { JProperty owner = value.Parent as JProperty; if (owner != null && owner.Name.IndexOf("color", StringComparison.OrdinalIgnoreCase) < 0 && owner.Name.IndexOf("hex", StringComparison.OrdinalIgnoreCase) < 0 && owner.Name.IndexOf("value", StringComparison.OrdinalIgnoreCase) < 0) continue; JToken replacement = value.Type == JTokenType.Integer ? new JValue(Convert.ToInt64(hex, 16)) : new JValue((value.Value<string>() ?? "").StartsWith("#") ? "#" + hex : hex); if (!JToken.DeepEquals(value, replacement)) { value.Replace(replacement); changed++; } } return changed; }

        private static bool SetStringIfDifferent(JObject entry, string property, string value)
        {
            value ??= "";
            if (string.Equals(entry.Value<string>(property) ?? "", value, StringComparison.Ordinal))
                return false;
            entry[property] = value;
            return true;
        }

        private static bool SetIntegerIfDifferent(JObject entry, string property, int value)
        {
            if (entry[property]?.Value<int?>() == value)
                return false;
            entry[property] = value;
            return true;
        }

        private static string NormalizeCatalogColor(string value, string fallback = "000000")
        {
            string hex = (value ?? "").Trim().TrimStart('#').ToUpperInvariant();
            if (hex.Length == 3)
                hex = string.Concat(hex[0], hex[0], hex[1], hex[1], hex[2], hex[2]);
            return hex.Length == 6 && hex.All(Uri.IsHexDigit)
                ? hex
                : fallback;
        }

        private static string BuildCustomCategoryId(string color, string glow)
        {
            string material = NormalizeCatalogColor(color) + "|" + NormalizeCatalogColor(glow);
            byte[] digest = SHA256.HashData(Encoding.UTF8.GetBytes(material));
            return "RocketSwap_Custom_" + Convert.ToHexString(digest.AsSpan(0, 6));
        }

        private static bool UpsertCustomCategory(
            JArray categories,
            string categoryId,
            string color,
            string glow)
        {
            JObject category = categories
                .OfType<JObject>()
                .FirstOrDefault(item => string.Equals(
                    item.Value<string>("ID"),
                    categoryId,
                    StringComparison.OrdinalIgnoreCase));

            bool changed = false;
            if (category == null)
            {
                category = new JObject { ["ID"] = categoryId };
                categories.Add(category);
                changed = true;
            }

            changed |= SetStringIfDifferent(category, "Color", NormalizeCatalogColor(color, "FFFFFF"));
            changed |= SetStringIfDifferent(
                category,
                "GlowColor",
                NormalizeCatalogColor(glow, "000000"));
            return changed;
        }

        internal static string ComputeSignature(byte[] body)
        {
            using var hmac = new HMACSHA256(Encoding.UTF8.GetBytes(ConfigSigningKey));
            return Convert.ToBase64String(hmac.ComputeHash(body ?? Array.Empty<byte>()));
        }

        internal static bool VerifySignature(byte[] body, string signature)
        {
            if (string.IsNullOrWhiteSpace(signature))
                return false;

            try
            {
                byte[] supplied = Convert.FromBase64String(signature.Trim());
                byte[] expected = Convert.FromBase64String(ComputeSignature(body));
                return supplied.Length == expected.Length &&
                       CryptographicOperations.FixedTimeEquals(supplied, expected);
            }
            catch (FormatException)
            {
                return false;
            }
        }

        private static async Task WriteResponseAsync(
            Stream stream,
            string requestMethod,
            HttpResponseMessage response,
            byte[] body,
            bool rewritten,
            CancellationToken token)
        {
            string reason = (response.ReasonPhrase ?? "")
                .Replace("\r", "")
                .Replace("\n", "");
            var builder = new StringBuilder();
            builder.Append("HTTP/1.1 ")
                .Append((int)response.StatusCode)
                .Append(' ')
                .Append(reason)
                .Append("\r\n");

            IEnumerable<KeyValuePair<string, IEnumerable<string>>> headers = response.Headers;
            if (response.Content != null)
                headers = headers.Concat(response.Content.Headers);

            foreach (KeyValuePair<string, IEnumerable<string>> header in headers)
            {
                if (IsSkippedResponseHeader(header.Key, rewritten))
                    continue;
                foreach (string value in header.Value)
                {
                    builder.Append(header.Key)
                        .Append(": ")
                        .Append((value ?? "").Replace("\r", "").Replace("\n", ""))
                        .Append("\r\n");
                }
            }

            if (rewritten)
            {
                builder.Append(SignatureHeader)
                    .Append(": ")
                    .Append(ComputeSignature(body))
                    .Append("\r\n")
                    .Append("Cache-Control: no-store\r\n")
                    .Append("Pragma: no-cache\r\n");
            }

            builder.Append("Content-Length: ").Append(body?.Length ?? 0).Append("\r\n")
                .Append("Connection: close\r\n\r\n");

            byte[] head = Encoding.ASCII.GetBytes(builder.ToString());
            await stream.WriteAsync(head.AsMemory(), token).ConfigureAwait(false);
            if (!requestMethod.Equals("HEAD", StringComparison.OrdinalIgnoreCase) && body?.Length > 0)
                await stream.WriteAsync(body.AsMemory(), token).ConfigureAwait(false);
            await stream.FlushAsync(token).ConfigureAwait(false);
        }

        private static bool IsSkippedResponseHeader(string name, bool rewritten)
        {
            if (name.Equals("Content-Length", StringComparison.OrdinalIgnoreCase) ||
                name.Equals("Transfer-Encoding", StringComparison.OrdinalIgnoreCase) ||
                name.Equals("Connection", StringComparison.OrdinalIgnoreCase) ||
                name.Equals("Keep-Alive", StringComparison.OrdinalIgnoreCase) ||
                name.Equals("Proxy-Authenticate", StringComparison.OrdinalIgnoreCase) ||
                name.Equals("Proxy-Authorization", StringComparison.OrdinalIgnoreCase) ||
                name.Equals("Trailer", StringComparison.OrdinalIgnoreCase) ||
                name.Equals("Upgrade", StringComparison.OrdinalIgnoreCase))
            {
                return true;
            }

            return rewritten &&
                   (name.Equals(SignatureHeader, StringComparison.OrdinalIgnoreCase) ||
                    name.Equals("ETag", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals("Content-MD5", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals("Digest", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals("Content-Digest", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals("Repr-Digest", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals("Content-Range", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals("Last-Modified", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals("Cache-Control", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals("Age", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals("Expires", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals("Via", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals("Alt-Svc", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals("Pragma", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals("Vary", StringComparison.OrdinalIgnoreCase));
        }

        private static async Task TryWriteBadGatewayAsync(Stream stream, CancellationToken token)
        {
            try
            {
                byte[] body = Encoding.UTF8.GetBytes("Rocket Swap title proxy could not reach the catalog upstream.");
                string head =
                    "HTTP/1.1 502 Bad Gateway\r\n" +
                    "Content-Type: text/plain; charset=utf-8\r\n" +
                    $"Content-Length: {body.Length}\r\n" +
                    "Connection: close\r\n\r\n";
                await stream.WriteAsync(Encoding.ASCII.GetBytes(head).AsMemory(), token).ConfigureAwait(false);
                await stream.WriteAsync(body.AsMemory(), token).ConfigureAwait(false);
            }
            catch
            {
            }
        }

        private static string HostsFilePath => Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.System),
            "drivers",
            "etc",
            "hosts");

        // Text must already have Rocket Swap's managed block removed.
        internal static bool HasUnmanagedCatalogEntry(string text)
        {
            foreach (string line in text.Split(new[] { "\r\n", "\n" }, StringSplitOptions.None))
            {
                string active = line.Split('#')[0].Trim();
                if (active.Length == 0)
                    continue;
                string[] fields = active.Split((char[])null, StringSplitOptions.RemoveEmptyEntries);
                if (fields.Skip(1).Any(field => field.Equals(CatalogHost, StringComparison.OrdinalIgnoreCase)))
                    return true;
            }
            return false;
        }

        private static InvalidOperationException UnmanagedHostsEntryError() => new InvalidOperationException(
            "The Windows hosts file already redirects config.psynet.gg outside Rocket Swap's managed block. " +
            "Stop the other title proxy or remove that entry before launching. stage=catalog_hosts_entry result=unmanaged");

        // Report 31: another tool's hosts entry made DNS return only loopback,
        // which surfaced as a generic DNS error. Check it before resolving.
        private static void ThrowIfUnmanagedHostsEntry()
        {
            string text;
            lock (HostsLock)
            {
                if (!File.Exists(HostsFilePath)) return;
                try { text = File.ReadAllText(HostsFilePath); }
                catch (IOException) { return; }          // AddManagedHostsBlock reports write problems.
                catch (UnauthorizedAccessException) { return; }
            }
            if (HasUnmanagedCatalogEntry(RemoveManagedHostsBlockText(text)))
                throw UnmanagedHostsEntryError();
        }

        private static void AddManagedHostsBlock()
        {
            lock (HostsLock)
            {
                UpdateHostsFile(HostsFilePath, text =>
                {
                    text = RemoveManagedHostsBlockText(text);
                    if (HasUnmanagedCatalogEntry(text))
                        throw UnmanagedHostsEntryError();

                    string separator = text.Contains("\r\n", StringComparison.Ordinal) ? "\r\n" : "\n";
                    return text.TrimEnd('\r', '\n') + separator +
                           HostsBlockStart + separator +
                           "127.0.0.1 " + CatalogHost + separator +
                           HostsBlockEnd + separator;
                });
            }
        }

        private static bool HostsContainsManagedBlock()
        {
            try
            {
                string path = HostsFilePath;
                return File.Exists(path) &&
                       File.ReadAllText(path).IndexOf(HostsBlockStart, StringComparison.Ordinal) >= 0;
            }
            catch
            {
                return false;
            }
        }

        private static void RemoveManagedHostsBlock()
        {
            lock (HostsLock)
            {
                UpdateHostsFile(HostsFilePath, RemoveManagedHostsBlockText);
            }
        }

        private static byte[]? ReadHostsSnapshot(string path)
        {
            try { return File.ReadAllBytes(path); }
            catch (FileNotFoundException) { return null; }
        }

        private static void UpdateHostsFile(string path, Func<string, string> transform)
        {
            const int attempts = 4;
            for (int attempt = 1; attempt <= attempts; attempt++)
            {
                string? temporaryPath = null;
                string step = "read";
                try
                {
                    byte[]? original = ReadHostsSnapshot(path);
                    DecodeTextFile(original ?? Array.Empty<byte>(), out string text, out Encoding encoding, out byte[] preamble);
                    string updated = transform(text ?? "") ?? "";
                    if (string.Equals(text, updated, StringComparison.Ordinal))
                        return;

                    byte[] payload = encoding.GetBytes(updated);
                    byte[] replacement = new byte[preamble.Length + payload.Length];
                    Buffer.BlockCopy(preamble, 0, replacement, 0, preamble.Length);
                    Buffer.BlockCopy(payload, 0, replacement, preamble.Length, payload.Length);

                    step = "stage";
                    temporaryPath = path + ".rocketswap-" + Environment.ProcessId + "-" +
                                    Guid.NewGuid().ToString("N") + ".tmp";
                    File.WriteAllBytes(temporaryPath, replacement);
                    step = "recheck";
                    byte[]? current = ReadHostsSnapshot(path);
                    if ((original is null) == (current is null) &&
                        (original is null || original.AsSpan().SequenceEqual(current)))
                    {
                        if (original is not null)
                        {
                            step = "replace";
                            File.Replace(temporaryPath, path, null, ignoreMetadataErrors: true);
                        }
                        else
                        {
                            step = "create";
                            File.Move(temporaryPath, path);
                        }
                        return;
                    }
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
                {
                    int win32 = ((uint)ex.HResult & 0xffff0000) == 0x80070000 ? ex.HResult & 0xffff : 0;
                    // Windows can deny a replacement briefly. Retry only the same
                    // atomic operation, with a new snapshot and no permission changes.
                    bool canRetry = win32 is 32 or 33 ||
                        (step == "replace" && win32 is 2 or 5) ||
                        (step == "create" && win32 is 80 or 183);
                    if (!canRetry || attempt == attempts)
                        throw new IOException(
                            $"Windows hosts file update failed. stage=hosts_{step} win32={win32} hresult=0x{ex.HResult:X8} attempts={attempt}.", ex);
                }
                finally
                {
                    try { if (temporaryPath is not null) File.Delete(temporaryPath); }
                    catch { }
                }
                if (attempt < attempts) Thread.Sleep(60 << (attempt - 1));
            }

            throw new IOException(
                "The Windows hosts file changed while RocketSwap was updating it. stage=hosts_recheck result=snapshot_changed attempts=4.");
        }

        private static void DecodeTextFile(
            byte[] bytes,
            out string text,
            out Encoding encoding,
            out byte[] preamble)
        {
            bytes ??= Array.Empty<byte>();
            if (bytes.Length >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF)
            {
                encoding = Utf8NoBom;
                preamble = new byte[] { 0xEF, 0xBB, 0xBF };
                text = encoding.GetString(bytes, 3, bytes.Length - 3);
                return;
            }

            if (bytes.Length >= 2 && bytes[0] == 0xFF && bytes[1] == 0xFE)
            {
                encoding = Encoding.Unicode;
                preamble = new byte[] { 0xFF, 0xFE };
                text = encoding.GetString(bytes, 2, bytes.Length - 2);
                return;
            }

            if (bytes.Length >= 2 && bytes[0] == 0xFE && bytes[1] == 0xFF)
            {
                encoding = Encoding.BigEndianUnicode;
                preamble = new byte[] { 0xFE, 0xFF };
                text = encoding.GetString(bytes, 2, bytes.Length - 2);
                return;
            }

            try
            {
                encoding = new UTF8Encoding(false, true);
                text = encoding.GetString(bytes);
            }
            catch (DecoderFallbackException)
            {
                // Latin-1 is used as a byte-preserving fallback for legacy ANSI
                // comments; every original byte round-trips unchanged.
                encoding = Encoding.Latin1;
                text = encoding.GetString(bytes);
            }
            preamble = Array.Empty<byte>();
        }

        private static string RemoveManagedHostsBlockText(string text)
        {
            text ??= "";
            string cleaned = ManagedHostsBlock.Replace(text, "");
            if (cleaned.IndexOf(HostsBlockStart, StringComparison.Ordinal) < 0 &&
                cleaned.IndexOf(HostsBlockEnd, StringComparison.Ordinal) < 0)
            {
                return cleaned;
            }

            // Repair a partially written legacy block without restoring a whole-file
            // backup or touching unrelated entries.
            string separator = cleaned.Contains("\r\n", StringComparison.Ordinal) ? "\r\n" : "\n";
            bool hadTrailingNewline = cleaned.EndsWith("\n", StringComparison.Ordinal);
            List<string> lines = cleaned
                .Split(new[] { "\r\n", "\n" }, StringSplitOptions.None)
                .Where(line =>
                {
                    string trimmed = line.Trim();
                    if (trimmed.Equals(HostsBlockStart, StringComparison.Ordinal) ||
                        trimmed.Equals(HostsBlockEnd, StringComparison.Ordinal))
                    {
                        return false;
                    }

                    string active = line.Split('#')[0].Trim();
                    string[] fields = active.Split((char[])null, StringSplitOptions.RemoveEmptyEntries);
                    return fields.Length != 2 ||
                           !fields[0].Equals("127.0.0.1", StringComparison.OrdinalIgnoreCase) ||
                           !fields[1].Equals(CatalogHost, StringComparison.OrdinalIgnoreCase);
                })
                .ToList();
            if (hadTrailingNewline && lines.Count > 0 && lines[lines.Count - 1].Length != 0)
                lines.Add("");
            return string.Join(separator, lines);
        }

        private static void CleanupStaleCore(bool throwOnFailure, bool ownsCatalogPort = false)
        {
            if (GameSessionGuard.IsRunning()) {
                if (throwOnFailure) GameSessionGuard.RequireClosed();
                return;
            }
            List<Exception> failures = new List<Exception>();
            try
            {
                RemoveManagedHostsBlock();
                RemoveStaleLegacySpawnerBlock(ownsCatalogPort);
                FlushDnsCache();
            }
            catch (Exception ex)
            {
                failures.Add(new InvalidOperationException(
                    "Rocket Swap could not remove its config.psynet.gg hosts entry.",
                    ex));
            }

            try
            {
                if (File.Exists(CertificateMarkerPath))
                {
                    string thumbprint = NormalizeThumbprint(File.ReadAllText(CertificateMarkerPath));
                    if (thumbprint.Length == 40 && thumbprint.All(Uri.IsHexDigit))
                        RemoveTrustedRoot(thumbprint);
                    RemoveManagedTrustedRoots();
                    File.Delete(CertificateMarkerPath);
                }
                else
                {
                    // The custom non-critical extension identifies only certificates
                    // generated by this feature, so cleanup remains precise even if a
                    // crash or manual action removed/corrupted the thumbprint marker.
                    RemoveManagedTrustedRoots();
                }
            }
            catch (Exception ex)
            {
                failures.Add(new InvalidOperationException(
                    "Rocket Swap could not remove its temporary title-proxy certificate.",
                    ex));
            }

            try { OpenSslEndpointTrust.Recover(Path.Combine(DataDirectory, "openssl-endpoint.json"), OpenSslEndpointTrust.BundlePath); }
            catch (Exception ex) { failures.Add(new InvalidOperationException("RocketSwap could not restore the OpenSSL trust bundle.", ex)); }

            if (throwOnFailure && failures.Count == 1)
                throw failures[0];
            if (throwOnFailure && failures.Count > 1)
                throw new AggregateException("Title-proxy cleanup needs attention.", failures);
        }

        private static void RemoveStaleLegacySpawnerBlock(bool ownsCatalogPort = false)
        {
            if (!File.Exists(HostsFilePath))
                return;

            // Older name-spoof builds could be interrupted after adding their
            // hosts redirect but before removing it. Only reclaim that block
            // when nothing is listening on the shared loopback HTTPS port.
            TcpListener probe = null;
            try
            {
                if (!ownsCatalogPort) {
                    probe = new TcpListener(IPAddress.Loopback, HttpsPort);
                    probe.Start(1);
                }
            }
            catch (SocketException)
            {
                return; // A live local proxy owns the redirect; leave it alone.
            }
            finally
            {
                try { probe?.Stop(); } catch { }
            }

            lock (HostsLock)
            {
                UpdateHostsFile(HostsFilePath, text => LegacySpawnerHostsBlock.Replace(text ?? "", ""));
            }
        }

        private static void RemoveTrustedRoot(string thumbprint)
        {
            if (string.IsNullOrWhiteSpace(thumbprint))
                return;
            if (thumbprint.Length != 40 || thumbprint.Any(ch => !Uri.IsHexDigit(ch)))
                throw new InvalidDataException("The saved title-proxy certificate thumbprint was invalid.");

            List<Exception> failures = new List<Exception>();
            foreach (StoreLocation storeLocation in TrustedRootStoreLocations)
            {
                try
                {
                    RemoveTrustedRoot(storeLocation, thumbprint);
                }
                catch (Exception ex)
                {
                    failures.Add(new InvalidOperationException(
                        $"Could not remove the temporary title CA from the {storeLocation} root store.",
                        ex));
                }
            }

            if (failures.Count == 1)
                throw failures[0];
            if (failures.Count > 1)
                throw new AggregateException("Temporary title CA cleanup failed in multiple root stores.", failures);
        }

        private static void RemoveManagedTrustedRoots()
        {
            List<Exception> failures = new List<Exception>();
            foreach (StoreLocation storeLocation in TrustedRootStoreLocations)
            {
                try
                {
                    RemoveManagedTrustedRoots(storeLocation);
                }
                catch (Exception ex)
                {
                    failures.Add(new InvalidOperationException(
                        $"Could not remove managed title CAs from the {storeLocation} root store.",
                        ex));
                }
            }

            if (failures.Count == 1)
                throw failures[0];
            if (failures.Count > 1)
                throw new AggregateException("Managed title CA cleanup failed in multiple root stores.", failures);
        }

        private static void AddTrustedRoot(StoreLocation storeLocation, byte[] certificateBytes)
        {
            using var store = new X509Store(StoreName.Root, storeLocation);
            store.Open(OpenFlags.ReadWrite);
            using X509Certificate2 publicCertificate =
                X509CertificateLoader.LoadCertificate(certificateBytes);
            store.Add(publicCertificate);
        }

        private static void RemoveTrustedRoot(StoreLocation storeLocation, string thumbprint)
        {
            // Read first so ordinary non-elevated startup does not request write
            // access to LocalMachine when there is no interrupted title session.
            bool exists;
            using (var readStore = new X509Store(StoreName.Root, storeLocation))
            {
                readStore.Open(OpenFlags.ReadOnly);
                X509Certificate2Collection matches = readStore.Certificates.Find(
                    X509FindType.FindByThumbprint,
                    thumbprint,
                    validOnly: false);
                exists = matches.Count > 0;
                foreach (X509Certificate2 certificate in matches)
                    certificate.Dispose();
            }

            if (!exists)
                return;

            using var writeStore = new X509Store(StoreName.Root, storeLocation);
            writeStore.Open(OpenFlags.ReadWrite);
            X509Certificate2Collection writeMatches = writeStore.Certificates.Find(
                X509FindType.FindByThumbprint,
                thumbprint,
                validOnly: false);
            foreach (X509Certificate2 certificate in writeMatches)
            {
                writeStore.Remove(certificate);
                certificate.Dispose();
            }
        }

        private static void RemoveManagedTrustedRoots(StoreLocation storeLocation)
        {
            List<string> thumbprints = new List<string>();
            using (var readStore = new X509Store(StoreName.Root, storeLocation))
            {
                readStore.Open(OpenFlags.ReadOnly);
                foreach (X509Certificate2 certificate in readStore.Certificates.Cast<X509Certificate2>().ToList())
                {
                    try
                    {
                        if (IsManagedTrustedRoot(certificate))
                            thumbprints.Add(NormalizeThumbprint(certificate.Thumbprint));
                    }
                    finally
                    {
                        certificate.Dispose();
                    }
                }
            }

            foreach (string thumbprint in thumbprints.Where(value => value.Length == 40).Distinct())
                RemoveTrustedRoot(storeLocation, thumbprint);
        }

        private static bool IsManagedTrustedRoot(X509Certificate2 certificate)
        {
            try
            {
                bool hasMarker = certificate.Extensions
                    .Cast<X509Extension>()
                    .Any(extension =>
                        string.Equals(
                            extension.Oid?.Value,
                            ManagedCertificateExtensionOid,
                            StringComparison.Ordinal) &&
                        extension.RawData.SequenceEqual(new byte[] { 0x05, 0x00 }));

                string commonName = certificate.GetNameInfo(
                    X509NameType.SimpleName,
                    forIssuer: false);
                return hasMarker &&
                       (string.Equals(commonName, CatalogHost, StringComparison.OrdinalIgnoreCase) ||
                        string.Equals(commonName, LegacyCertificateCommonName, StringComparison.Ordinal));
            }
            catch (ArgumentException)
            {
                // An unrelated malformed certificate must not prevent the exact
                // Rocket Swap marker/thumbprint cleanup from running.
                return false;
            }
            catch (CryptographicException)
            {
                return false;
            }
        }

        private static void WriteCertificateMarker(string thumbprint)
        {
            Directory.CreateDirectory(DataDirectory);
            string temporaryPath = CertificateMarkerPath + "." +
                                   Environment.ProcessId + "." +
                                   Guid.NewGuid().ToString("N") + ".tmp";
            try
            {
                File.WriteAllText(temporaryPath, thumbprint, Utf8NoBom);
                File.Move(temporaryPath, CertificateMarkerPath, overwrite: true);
            }
            finally
            {
                try
                {
                    if (File.Exists(temporaryPath))
                        File.Delete(temporaryPath);
                }
                catch
                {
                }
            }
        }

        private static string NormalizeThumbprint(string value)
        {
            return new string((value ?? "")
                .Where(Uri.IsHexDigit)
                .Select(char.ToUpperInvariant)
                .ToArray());
        }

        private static bool IsAdministrator()
        {
            try
            {
                using WindowsIdentity identity = WindowsIdentity.GetCurrent();
                return new WindowsPrincipal(identity).IsInRole(WindowsBuiltInRole.Administrator);
            }
            catch
            {
                return false;
            }
        }

        private static void FlushDnsCache()
        {
            try
            {
                string ipconfig = Path.Combine(
                    Environment.GetFolderPath(Environment.SpecialFolder.System),
                    "ipconfig.exe");
                using Process process = Process.Start(new ProcessStartInfo
                {
                    FileName = ipconfig,
                    Arguments = "/flushdns",
                    UseShellExecute = false,
                    CreateNoWindow = true,
                    WindowStyle = ProcessWindowStyle.Hidden
                });
                process?.WaitForExit(5000);
            }
            catch
            {
                // DNS will naturally expire; cleanup should not fail only because
                // the cache flush utility was unavailable.
            }
        }

        internal static string SpawnLiveItems(string request)
        {
            ProductDeliveryRelay relay;
            lock (LifecycleLock) relay = productRelay;
            if (relay == null) throw new IOException("Live inventory is not connected. Launch through RocketSwap and wait at the main menu.");
            var parsed=JToken.Parse(request);
            if(parsed is JObject command && command.Value<string>("operation")=="cosmeticCredits") {
                if(command["amount"]?.Type!=JTokenType.Integer)throw new ArgumentException("Invalid cosmetic credit amount.");
                return relay.SetCosmeticCreditsAsync(command.Value<int>("amount")).GetAwaiter().GetResult().ToString(Formatting.None);
            }
            return relay.SpawnLiveAsync((JArray)parsed).GetAwaiter().GetResult().ToString(Formatting.None);
        }

        private static void EnsureProductRelay(int trackedProductId)
        {
            if (productRelay != null)
                return;

            string root = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                "RocketSwapRS");
            string pending = Path.Combine(root, "pending-local-product.json");
            string registry = Path.Combine(root, "spawned-local-products.json");
            var relay = new ProductDeliveryRelay(pending, registry, activeLog);
            try
            {
                relay.Start();
                productRelay = relay;
                Log("Items: in-process local inventory relay ready on 127.0.0.1:8025.", false);
            }
            catch
            {
                relay.Dispose();
                throw;
            }
        }

        private static void TryStopListener()
        {
            try
            {
                catalogServer?.Dispose();
            }
            catch
            {
            }

            catalogServer = null;
        }

        private static void DisposeNetworkState()
        {
            try
            {
                upstreamClient?.Dispose();
            }
            catch
            {
            }
            upstreamClient = null;

            try
            {
                localPsyNetClient?.Dispose();
            }
            catch
            {
            }
            localPsyNetClient = null;

            try
            {
                productRelay?.Dispose();
            }
            catch
            {
            }
            productRelay = null;

            try
            {
                serverCertificate?.Dispose();
            }
            catch
            {
            }
            serverCertificate = null;

        }

        private static void Log(string message, bool isError)
        {
            try
            {
                Volatile.Read(ref activeLog)?.Invoke(message, isError);
            }
            catch
            {
            }
        }

        private sealed class ProxyRequest
        {
            public string Method { get; set; } = "GET";
            public string Target { get; set; } = "/";
            public List<KeyValuePair<string, string>> Headers { get; set; } = new List<KeyValuePair<string, string>>();
            public byte[] Body { get; set; } = Array.Empty<byte>();
        }
    }
}
