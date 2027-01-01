using Newtonsoft.Json;
using Newtonsoft.Json.Linq;
using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net.WebSockets;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace Rocket_Swap;

internal sealed partial class ProductDeliveryRelay
{
    private readonly object liveGate = new();
    private readonly SemaphoreSlim spawnGate = new(1, 1);
    private readonly ConcurrentDictionary<string, byte> livePendingInstances = new(StringComparer.OrdinalIgnoreCase);
    private LiveSession liveSession;
    private int liveServiceId = 900000000;
    // Separate defaults read from the installed ProjectX package. These are
    // transport/request limits, not a guaranteed item loading duration.
    internal TimeSpan LiveSendTimeout = TimeSpan.FromSeconds(10);
    internal TimeSpan LiveReplyTimeout = TimeSpan.FromSeconds(20);
    internal TimeSpan LiveRetryDelay = TimeSpan.FromSeconds(1);
    private void LogDelivery(string message) { /* Delivery failures return through the operation result. */ }

    private async Task<LiveSession> WaitForLiveSessionAsync()
    {
        var deadline = DateTime.UtcNow.AddSeconds(20);
        do {
            lock (liveGate) {
                if (liveSession != null && liveSession.Client.State == WebSocketState.Open &&
                    !liveSession.Disconnected.IsCancellationRequested) return liveSession;
            }
            await Task.Delay(250, cancellation.Token).ConfigureAwait(false);
        } while (DateTime.UtcNow < deadline);
        throw new IOException("Rocket League has not connected to live inventory. Keep RocketSwap open and relaunch Rocket League through RocketSwap, then wait for the lobby to connect before retrying.");
    }

    private async Task DeliverBatchAsync(JObject[] batch)
    {
        LocalProductRegistry.RecordSession(registryPath, batch);
        Exception last = null;
        var reply = new TaskCompletionSource<JObject>(TaskCreationOptions.RunContinuationsAsynchronously);
        var registrations = new List<(LiveSession Session, string Id)>();
        var elapsed = System.Diagnostics.Stopwatch.StartNew();
        try {
        for (int attempt = 0; attempt < 3; attempt++) {
            LiveSession session = null;
            string id = "RSLocal_" + Interlocked.Increment(ref liveServiceId).ToString(System.Globalization.CultureInfo.InvariantCulture);
            try {
                session = await WaitForLiveSessionAsync().ConfigureAwait(false);
                var pending = batch.Where(p => !session.Delivered.Contains(p.Value<string>("InstanceID"))).ToArray();
                if (pending.Length == 0) return;
                using var linked = CancellationTokenSource.CreateLinkedTokenSource(cancellation.Token, session.Disconnected.Token);
                session.Issued[id] = 0;
                session.Replies[id] = reply;
                registrations.Add((session, id));
                if (!reply.Task.IsCompleted) {
                    using var send = CancellationTokenSource.CreateLinkedTokenSource(linked.Token);
                    send.CancelAfter(LiveSendTimeout);
                    LogDelivery($"send id={id} attempt={attempt + 1} products={string.Join(',', pending.Select(p => p.Value<int>("ProductID")))}");
                    await SendToGameAsync(session, BuildRewardMessage(new JArray(pending.Select(p => p.DeepClone())), id,
                        DateTimeOffset.UtcNow.ToUnixTimeSeconds()), WebSocketMessageType.Text, send.Token).ConfigureAwait(false);
                }
                JObject response = await reply.Task.WaitAsync(LiveReplyTimeout, linked.Token).ConfigureAwait(false);
                if (response["Error"] is JToken error && error.Type != JTokenType.Null)
                    throw new InvalidDataException("The game rejected live item delivery: " + error.ToString(Formatting.None));
                // Commit pending delivery only after a successful game ACK.
                // A timeout/rejection must leave offline rewards eligible for
                // delivery on the next launch, using the same instance IDs.
                var acknowledged = pending.Select(p => p.Value<string>("InstanceID"))
                    .ToHashSet(StringComparer.OrdinalIgnoreCase);
                if (pending.Any(p => p.Value<bool?>("DeliveryPending") == true)) LocalProductRegistry.Update(registryPath, products => {
                    foreach (JObject product in products.OfType<JObject>())
                        if (acknowledged.Contains(product.Value<string>("InstanceID")) &&
                            product.Value<bool?>("DeliveryPending") == true)
                            product["DeliveryPending"] = false;
                });
                foreach (JObject product in pending) session.Delivered.Add(product.Value<string>("InstanceID"));
                LogDelivery($"confirmed id={id} elapsedMs={elapsed.ElapsedMilliseconds}");
                return;
            } catch (InvalidDataException) { throw; }
            catch (Exception ex) when (!cancellation.IsCancellationRequested &&
                (ex is OperationCanceledException || ex is TimeoutException || ex is WebSocketException || ex is IOException)) {
                last = ex;
                LogDelivery($"waiting id={id} reason={ex.GetType().Name} elapsedMs={elapsed.ElapsedMilliseconds}");
                if (attempt < 2) await Task.WhenAny(reply.Task, Task.Delay(LiveRetryDelay, cancellation.Token)).ConfigureAwait(false);
            }
        }
        throw new IOException("Live delivery could not be confirmed after three attempts. Check your inventory, then retry at the main menu; the same item IDs will be reused.", last);
        } finally {
            foreach (var registration in registrations) registration.Session.Replies.TryRemove(registration.Id, out _);
        }
    }

