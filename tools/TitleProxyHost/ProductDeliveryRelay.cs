using Newtonsoft.Json;
using Newtonsoft.Json.Linq;
using System;
using System.Collections.Generic;
using System.Collections.Specialized;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.WebSockets;
using System.Numerics;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace Rocket_Swap
{
    /// <summary>
    /// In-process PsyNet relay used only for RocketSwap's local inventory records.
    /// Keeping it in this assembly avoids the former Python -> Go child-process chain.
    /// </summary>
    internal sealed partial class ProductDeliveryRelay : IDisposable
    {
        private const string ResponseSigningKey = "3b932153785842ac927744b292e40e52";
        private const string UpstreamHttp = "https://api.rlpp.psynet.gg";
        private const string UpstreamWebSocket = "wss://ws.rlpp.psynet.gg/ws/gc2";
        private readonly string pendingPath;
        private readonly string registryPath;
        private readonly Action<string, bool> log;
        private readonly ProductInjector injector;
        private readonly HttpListener listener = new HttpListener();
        private readonly HttpClient upstream;
        private readonly CancellationTokenSource cancellation = new CancellationTokenSource();
        private Task acceptLoop;

        internal ProductDeliveryRelay(string pendingPath, string registryPath, Action<string, bool> log)
        {
            this.pendingPath = pendingPath;
            this.registryPath = registryPath;
            this.log = log;
            injector = new ProductInjector(pendingPath, registryPath) {
                ReportError = log,
                SuppressInventoryInstance = instance => livePendingInstances.ContainsKey(instance),
                IncludeProduct = ShouldIncludeLocalProduct
            };
            upstream = new HttpClient(new SocketsHttpHandler
            {
                UseProxy = false,
                AutomaticDecompression = DecompressionMethods.None,
                AllowAutoRedirect = false,
                ConnectTimeout = TimeSpan.FromSeconds(10)
            }) { Timeout = TimeSpan.FromSeconds(30) };
        }

        internal void Start()
        {
            listener.Prefixes.Add("http://127.0.0.1:8025/");
            listener.Start();
            acceptLoop = Task.Run(() => AcceptLoopAsync(cancellation.Token));
        }

        private async Task AcceptLoopAsync(CancellationToken token)
        {
            while (!token.IsCancellationRequested)
            {
                try
                {
                    HttpListenerContext context = await listener.GetContextAsync().WaitAsync(token).ConfigureAwait(false);
                    _ = Task.Run(() => HandleAsync(context, token), token);
                }
                catch (OperationCanceledException) { return; }
                catch (HttpListenerException) when (token.IsCancellationRequested) { return; }
                catch (ObjectDisposedException) { return; }
                catch (Exception ex) { log?.Invoke("Items: local relay listener error: " + ex.Message, true); }
            }
        }

        private async Task HandleAsync(HttpListenerContext context, CancellationToken token)
        {
            try
            {
                if (!AllowsCaller(context.Request.Headers["Origin"] ?? "", context.Request.Headers["Sec-Fetch-Site"] ?? ""))
                {
                    log?.Invoke("Items: local relay refused a request from a web page.", true);
                    context.Response.StatusCode = 403;
                    context.Response.Close();
                    return;
                }
                if (context.Request.IsWebSocketRequest)
                    await HandleWebSocketAsync(context, token).ConfigureAwait(false);
                else
                    await HandleHttpAsync(context, token).ConfigureAwait(false);
            }
            catch (OperationCanceledException) { }
            catch (Exception ex)
            {
                log?.Invoke("Items: local relay request failed: " + ex.Message, true);
                try { context.Response.StatusCode = 502; context.Response.Close(); } catch { }
            }
        }

        // Any web page can send requests to a local port, and browsers mark them
        // with these headers. Rocket League is not a browser; an Origin naming
        // its own servers is accepted in case a game build sends one.
        internal static bool AllowsCaller(string origin, string fetchSite)
        {
            if (fetchSite.Length > 0) return false;
            if (origin.Length == 0) return true;
            return Uri.TryCreate(origin, UriKind.Absolute, out var uri) && uri.Scheme == Uri.UriSchemeHttps &&
                (uri.Host.Equals("psynet.gg", StringComparison.OrdinalIgnoreCase) ||
                 uri.Host.EndsWith(".psynet.gg", StringComparison.OrdinalIgnoreCase));
        }

        private async Task HandleHttpAsync(HttpListenerContext context, CancellationToken token)
        {
            byte[] requestBody;
            using (var body = new MemoryStream())
            {
                await context.Request.InputStream.CopyToAsync(body, token).ConfigureAwait(false);
                requestBody = body.ToArray();
            }

            string service = context.Request.Headers["PsyService"] ?? ServiceFromPath(context.Request.Url?.AbsolutePath);
            if(service.StartsWith("RocketSwap/",StringComparison.OrdinalIgnoreCase)) {
                await HandleInventoryHttpAsync(context,service,requestBody,token).ConfigureAwait(false);return;
            }
            if (TryHandleLocalShopPurchase(service, context.Request.Headers, requestBody, out int localStatus, out string localPsyTime, out string localPsySig, out byte[] localBody) ||
                TryHandleLocalContainerUnlock(service, context.Request.Headers, requestBody, out localStatus, out localPsyTime, out localPsySig, out localBody))
            {
                context.Response.StatusCode = localStatus;
                context.Response.ContentType = "application/json";
                context.Response.Headers["Cache-Control"] = "no-store";
                if (localPsyTime.Length > 0) context.Response.Headers["PsyTime"] = localPsyTime;
                if (localPsySig.Length > 0) context.Response.Headers["PsySig"] = localPsySig;
                context.Response.ContentLength64 = localBody.Length;
                if (localBody.Length > 0) await context.Response.OutputStream.WriteAsync(localBody, token).ConfigureAwait(false);
                context.Response.Close();
                return;
            }
            // HTTP v2 can omit PsyRequestID. Keep local correlation without
            // adding a new request ID to the game's upstream protocol.
            string requestId = context.Request.Headers["PsyRequestID"] ?? "";
            if (string.IsNullOrWhiteSpace(requestId)) requestId = "http-" + Guid.NewGuid().ToString("N");
            injector.ObserveRequest(service, requestId, requestBody);

            string target = UpstreamHttp + (context.Request.RawUrl ?? "/");
            using var request = new HttpRequestMessage(new HttpMethod(context.Request.HttpMethod), target);
            if (requestBody.Length > 0) request.Content = new ByteArrayContent(requestBody);
            CopyRequestHeaders(context.Request.Headers, request);
            if (string.IsNullOrWhiteSpace(request.Headers.GetValuesOrEmpty("PsyService").FirstOrDefault()) && service.Length > 0)
                request.Headers.TryAddWithoutValidation("PsyService", service);
            request.Headers.Remove("Accept-Encoding");
            request.Headers.TryAddWithoutValidation("Accept-Encoding", "identity");

            using HttpResponseMessage response = await upstream.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, token).ConfigureAwait(false);
            byte[] responseBody = response.Content == null ? Array.Empty<byte>() :
                await response.Content.ReadAsByteArrayAsync(token).ConfigureAwait(false);
            string psyTime = Header(response, "PsyTime");
            string psySig = Header(response, "PsySig");
            PingConnectionObserver.Observe(responseBody);

            if (service.Contains("Auth/AuthPlayer", StringComparison.OrdinalIgnoreCase))
            {
                ResetSessionWalletLatchIfNewGame();
                byte[] rewritten = RewriteWebSocketUrl(responseBody);
                if (!ReferenceEquals(rewritten, responseBody)) { responseBody = rewritten; psySig = Sign(psyTime, responseBody); }
            }
            if (injector.TryMutate(service, requestId, psyTime, responseBody, out byte[] mutated, out string signature))
            {
                responseBody = mutated;
                psySig = signature;
            }
            if (ObserveAndMutateShopResponse(service, context.Request.Headers, requestBody, psyTime, ref responseBody, ref psySig))
            {
                // Wallet balance or shop cache updated locally.
            }

            context.Response.StatusCode = (int)response.StatusCode;
            foreach (var header in response.Headers)
                if (!IsRestrictedResponseHeader(header.Key)) context.Response.Headers[header.Key] = string.Join(", ", header.Value);
            if (response.Content != null)
                foreach (var header in response.Content.Headers)
                    if (!IsRestrictedResponseHeader(header.Key)) context.Response.Headers[header.Key] = string.Join(", ", header.Value);
            if (psySig.Length > 0) context.Response.Headers["PsySig"] = psySig;
            context.Response.ContentLength64 = responseBody.Length;
            await context.Response.OutputStream.WriteAsync(responseBody, token).ConfigureAwait(false);
            context.Response.Close();
        }

        private async Task HandleWebSocketAsync(HttpListenerContext context, CancellationToken token)
        {
            HttpListenerWebSocketContext accepted = await context.AcceptWebSocketAsync(null).ConfigureAwait(false);
            using WebSocket client = accepted.WebSocket;
            await RunWebSocketSessionAsync(client, context.Request.Headers.AllKeys
                .Where(name => name != null).Select(name => new KeyValuePair<string,string>(name, context.Request.Headers[name] ?? "")), token).ConfigureAwait(false);
        }

        private async Task RunWebSocketSessionAsync(WebSocket client, IEnumerable<KeyValuePair<string,string>> headers, CancellationToken token)
        {
            using var server = new ClientWebSocket();
            foreach (string name in new[] { "PsyBuildID", "User-Agent", "PsyEnvironment", "PsyToken", "PsySessionID", "FeatureSet" })
            {
                string value = headers.FirstOrDefault(h => h.Key.Equals(name, StringComparison.OrdinalIgnoreCase)).Value;
                if (!string.IsNullOrWhiteSpace(value))
                    try { server.Options.SetRequestHeader(name, value); } catch { }
            }
            await server.ConnectAsync(new Uri(UpstreamWebSocket), token).ConfigureAwait(false);
            using var linked = CancellationTokenSource.CreateLinkedTokenSource(token);
            var session = new LiveSession(client);
            lock (liveGate) liveSession = session;
            log?.Invoke("Items: live inventory session connected.", false);
            Task upstreamTask = RelayMessagesAsync(server, client, false, linked.Token, session);
            Task downstreamTask = RelayMessagesAsync(client, server, true, linked.Token, session);
            Task restoreTask = RestoreRegisteredItemsAsync(session);
            await Task.WhenAny(upstreamTask, downstreamTask).ConfigureAwait(false);
            lock (liveGate) { if (ReferenceEquals(liveSession, session)) liveSession = null; }
            session.Disconnected.Cancel();
            log?.Invoke("Items: live inventory session disconnected; waiting for the game to reconnect.", false);
            linked.Cancel();
            try { await Task.WhenAll(upstreamTask, downstreamTask, restoreTask).ConfigureAwait(false); } catch { }
        }

        private async Task RelayMessagesAsync(WebSocket source, WebSocket destination, bool clientToServer, CancellationToken token, LiveSession session)
        {
            byte[] buffer = new byte[64 * 1024];
            while (!token.IsCancellationRequested && source.State == WebSocketState.Open && destination.State == WebSocketState.Open)
            {
                using var message = new MemoryStream();
                WebSocketReceiveResult received;
                do
                {
                    received = await source.ReceiveAsync(new ArraySegment<byte>(buffer), token).ConfigureAwait(false);
                    if (received.MessageType == WebSocketMessageType.Close) return;
                    message.Write(buffer, 0, received.Count);
                    if (message.Length > 4 * 1024 * 1024) throw new InvalidDataException("PsyNet WebSocket message was too large.");
                } while (!received.EndOfMessage);

                byte[] payload = message.ToArray();
                if (!clientToServer) PingConnectionObserver.Observe(payload);
                if (clientToServer && ConsumeLiveReply(source, payload, session)) continue;
                if (clientToServer && ShouldBlockClientWebSocketPurchase(payload)) continue;
                if (clientToServer) injector.ObserveEnvelope(payload);
                else if (injector.TryMutateEnvelope(payload, out byte[] mutated)) payload = mutated;
                if (!clientToServer) {
                    if (session != null && ReferenceEquals(session.Client, destination)) {
                        await SendToGameAsync(session, payload, received.MessageType, token).ConfigureAwait(false);
                        continue;
                    }
                }
                await destination.SendAsync(new ArraySegment<byte>(payload), received.MessageType, true, token).ConfigureAwait(false);
            }
        }

        private static byte[] RewriteWebSocketUrl(byte[] body)
        {
            // Build 10897 requires the official authenticated persistent endpoint.
            // Preserve the official
            // authenticated WebSocket destination and its exact response bytes.
            // HTTP catalog/account customization remains independent of this connection.
            return body;
        }

        private static void CopyRequestHeaders(NameValueCollection headers, HttpRequestMessage request)
        {
            foreach (string name in headers.AllKeys)
            {
                if (string.IsNullOrWhiteSpace(name) || name.Equals("Host", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals("Content-Length", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals("Connection", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals("Transfer-Encoding", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals("PsyInventoryToken", StringComparison.OrdinalIgnoreCase)) continue;
                string value = headers[name] ?? "";
                if (!request.Headers.TryAddWithoutValidation(name, value))
                    request.Content?.Headers.TryAddWithoutValidation(name, value);
            }
        }

        private static bool IsRestrictedResponseHeader(string name) =>
            name.Equals("Content-Length", StringComparison.OrdinalIgnoreCase) ||
            name.Equals("Transfer-Encoding", StringComparison.OrdinalIgnoreCase) ||
            name.Equals("Connection", StringComparison.OrdinalIgnoreCase) ||
            name.Equals("Keep-Alive", StringComparison.OrdinalIgnoreCase);

        private static string Header(HttpResponseMessage response, string name)
        {
            if (response.Headers.TryGetValues(name, out IEnumerable<string> values)) return values.FirstOrDefault() ?? "";
            if (response.Content != null && response.Content.Headers.TryGetValues(name, out values)) return values.FirstOrDefault() ?? "";
            return "";
        }

        private static string ServiceFromPath(string path)
        {
            string[] parts = (path ?? "").Trim('/').Split('/');
            if (parts.Length < 4 || !parts[0].Equals("rpc", StringComparison.OrdinalIgnoreCase)) return "";
            return string.Join("/", parts.Skip(1).Take(parts.Length - 2)) + " " + parts[^1].ToLowerInvariant();
        }

        private static string Sign(string psyTime, byte[] body)
        {
            using var hmac = new HMACSHA256(Encoding.ASCII.GetBytes(ResponseSigningKey));
            byte[] prefix = Encoding.UTF8.GetBytes((psyTime ?? "") + "-");
            byte[] data = new byte[prefix.Length + body.Length];
            Buffer.BlockCopy(prefix, 0, data, 0, prefix.Length);
            Buffer.BlockCopy(body, 0, data, prefix.Length, body.Length);
            return Convert.ToBase64String(hmac.ComputeHash(data));
        }

        public void Dispose()
        {
            lock(liveGate) {
                if(httpInventory!=null && liveSession?.Client==httpInventory)liveSession.Disconnected.Cancel();
                httpInventory?.Dispose();
            }
            cancellation.Cancel();
            try { listener.Stop(); } catch { }
            try { listener.Close(); } catch { }
            try { acceptLoop?.Wait(3000); } catch { }
            upstream.Dispose();
            cancellation.Dispose();
        }

        private sealed class ProductInjector
        {
            private readonly object gate = new object();
            private readonly string pendingPath;
            private readonly string registryPath;
            private readonly Dictionary<string, RequestInfo> requests = new Dictionary<string, RequestInfo>(StringComparer.OrdinalIgnoreCase);
            private bool delivered;
            private readonly HashSet<string> localPlayerIds = new(StringComparer.OrdinalIgnoreCase);
            internal Action<string, bool> ReportError;
            internal Func<string, bool> SuppressInventoryInstance;
            internal Func<JObject, bool> IncludeProduct;

            internal ProductInjector(string pendingPath, string registryPath)
            {
                this.pendingPath = pendingPath;
                this.registryPath = registryPath;
            }

            internal void ObserveRequest(string service, string requestId, byte[] body)
            {
                if (string.IsNullOrWhiteSpace(service) || string.IsNullOrWhiteSpace(requestId)) return;
                JToken parsed = TryParse(body);
                lock (gate) requests[requestId] = new RequestInfo(service, parsed);
            }

            internal void ObserveEnvelope(byte[] raw)
            {
                Envelope envelope = ParseEnvelope(raw);
                ObserveRequest(envelope.Service, envelope.RequestId, envelope.RawBody);
            }

            internal bool TryMutateEnvelope(byte[] raw, out byte[] mutated)
            {
                Envelope envelope = ParseEnvelope(raw);
                string service = envelope.Service;
                JToken requestBody = null;
                lock (gate)
                {
                    if (requests.TryGetValue(envelope.RequestId, out RequestInfo request))
                    {
                        if (service.Length == 0) service = request.Service;
                        requestBody = request.Body;
                        requests.Remove(envelope.RequestId);
                    }
                }
                if (!TryMutateCore(service, requestBody, envelope.PsyTime, envelope.RawBody, out byte[] body, out string signature))
                {
                    mutated = raw;
                    return false;
                }
                if (envelope.HeaderLines.Count == 0)
                {
                    // Current PsyNet WebSocket replies may be plain JSON rather
                    // than HTTP-style pseudo-header envelopes.
                    mutated = body;
                    return true;
                }
                var headers = new List<string>(envelope.HeaderLines);
                SetHeader(headers, "PsySig", signature);
                mutated = Encoding.UTF8.GetBytes(string.Join("\r\n", headers) + "\r\n\r\n" + Encoding.UTF8.GetString(body));
                return true;
            }

            internal bool TryMutate(string service, string requestId, string psyTime, byte[] body, out byte[] mutated, out string signature)
            {
                JToken requestBody = null;
                lock (gate)
                {
                    if (requests.TryGetValue(requestId, out RequestInfo request))
                    {
                        if (string.IsNullOrWhiteSpace(service)) service = request.Service;
                        requestBody = request.Body;
                        requests.Remove(requestId);
                    }
                }
                return TryMutateCore(service, requestBody, psyTime, body, out mutated, out signature);
            }

            private bool TryMutateCore(string service, JToken requestBody, string psyTime, byte[] rawBody, out byte[] mutated, out string signature)
            {
                mutated = rawBody;
                signature = "";
                bool IsService(string name) => (service ?? "").Split(' ', 2)[0].Equals(name, StringComparison.OrdinalIgnoreCase);
                if (IsService("Auth/AuthPlayer"))
                {
                    // Learn only successful local authentication requests. The
                    // title endpoint also queries opponents and party members.
                    var auth = TryParse(rawBody) as JObject;
                    if (auth?["Result"] is JObject && (auth["Error"] == null || auth["Error"].Type == JTokenType.Null))
                    {
                        var ids = PlayerIds((requestBody as JObject)?["PlayerID"]);
                        foreach (string key in new[] { "EpicAccountId", "EpicAccountID", "PlayerID" }) {
                            ids.UnionWith(PlayerIds((requestBody as JObject)?[key]));
                            ids.UnionWith(PlayerIds((auth["Result"] as JObject)?[key]));
                        }
                        if (ids.Count > 0) lock (gate) {
                            localPlayerIds.Clear();
                            foreach (string id in ids) localPlayerIds.Add(id);
                        }
                    }
                    return false;
                }
                bool titleList = IsService("Players/GetPlayerTitles");
                if (titleList)
                {
                    var requested = PlayerIds((requestBody as JObject)?["PlayerID"]);
                    lock (gate) if (!requested.Any(localPlayerIds.Contains)) return false;
                }
                bool inventory = service.Equals("Products/GetPlayerProducts v2", StringComparison.OrdinalIgnoreCase);
                bool loadout = service.Equals("Products/GetLoadoutProducts v2", StringComparison.OrdinalIgnoreCase);
                bool entitlement = service.Equals("Products/CrossEntitlement/GetProductStatus v1", StringComparison.OrdinalIgnoreCase);
                if (!inventory && !loadout && !entitlement && !titleList) return false;
                List<PendingProduct> products;
                try { products = LoadProducts(); }
                catch (IOException error) {
                    ReportError?.Invoke("Items: saved inventory could not be restored: " + error.Message, true);
                    return false; // Preserve the server's real owned inventory response.
                }
                if (loadout)
                {
                    HashSet<string> requested = CollectInstanceIds(requestBody);
                    products = products.Where(p => requested.Contains(NormalizeInstanceId(p.InstanceID))).ToList();
                }
                if (inventory && SuppressInventoryInstance != null)
                    products = products.Where(product => !SuppressInventoryInstance(product.InstanceID)).ToList();
                if (products.Count == 0) return false;
                JObject document;
                try { document = JObject.Parse(Encoding.UTF8.GetString(rawBody)); } catch { return false; }
                if (document["Error"] != null && document["Error"].Type != JTokenType.Null) return false;
                if (document["Result"] is not JObject result) return false;

                bool changed = titleList ? InjectTitleIds(result, products) :
                    entitlement ? InjectEntitlements(result, products) : InjectProducts(result, products);
                if (!changed) return false;
                mutated = Encoding.UTF8.GetBytes(document.ToString(Formatting.None));
                signature = Sign(psyTime, mutated);
                if (inventory && !delivered && !string.IsNullOrWhiteSpace(pendingPath))
                {
                    delivered = true;
                    try { File.Delete(pendingPath); } catch { }
                }
                return true;
            }

            private static HashSet<string> PlayerIds(JToken player)
            {
                var ids = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                void Add(JToken value)
                {
                    if (value == null || value.Type is not (JTokenType.String or JTokenType.Integer)) return;
                    string text = value.ToString().Trim();
                    if (text.Contains('|')) {
                        string[] parts = text.Split('|');
                        if (parts.Length != 3 || parts[2] != "0") return;
                        text = parts[1];
                    }
                    text = text.Replace("-", "");
                    if (text.Length > 0 && text != "0") ids.Add(text);
                }
                if (player is JObject obj) {
                    if (obj["SplitscreenID"] != null &&
                        (!int.TryParse(obj["SplitscreenID"].ToString(), out int split) || split != 0)) return ids;
                    foreach (string key in new[] { "ID", "Id", "Uid", "UID", "UniqueID", "PlayerID", "EpicAccountId", "EpicAccountID" })
                        Add(obj[key]);
                } else Add(player);
                return ids;
            }

            private static bool InjectTitleIds(JObject result, List<PendingProduct> products)
            {
                // PRI_TA.SyncPlayerTitle/HandlePlayerTitle validates the selected
                // FullLoadouts.Title against this list before setting PRI.Title.
                // Product loadout restoration alone cannot keep that field alive.
                if (result["Titles"] is not JArray titles || titles.Any(value => value.Type != JTokenType.String)) return false;
                var existing = titles.Values<string>().ToHashSet(StringComparer.OrdinalIgnoreCase);
                bool changed = false;
                foreach (PendingProduct product in products.Where(product => product.ProductID == 3036))
                {
                    foreach (var attribute in product.Attributes ?? new())
                    {
                        if (!attribute.TryGetValue("Key", out var key) || !string.Equals(key?.ToString(), "TitleId", StringComparison.OrdinalIgnoreCase) ||
                            !attribute.TryGetValue("Value", out var value)) continue;
                        string title = value?.ToString() ?? "";
                        if (title.Length == 0 || title.Length > 256 || title.Any(char.IsControl)) continue;
                        if (existing.Add(title)) { titles.Add(title); changed = true; }
                    }
                }
                return changed;
            }

            private List<PendingProduct> LoadProducts()
            {
                var products = new Dictionary<string, PendingProduct>(StringComparer.OrdinalIgnoreCase);
                JArray registered = LocalProductRegistry.Read(registryPath);
                LocalProductRegistry.RecordSession(registryPath, registered.OfType<JObject>());
                // Queued rewards must reach RewardResult before any inventory
                // refresh can classify them as existing/seen products.
                foreach (JObject record in registered.OfType<JObject>()
                    .Where(record => record.Value<bool?>("DeliveryPending") != true &&
                                     (IncludeProduct == null || IncludeProduct(record))))
                    Add(products, record.ToObject<PendingProduct>());
                bool pendingLoaded = false;
                if (File.Exists(pendingPath))
                {
                    try
                    {
                        PendingProduct product = JsonConvert.DeserializeObject<PendingProduct>(File.ReadAllText(pendingPath));
                        pendingLoaded = Add(products, product);
                    }
                    catch { }
                }
                var values = products.Values.ToList();
                LocalProductRegistry.RecordSession(registryPath, values.Select(value => JObject.FromObject(value)));
                if (pendingLoaded && !string.IsNullOrWhiteSpace(registryPath))
                {
                    try
                    {
                        LocalProductRegistry.Update(registryPath, current => {
                            var ids = current.OfType<JObject>().Select(item => NormalizeInstanceId(item.Value<string>("InstanceID")))
                                .ToHashSet(StringComparer.OrdinalIgnoreCase);
                            foreach (var product in values)
                                if (ids.Add(product.InstanceID)) current.Add(JObject.FromObject(product));
                        });
                    }
                    catch { }
                }
                return values;
            }

            private static bool Add(Dictionary<string, PendingProduct> products, PendingProduct product)
            {
                if (product == null || product.ProductID <= 0) return false;
                product.InstanceID = NormalizeInstanceId(product.InstanceID);
                if (product.InstanceID.Length == 0) return false;
                products[product.InstanceID] = product;
                return true;
            }

            private static bool InjectProducts(JObject result, List<PendingProduct> products)
            {
                JArray data = result["ProductData"] as JArray ?? new JArray();
                var existing = data.OfType<JObject>().ToLookup(item =>
                    NormalizeInstanceId(item.Value<string>("InstanceID")), StringComparer.OrdinalIgnoreCase);
                bool changed = false;
                foreach (PendingProduct product in products)
                {
                    var matches = existing[product.InstanceID].ToArray();
                    var local = JObject.FromObject(product);
                    if (matches.Length == 0) { data.Add(local); changed = true; continue; }
                    // Loadout refreshes can include an existing instance with
                    // its painted attribute stripped. Skipping that instance
                    // would downgrade a local painted body to its base body.
                    // Restore only registered local IDs; retain response metadata.
                    foreach (var item in matches)
                        foreach (string field in new[] { "ProductID", "Attributes" })
                            if (!JToken.DeepEquals(item[field], local[field]))
                            {
                                item[field] = local[field]?.DeepClone();
                                changed = true;
                            }
                }
                if (changed) result["ProductData"] = data;
                return changed;
            }

            private static bool InjectEntitlements(JObject result, List<PendingProduct> products)
            {
                var spawned = products.Select(p => p.ProductID).Where(x => x > 0).ToHashSet();
                JArray entitled = result["CrossEntitledProductIDs"] as JArray ?? new JArray();
                var existing = entitled.Select(NumericId).Where(x => x > 0).ToHashSet();
                bool changed = false;
                foreach (int id in spawned) if (existing.Add(id)) { entitled.Add(id); changed = true; }
                result["CrossEntitledProductIDs"] = entitled;
                if (result["LockedProductIDs"] is JArray locked)
                {
                    var filtered = new JArray(locked.Where(x => !spawned.Contains(NumericId(x))));
                    if (filtered.Count != locked.Count) { result["LockedProductIDs"] = filtered; changed = true; }
                }
                return changed;
            }

            private static int NumericId(JToken token)
            {
                if (token == null) return 0;
                if (token.Type == JTokenType.Integer) return token.Value<int>();
                if (int.TryParse(token.ToString(), out int id)) return id;
                if (token is JObject obj)
                    foreach (string key in new[] { "ProductID", "ProductId", "ID", "Id" })
                        if (obj[key] != null && (id = NumericId(obj[key])) > 0) return id;
                return 0;
            }

            private static HashSet<string> CollectInstanceIds(JToken root)
            {
                var result = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                if (root == null) return result;
                void Visit(JToken token)
                {
                    if (token is JProperty property && property.Name.Equals("InstanceID", StringComparison.OrdinalIgnoreCase))
                        result.Add(NormalizeInstanceId(property.Value.ToString()));
                    else if (token.Type == JTokenType.String && token.ToString().Length >= 16)
                        result.Add(NormalizeInstanceId(token.ToString()));
                    if (token is JContainer container)
                        foreach (JToken child in container.Children()) Visit(child);
                }
                Visit(root);
                return result;
            }

            private static string NormalizeInstanceId(string value)
            {
                string normalized = (value ?? "").Trim().Replace("-", "").ToLowerInvariant();
                if (normalized.Length == 32 && normalized.All(Uri.IsHexDigit)) return normalized;
                if (BigInteger.TryParse(normalized, out BigInteger number) && number >= 0)
                    return number.ToString("x32");
                return normalized;
            }

            private static JToken TryParse(byte[] body)
            {
                try { return body == null || body.Length == 0 ? null : JToken.Parse(Encoding.UTF8.GetString(body)); }
                catch { return null; }
            }

            private static Envelope ParseEnvelope(byte[] raw)
            {
                string text = Encoding.UTF8.GetString(raw ?? Array.Empty<byte>());
                int marker = text.IndexOf("\r\n\r\n", StringComparison.Ordinal);
                int separatorLength = 4;
                if (marker < 0) { marker = text.IndexOf("\n\n", StringComparison.Ordinal); separatorLength = 2; }
                string head = marker >= 0 ? text.Substring(0, marker).Replace("\r\n", "\n") : "";
                string body = marker >= 0 ? text.Substring(marker + separatorLength).Trim() : text.Trim();
                var headers = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
                var lines = head.Length == 0 ? new List<string>() : head.Split('\n').ToList();
                foreach (string line in lines)
                {
                    int colon = line.IndexOf(':');
                    if (colon > 0) headers[line.Substring(0, colon).Trim()] = line.Substring(colon + 1).Trim();
                }
                string requestId = headers.TryGetValue("PsyResponseID", out string id) ? id :
                    headers.TryGetValue("PsyRequestID", out id) ? id : "";
                if (requestId.Length == 0)
                {
                    try { requestId = JObject.Parse(body).Value<string>("PsyResponseID") ?? ""; } catch { }
                }
                return new Envelope
                {
                    HeaderLines = lines,
                    Service = headers.TryGetValue("PsyService", out string service) ? service : "",
                    RequestId = requestId,
                    PsyTime = headers.TryGetValue("PsyTime", out string time) ? time : "",
                    RawBody = Encoding.UTF8.GetBytes(body)
                };
            }

            private static void SetHeader(List<string> headers, string name, string value)
            {
                int index = headers.FindIndex(x => x.StartsWith(name + ":", StringComparison.OrdinalIgnoreCase));
                if (index >= 0) headers[index] = name + ": " + value;
                else headers.Add(name + ": " + value);
            }

            private sealed record RequestInfo(string Service, JToken Body);
            private sealed class Envelope
            {
                internal List<string> HeaderLines = new List<string>();
                internal string Service = "";
                internal string RequestId = "";
                internal string PsyTime = "";
                internal byte[] RawBody = Array.Empty<byte>();
            }
        }

        private sealed class PendingProduct
        {
            public int ProductID { get; set; }
            public string InstanceID { get; set; } = "";
            public List<Dictionary<string, object>> Attributes { get; set; } = new List<Dictionary<string, object>>();
            public int SeriesID { get; set; }
            public long AddedTimestamp { get; set; }
            public long UpdatedTimestamp { get; set; }
        }
    }

    internal static class HttpHeaderExtensions
    {
        internal static IEnumerable<string> GetValuesOrEmpty(this System.Net.Http.Headers.HttpHeaders headers, string name) =>
            headers.TryGetValues(name, out IEnumerable<string> values) ? values : Array.Empty<string>();
    }
}