    private async Task RestoreRegisteredItemsAsync(LiveSession session, TimeSpan? delay = null, bool inventoryReplaced = false)
    {
        int request = session.RestoreRequest;
        try {
            using var linked = CancellationTokenSource.CreateLinkedTokenSource(cancellation.Token, session.Disconnected.Token);
            await Task.Delay(delay ?? TimeSpan.FromMilliseconds(1500), linked.Token).ConfigureAwait(false);
            await spawnGate.WaitAsync(linked.Token).ConfigureAwait(false);
            try {
                lock (liveGate) {
                    if (!ReferenceEquals(liveSession, session) || session.RestoreRequest != request) return;
                    // The official list no longer contains what was sent before.
                    // Stable instance IDs keep a repeated item from duplicating.
                    if (inventoryReplaced) session.Delivered.Clear();
                }
                var rawRegistry = LocalProductRegistry.Read(registryPath);
                if (rawRegistry.OfType<JObject>().Any(p =>
                        IsFakeDropProduct(p.Value<int?>("ProductID") ?? 0) &&
                        !HasLocalDropInstancePrefix(p.Value<string>("InstanceID") ?? "")))
                {
                    rawRegistry = LocalProductRegistry.Update(registryPath, items => MigrateLegacyDropIds(items));
                }
                var products = rawRegistry.OfType<JObject>()
                    .Where(p => ShouldIncludeLocalProduct(p) && p.Value<int>("ProductID") > 0 &&
                        Guid.TryParseExact(p.Value<string>("InstanceID"), "N", out _))
                    .GroupBy(p => p.Value<string>("InstanceID"), StringComparer.OrdinalIgnoreCase)
                    .Select(group => {
                        var copy = (JObject)group.First().DeepClone();
                        copy.Remove("FakeShopPurchase");
                        return copy;
                    }).ToArray();
                foreach (JObject product in products) {
                    int pid = product.Value<int?>("ProductID") ?? 0;
                    if (IsFakeDropProduct(pid)) product["SeriesID"] = 0;
                }
                // As with an explicit spawn, an inventory refresh must not
                // pre-insert rewards before the game's NEW ITEM event.
                foreach (JObject product in products) livePendingInstances[product.Value<string>("InstanceID")] = 0;
                try {
                    foreach (var batch in products.Chunk(64)) {
                        linked.Token.ThrowIfCancellationRequested();
                        await DeliverBatchAsync(batch).ConfigureAwait(false);
                    }
                } finally {
                    foreach (JObject product in products) livePendingInstances.TryRemove(product.Value<string>("InstanceID"), out _);
                }
                if (products.Length > 0) log?.Invoke($"Items: restored {products.Length} registered local items {(session.ItemsRestored ? "again after Rocket League reloaded its inventory" : "for this RocketSwap launch")}.", false);
                session.ItemsRestored = true;
            } finally { spawnGate.Release(); }
        } catch (OperationCanceledException) { }
        catch (Exception error) { log?.Invoke("Items: saved inventory restore failed: " + error.Message, true); }
    }

    private sealed class LiveSession
    {
        internal readonly WebSocket Client;
        internal readonly SemaphoreSlim Sends = new(1, 1);
        internal readonly CancellationTokenSource Disconnected = new();
        internal readonly ConcurrentDictionary<string, TaskCompletionSource<JObject>> Replies = new();
        internal readonly ConcurrentDictionary<string, byte> Issued = new();
        internal readonly HashSet<string> Delivered = new(StringComparer.OrdinalIgnoreCase);
        internal int RestoreRequest;
        internal bool OfficialInventoryApplied, ItemsRestored;
        internal LiveSession(WebSocket client) => Client = client;
    }

    private static async Task SendToGameAsync(LiveSession session, byte[] payload, WebSocketMessageType type, CancellationToken token)
    {
        await session.Sends.WaitAsync(token).ConfigureAwait(false);
        try { await session.Client.SendAsync(new ArraySegment<byte>(payload), type, true, token).ConfigureAwait(false); }
        finally { session.Sends.Release(); }
    }

    // These headers are from ProjectX.PsyNetServiceProvider_X.ExecuteServiceMessage
    // and ExecuteRequest in the installed game. Service version is a separate
    // header, unlike the client-to-server RPC service strings.
    internal static byte[] BuildRewardMessage(JArray products, string serviceId, long now)
    {
        byte[] body = Encoding.UTF8.GetBytes(new JObject {
            ["ProductData"] = products, ["RewardDrops"] = new JArray(),
            ["ChallengeRewards"] = new JArray(), ["CurrencyDrops"] = new JArray(),
            ["Source"] = "RocketSwap", ["MatchGUID"] = ""
        }.ToString(Formatting.None));
        string time = now.ToString(System.Globalization.CultureInfo.InvariantCulture);
        string headers = "PsyService: Reward/RewardResult\r\nPsyServiceVersion: 2\r\n" +
            // ProcessServiceCall uses PsyRequestID to choose ExecuteRequest
            // instead of ExecuteNotification. The latter never sends an ACK.
            "PsyServiceID: " + serviceId + "\r\nPsyRequestID: " + serviceId + "\r\nPsyTime: " + time +
            "\r\nPsySig: " + Sign(time, body) + "\r\n\r\n";
        return Encoding.UTF8.GetBytes(headers + Encoding.UTF8.GetString(body));
    }

    private bool ConsumeLiveReply(WebSocket client, byte[] raw, LiveSession connection = null)
    {
        LiveSession session = connection;
        if (session == null) { lock (liveGate) session = liveSession; }
        if (session == null || !ReferenceEquals(session.Client, client)) return false;
        string text = Encoding.UTF8.GetString(raw);
        int marker = text.IndexOf("\r\n\r\n", StringComparison.Ordinal), separator = 4;
        if (marker < 0) { marker = text.IndexOf("\n\n", StringComparison.Ordinal); separator = 2; }
        string head = marker < 0 ? text : text[..marker];
        string id = "", responseId = "", errorType = "", errorMessage = "";
        foreach (string line in head.Replace("\r\n", "\n").Split('\n')) {
            int colon = line.IndexOf(':');
            if (colon <= 0) continue;
            string key = line[..colon].Trim(), value = line[(colon + 1)..].Trim();
            if (key.Equals("PsyServiceID", StringComparison.OrdinalIgnoreCase)) id = value;
            if (key.Equals("PsyResponseID", StringComparison.OrdinalIgnoreCase)) responseId = value;
            if (key.Equals("PsyErrorType", StringComparison.OrdinalIgnoreCase)) errorType = value;
            if (key.Equals("PsyErrorMessage", StringComparison.OrdinalIgnoreCase)) errorMessage = value;
        }
        // Transport correlation is authoritative when both headers exist.
        if (responseId.Length > 0) id = responseId;
        if (!session.Issued.ContainsKey(id)) return false;
        if (!session.Replies.TryGetValue(id, out var reply)) return true;
        try {
            string body = marker < 0 ? "" : text[(marker + separator)..].Trim();
            JObject result = body.Length == 0 ? new JObject() : JObject.Parse(body);
            if (errorType.Length > 0) result["Error"] = new JObject { ["Type"] = errorType, ["Message"] = errorMessage };
            reply.TrySetResult(result);
            LogDelivery($"reply id={id} errorType={errorType}");
        }
        catch { reply.TrySetException(new IOException("The game sent an unreadable live item reply.")); }
        return true; // Never forward a reply to a local-only request to PsyNet.
    }

    internal static byte[] BuildCosmeticCreditsMessage(int amount,string id,long now)
    {
        if(amount < -1 || amount > 2000000000)throw new ArgumentOutOfRangeException(nameof(amount));
        byte[] body=Encoding.UTF8.GetBytes(new JObject { ["CurrencyID"]=1381188434,["Amount"]=amount }.ToString(Formatting.None));
        string time=now.ToString(System.Globalization.CultureInfo.InvariantCulture);
        string headers="PsyService: Currency/Added\r\nPsyServiceVersion: 1\r\nPsyServiceID: "+id+
            "\r\nPsyRequestID: "+id+"\r\nPsyTime: "+time+"\r\nPsySig: "+Sign(time,body)+"\r\n\r\n";
        return Encoding.UTF8.GetBytes(headers).Concat(body).ToArray();
    }
    internal Func<bool> CosmeticCreditsHookReady = () => {
        try {
            string path=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"RocketSwapRS","Appearance","session.json");
            return JObject.Parse(File.ReadAllText(path)).Value<bool?>("liveCredits")==true;
        } catch {return false;}
    };
    internal async Task<JObject> SetCosmeticCreditsAsync(int amount)
    {
        if(amount < -1 || amount > 2000000000)throw new ArgumentOutOfRangeException(nameof(amount));
        if(!CosmeticCreditsHookReady())throw new IOException("Launch Rocket League once through this updated build to enable live cosmetic credits.");
        await spawnGate.WaitAsync(cancellation.Token).ConfigureAwait(false);
        try {
            var session=await WaitForLiveSessionAsync().ConfigureAwait(false);
            string id="RSLocal_"+Interlocked.Increment(ref liveServiceId);
            var reply=new TaskCompletionSource<JObject>(TaskCreationOptions.RunContinuationsAsynchronously);
            session.Issued[id]=0;session.Replies[id]=reply;
            try {
                using var linked=CancellationTokenSource.CreateLinkedTokenSource(cancellation.Token,session.Disconnected.Token);
                await SendToGameAsync(session,BuildCosmeticCreditsMessage(amount,id,DateTimeOffset.UtcNow.ToUnixTimeSeconds()),WebSocketMessageType.Text,linked.Token).ConfigureAwait(false);
                var response=await reply.Task.WaitAsync(LiveReplyTimeout,linked.Token).ConfigureAwait(false);
                if(response["Error"] is JToken error && error.Type!=JTokenType.Null)throw new IOException("The game rejected the cosmetic display update.");
                return new JObject {["success"]=true};
            } finally {session.Replies.TryRemove(id,out _);}
        } finally {spawnGate.Release();}
    }

    internal async Task<JObject> SpawnLiveAsync(JArray variants)
    {
        if (variants.Count == 0 || variants.Count > 200000) throw new ArgumentException("Invalid live item count.");
        var requested = new List<(int Product, int Paint, string Title)>();
        var seen = new HashSet<(int Product, int Paint, string Title)>();
        foreach (JToken value in variants) {
            if (value is not JObject item || item["productId"]?.Type != JTokenType.Integer || item["paintId"]?.Type != JTokenType.Integer)
                throw new ArgumentException("Invalid live item request.");
            int product = item.Value<int>("productId"), paint = item.Value<int>("paintId");
            if (product <= 0 || paint < 0 || paint > 18) throw new ArgumentException("Invalid product or paint.");
            string title = item.Value<string>("titleId") ?? "";
            if (product == 3036 ? (paint != 0 || title.Length == 0 || title.Length > 256 ||
                title.Any(char.IsControl)) : title.Length != 0)
                throw new ArgumentException("Select a valid catalogue title; titles cannot use paint variants.");
            var variant = (product, paint, title);
            bool stackableDrop = IsFakeDropProduct(product) && paint == 0 && title.Length == 0;
            if (stackableDrop || seen.Add(variant)) requested.Add(variant);
        }
        await spawnGate.WaitAsync(cancellation.Token).ConfigureAwait(false);
        try {
            LiveSession session = await WaitForLiveSessionAsync().ConfigureAwait(false);
            JArray registry = LocalProductRegistry.Read(registryPath);
            var byVariant = new Dictionary<(int, int, string), JObject>();
            foreach (JObject product in registry.OfType<JObject>()) {
                int paint = (product["Attributes"] as JArray)?.OfType<JObject>()
                    .FirstOrDefault(a => a.Value<string>("Key") == "Painted")?.Value<int>("Value") ?? 0;
                if (Guid.TryParseExact(product.Value<string>("InstanceID"), "N", out _))
                    byVariant.TryAdd((product.Value<int>("ProductID"), paint,
                        (product["Attributes"] as JArray)?.OfType<JObject>()
                            .FirstOrDefault(a => a.Value<string>("Key") == "TitleId")?.Value<string>("Value") ?? ""), product);
            }
            var deliver = new List<JObject>();
            int added = 0, skipped = 0;
            long now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
            foreach (var variant in requested) {
                bool stackableDrop = IsFakeDropProduct(variant.Product) && variant.Paint == 0 && variant.Title.Length == 0;
                JObject product = null;
                if (stackableDrop || !byVariant.TryGetValue(variant, out product)) {
                    product = new JObject {
                        ["ProductID"] = variant.Product, ["InstanceID"] = stackableDrop ? CreateLocalDropInstanceId() : Guid.NewGuid().ToString("N"),
                        ["SeriesID"] = stackableDrop ? 0 : 1, ["AddedTimestamp"] = now, ["UpdatedTimestamp"] = now,
                        ["Attributes"] = variant.Title.Length > 0
                            ? new JArray(new JObject { ["Key"] = "TitleId", ["Value"] = variant.Title })
                            : variant.Paint == 0 ? new JArray() : new JArray(new JObject { ["Key"] = "Painted", ["Value"] = variant.Paint })
                    };
                    registry.Add(product);
                    if (!stackableDrop) byVariant.Add(variant, product);
                    added++;
                } else skipped++;
                if (!session.Delivered.Contains(product.Value<string>("InstanceID"))) deliver.Add(product);
            }
            // Keep a concurrent inventory refresh from inserting this new item
            // before RewardResult reaches the game. Otherwise the reward is
            // treated as an existing item and its NEW ITEM reveal is skipped.
            foreach (JObject product in deliver) livePendingInstances[product.Value<string>("InstanceID")] = 0;
            try {
            // Persist stable IDs before transmission. A timeout can be retried
            // with the same IDs, without creating duplicate inventory instances.
            if (added > 0) {
                LocalProductRegistry.Update(registryPath, current => {
                    var ids = current.OfType<JObject>().Select(p => p.Value<string>("InstanceID")).ToHashSet(StringComparer.OrdinalIgnoreCase);
                    foreach (JObject product in registry.OfType<JObject>())
                        if (ids.Add(product.Value<string>("InstanceID"))) current.Add(product.DeepClone());
                });
            }
            foreach (JObject[] batch in deliver.Chunk(64))
                await DeliverBatchAsync(batch).ConfigureAwait(false);
            return new JObject { ["success"] = true, ["added"] = added, ["skipped"] = skipped, ["delivered"] = deliver.Count };
            } finally {
                foreach (JObject product in deliver) livePendingInstances.TryRemove(product.Value<string>("InstanceID"), out _);
            }
        } finally { spawnGate.Release(); }
    }
}
