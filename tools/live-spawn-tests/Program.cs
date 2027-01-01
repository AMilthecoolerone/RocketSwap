using System.Net.WebSockets;
using System.Reflection;
using System.Text;
using Newtonsoft.Json.Linq;
using Rocket_Swap;

static void Check(bool condition, string message) { if (!condition) throw new Exception(message); }
if (args.Length == 2 && args[0] == "--registry-writer") {
    for (int i = 0; i < 32; i++) LocalProductRegistry.Update(args[1], entries =>
        entries.Add(new JObject { ["ProductID"] = i + 100, ["InstanceID"] = Guid.NewGuid().ToString("N") }));
    return;
}
await LiveCreditTests.Run();
LocalShopSafetyTests.Run();
LocalDropSafetyTests.Run();
string folder = Path.Combine(Path.GetTempPath(), "rs-live-test-" + Guid.NewGuid().ToString("N"));
Directory.CreateDirectory(folder);
string registry = Path.Combine(folder, "registry.json");
using var relay = new ProductDeliveryRelay(Path.Combine(folder, "pending.json"), registry, (_, _) => {});
var sessionType = typeof(ProductDeliveryRelay).GetNestedType("LiveSession", BindingFlags.NonPublic)!;
var socket = new GameSocket();
var session = Activator.CreateInstance(sessionType, BindingFlags.Instance | BindingFlags.NonPublic, null, new object[] {socket}, null);
typeof(ProductDeliveryRelay).GetField("liveSession", BindingFlags.NonPublic | BindingFlags.Instance)!.SetValue(relay, session);
var consume = typeof(ProductDeliveryRelay).GetMethod("ConsumeLiveReply", BindingFlags.NonPublic | BindingFlags.Instance)!;
socket.OnSend = raw => {
    string text = Encoding.UTF8.GetString(raw);
    Check(text.Contains("PsyService: Reward/RewardResult\r\nPsyServiceVersion: 2\r\n"), "Wrong service/version headers");
    string id = text.Split("\r\n").Single(s => s.StartsWith("PsyServiceID:")).Split(':')[1].Trim();
    Check(text.Split("\r\n").Contains("PsyRequestID: " + id), "Missing transport request ID: game would execute a notification without replying");
    var body = JObject.Parse(text.Split("\r\n\r\n")[1]);
    Check(body["ProductData"] is JArray && body["RewardDrops"] is JArray, "Missing delivery fields");
    var reply = Encoding.UTF8.GetBytes("PsyResponseID: " + id + "\r\n" + (socket.Reject ? "PsyErrorType: TestRejected\r\nPsyErrorMessage: rejected\r\n" : "") + "\r\n");
    Check((bool)consume.Invoke(relay, new object[] {socket, reply, null})!, "Local reply was not consumed");
};
var variants = new JArray(new JObject { ["productId"] = 4284, ["paintId"] = 14 });
var first = await relay.SpawnLiveAsync(variants);
Check(first.Value<int>("added") == 1 && first.Value<int>("delivered") == 1, "Single delivery failed");
var saved = JArray.Parse(File.ReadAllText(registry));
Check(saved.Count == 1 && Guid.TryParseExact(saved[0].Value<string>("InstanceID"), "N", out _), "Invalid persisted instance");
var sessionLedger = LocalProductRegistry.Read(Path.Combine(folder, "local-product-session.json"));
Check(sessionLedger.OfType<JObject>().Any(item => item.Value<string>("InstanceID") == saved[0].Value<string>("InstanceID")),
    "Live delivery was not recorded for normal-play cleanup.");
Check(saved[0]["Attributes"][0].Value<int>("Value") == 14, "Experimental PaintID changed");
var repeated = await relay.SpawnLiveAsync(variants);
Check(repeated.Value<int>("added") == 0 && repeated.Value<int>("delivered") == 0 && socket.Messages == 1, "Duplicate variant resent");
var title = await relay.SpawnLiveAsync(new JArray(new JObject { ["productId"] = 3036, ["paintId"] = 0, ["titleId"] = "BackupPlan" }));
Check(title.Value<int>("added") == 1 && title.Value<int>("delivered") == 1, "Live title delivery failed");
saved = JArray.Parse(File.ReadAllText(registry));
Check(saved.Count == 2 && saved[1]["Attributes"][0].Value<string>("Key") == "TitleId" &&
    saved[1]["Attributes"][0].Value<string>("Value") == "BackupPlan", "Live TitleId changed");
// During a live title reward, a parallel inventory query must not pre-insert
// the same instance and cause the normal NEW ITEM event to become a duplicate.
var activeInjector = typeof(ProductDeliveryRelay).GetField("injector", BindingFlags.NonPublic | BindingFlags.Instance)!.GetValue(relay)!;
var activeMutation = activeInjector.GetType().GetMethod("TryMutate", BindingFlags.NonPublic | BindingFlags.Instance)!;
var previousOnSend = socket.OnSend;
string newTitleInstance = "";
socket.OnSend = raw => {
    var payload = JObject.Parse(Encoding.UTF8.GetString(raw).Split("\r\n\r\n")[1]);
    newTitleInstance = payload["ProductData"]![0]!.Value<string>("InstanceID")!;
    object[] inventoryRefresh = { "Products/GetPlayerProducts v2", "reveal-race", "12345",
        Encoding.UTF8.GetBytes("{\"Result\":{\"ProductData\":[]}}"), null!, null! };
    activeMutation.Invoke(activeInjector, inventoryRefresh);
    var visibleProducts = JObject.Parse(Encoding.UTF8.GetString((byte[])inventoryRefresh[4]))["Result"]!["ProductData"]!;
    Check(!visibleProducts.Values<JObject>().Any(product => product.Value<string>("InstanceID") == newTitleInstance),
        "Inventory refresh pre-inserted a live title before its reward/reveal");
    previousOnSend(raw);
};
await relay.SpawnLiveAsync(new JArray(new JObject { ["productId"] = 3036, ["paintId"] = 0, ["titleId"] = "CRL_Analyst" }));
socket.OnSend = previousOnSend;
object[] afterReveal = { "Products/GetPlayerProducts v2", "after-reveal", "12345",
    Encoding.UTF8.GetBytes("{\"Result\":{\"ProductData\":[]}}"), null!, null! };
activeMutation.Invoke(activeInjector, afterReveal);
Check(JObject.Parse(Encoding.UTF8.GetString((byte[])afterReveal[4]))["Result"]!["ProductData"]!
    .Values<JObject>().Any(product => product.Value<string>("InstanceID") == newTitleInstance),
    "Acknowledged live title stayed hidden from inventory refresh");
Console.WriteLine("PASS: live title reveal avoids concurrent inventory pre-insertion and resumes restoration after acknowledgement.");
await relay.SpawnLiveAsync(new JArray(new JObject { ["productId"] = 23, ["paintId"] = 3 }));
saved = JArray.Parse(File.ReadAllText(registry));
var injectorType = typeof(ProductDeliveryRelay).GetNestedType("ProductInjector", BindingFlags.NonPublic)!;
var injector = Activator.CreateInstance(injectorType, BindingFlags.Instance | BindingFlags.NonPublic,
    null, new object[] { "", registry }, null)!;
var observeRequest = injectorType.GetMethod("ObserveRequest", BindingFlags.Instance | BindingFlags.NonPublic)!;
var mutateReply = injectorType.GetMethod("TryMutate", BindingFlags.Instance | BindingFlags.NonPublic)!;
foreach (var variant in new[] { (Product: 23, Paint: 3), (Product: 4284, Paint: 14) }) {
    string instance = saved.OfType<JObject>().Single(item => item.Value<int>("ProductID") == variant.Product)
        .Value<string>("InstanceID")!;
    // A loadout response already contains the requested body, but lacks paint.
    // Octane's ID is unchanged, so restoring the attribute is essential.
    string formatted = Guid.ParseExact(instance, "N").ToString("D").ToUpperInvariant();
    var unrelated = new JObject { ["InstanceID"] = "00000000000000000000000000000011", ["ProductID"] = 23,
        ["Attributes"] = new JArray(), ["ServerMetadata"] = "keep" };
    var response = new JObject { ["Result"] = new JObject { ["ProductData"] = new JArray(
        new JObject { ["InstanceID"] = formatted, ["ProductID"] = variant.Product,
            ["Attributes"] = new JArray(), ["ServerMetadata"] = "keep" }, unrelated) } };
    for (int refresh = 0; refresh < 3; ++refresh) {
        observeRequest.Invoke(injector, new object[] { "Products/GetLoadoutProducts v2", "paint-refresh",
            Encoding.UTF8.GetBytes(new JObject { ["InstanceID"] = instance }.ToString()) });
        object[] refreshArgs = { "Products/GetLoadoutProducts v2", "paint-refresh", "12345",
            Encoding.UTF8.GetBytes(response.ToString()), null!, null! };
        bool changed = (bool)mutateReply.Invoke(injector, refreshArgs)!;
        Check(changed == (refresh == 0), "Paint restoration is not stable on repeated refreshes");
        response = JObject.Parse(Encoding.UTF8.GetString((byte[])refreshArgs[4]));
        var data = (JArray)response["Result"]!["ProductData"]!;
        Check(data.Count == 2 && data[0]["Attributes"]![0]!.Value<int>("Value") == variant.Paint,
            "Loadout refresh lost Black Octane or Gold Fennec paint, or duplicated the instance");
        Check(data[0].Value<string>("ServerMetadata") == "keep" && JToken.DeepEquals(data[1], unrelated),
            "Paint refresh changed server metadata or an unrelated owned item");
    }
}
Console.WriteLine("PASS: Black Octane and Gold Fennec attributes survive repeated loadout responses; ID normalization and unrelated inventory preserved.");
// PRI_TA refreshes a separate title list when entering a match. The server's
// real list omits locally spawned TitleId attributes, so it used to clear them.
bool Reply(string service, string id, JObject request, JObject response, out JObject changedResponse) {
    observeRequest.Invoke(injector, new object[] { service, id, Encoding.UTF8.GetBytes(request.ToString()) });
    object[] values = { service, id, "12345", Encoding.UTF8.GetBytes(response.ToString()), null!, null! };
    bool changed = (bool)mutateReply.Invoke(injector, values)!;
    changedResponse = JObject.Parse(Encoding.UTF8.GetString((byte[])values[4]));
    return changed;
}
var titlesReply = JObject.Parse("{\"Result\":{\"Titles\":[\"Veteran\"],\"ServerMetadata\":\"keep\"}}");
var ownQuery = JObject.Parse("{\"PlayerID\":{\"Platform\":\"Epic\",\"EpicAccountId\":\"00112233445566778899aabbccddeeff\",\"Uid\":0,\"SplitscreenID\":0}}");
Check(!Reply("Players/GetPlayerTitles v1", "before-login", ownQuery, titlesReply, out var untouchedTitles) &&
    JToken.DeepEquals(untouchedTitles, titlesReply), "Unauthenticated title response changed");
var login = JObject.Parse("{\"PlayerID\":\"00112233445566778899aabbccddeeff\",\"Platform\":\"Epic\"}");
Check(!Reply("Auth/AuthPlayer v2", "login", login, JObject.Parse("{\"Result\":{\"PsyToken\":\"fixture\"}}"), out _),
    "Local login response was modified");
Check(Reply("Players/GetPlayerTitles v1", "own-title", ownQuery, titlesReply, out var restoredTitles), "Match title refresh dropped the spawned title");
Check(((JArray)restoredTitles["Result"]!["Titles"]!).Values<string>().SequenceEqual(new[] { "Veteran", "BackupPlan", "CRL_Analyst" }) &&
    restoredTitles["Result"]!.Value<string>("ServerMetadata") == "keep", "Title refresh changed real titles or response metadata");
Check(!Reply("Players/GetPlayerTitles v1", "repeat-title", ownQuery, restoredTitles, out _), "Repeated match title refresh duplicated titles");
var remoteQuery = JObject.Parse("{\"PlayerID\":{\"Platform\":\"Epic\",\"EpicAccountId\":\"ffffffffffffffffffffffffffffffff\"}}");
Check(!Reply("Players/GetPlayerTitles v1", "opponent-title", remoteQuery, titlesReply, out untouchedTitles) &&
    JToken.DeepEquals(untouchedTitles, titlesReply), "An opponent's titles changed");
var errorReply = JObject.Parse("{\"Result\":{\"Titles\":[]},\"Error\":{\"Code\":\"Denied\"}}");
Check(!Reply("Players/GetPlayerTitles v1", "failed-title", ownQuery, errorReply, out untouchedTitles) &&
    JToken.DeepEquals(untouchedTitles, errorReply), "A failed title response was rewritten");
var newLogin = JObject.Parse("{\"PlayerID\":\"76561198000000000\",\"Platform\":\"Steam\"}");
Reply("Auth/AuthPlayer v2", "switch-login", newLogin, JObject.Parse("{\"Result\":{}}"), out _);
Check(!Reply("Players/GetPlayerTitles v1", "old-account", ownQuery, titlesReply, out _), "Account switching retained another player's local title scope");
var steamQuery = JObject.Parse("{\"PlayerID\":\"Steam|76561198000000000|0\"}");
Check(Reply("Players/GetPlayerTitles v1", "steam-title", steamQuery, titlesReply, out _), "Steam title scope did not match local authentication");
string titleInstance = saved.OfType<JObject>().First(product => product.Value<int>("ProductID") == 3036).Value<string>("InstanceID")!;
var strippedTitle = JObject.Parse("{\"Result\":{\"ProductData\":[]}}");
((JArray)strippedTitle["Result"]!["ProductData"]!).Add(new JObject { ["ProductID"] = 3036,
    ["InstanceID"] = titleInstance, ["Attributes"] = new JArray() });
Check(Reply("Products/GetLoadoutProducts v2", "title-attribute", new JObject { ["InstanceID"] = titleInstance }, strippedTitle,
    out var titleLoadout) && titleLoadout["Result"]!["ProductData"]![0]!["Attributes"]![0]!.Value<string>("Value") == "BackupPlan",
    "The spawned title attribute was lost during loadout refresh");
observeRequest.Invoke(injector, new object[] { "Players/GetPlayerTitles v1", "title-response-correlation",
    Encoding.UTF8.GetBytes(steamQuery.ToString()) });
var envelopeMutation = injectorType.GetMethod("TryMutateEnvelope", BindingFlags.Instance | BindingFlags.NonPublic)!;
object[] envelopeValues = { Encoding.UTF8.GetBytes("PsyResponseID: title-response-correlation\r\nPsyRequestID: unrelated-envelope-id\r\nPsyTime: 12345\r\n\r\n" + titlesReply.ToString()), null! };
Check((bool)envelopeMutation.Invoke(injector, envelopeValues)! &&
    Encoding.UTF8.GetString((byte[])envelopeValues[1]).Contains("BackupPlan"),
    "Title response used the wrong correlation when both request and response headers existed");
Console.WriteLine("PASS: match title RPC restores local TitleIds; real titles, opponents, errors, account switching and loadout attributes preserved.");
socket.Reject = true;
try { await relay.SpawnLiveAsync(new JArray(new JObject { ["productId"] = 24, ["paintId"] = 0 })); throw new Exception("Rejection reported success"); }
catch (InvalidDataException ex) { Check(ex.Message.Contains("TestRejected"), "Wrong rejection message"); }
string rejectedId = JArray.Parse(File.ReadAllText(registry)).OfType<JObject>().Single(item => item.Value<int>("ProductID") == 24).Value<string>("InstanceID");
socket.Reject = false;
await relay.SpawnLiveAsync(new JArray(new JObject { ["productId"] = 24, ["paintId"] = 0 }));
Check(JArray.Parse(File.ReadAllText(registry)).OfType<JObject>().Single(item => item.Value<int>("ProductID") == 24).Value<string>("InstanceID") == rejectedId, "Retry created a duplicate ID");
var orderedSend = socket.OnSend;
var deliveredOrder = new List<int>();
socket.OnSend = raw => {
    var body = JObject.Parse(Encoding.UTF8.GetString(raw).Split("\r\n\r\n")[1]);
    deliveredOrder.AddRange(((JArray)body["ProductData"]).Select(item => item.Value<int>("ProductID")));
    orderedSend(raw);
};
await relay.SpawnLiveAsync(new JArray(
    new JObject { ["productId"] = 5681, ["paintId"] = 0 },
    new JObject { ["productId"] = 7478, ["paintId"] = 0 },
    new JObject { ["productId"] = 23, ["paintId"] = 0 },
    new JObject { ["productId"] = 5681, ["paintId"] = 0 }));
Check(deliveredOrder.SequenceEqual(new[] { 5681, 7478, 23 }),
    "Decal and goal explosion delivery order or deduplication changed");
socket.OnSend = orderedSend;
try { await relay.SpawnLiveAsync(new JArray(new JObject { ["productId"] = 3036, ["paintId"] = 0 }));
    throw new Exception("Generic title without TitleId was accepted"); }
catch (ArgumentException) { }
var bulk = new JArray(Enumerable.Range(100, 130).Select(id => new JObject { ["productId"] = id, ["paintId"] = 0 }));
int before = socket.Messages;
var bulkResult = await relay.SpawnLiveAsync(bulk);
Check(bulkResult.Value<int>("delivered") == 130 && socket.Messages - before == 3, "Bulk batching failed");
string previousRegistry = File.ReadAllText(registry);
try { await relay.SpawnLiveAsync(new JArray(new JObject { ["productId"] = 25, ["paintId"] = 19 })); throw new Exception("Removed glow paint accepted"); }
catch (ArgumentException) { }
Check(File.ReadAllText(registry) == previousRegistry, "Invalid request modified registry");
Check(!(bool)consume.Invoke(relay, new object[] {socket, Encoding.UTF8.GetBytes("PsyServiceID: 123\r\n\r\n"), null})!, "Unrelated server reply consumed");
relay.LiveReplyTimeout = TimeSpan.FromMilliseconds(40);
relay.LiveRetryDelay = TimeSpan.FromMilliseconds(1);
var normalSend = socket.OnSend;
var attempts = new List<byte[]>();
socket.OnSend = raw => { attempts.Add(raw); if (attempts.Count > 1) normalSend(raw); };
await relay.SpawnLiveAsync(new JArray(new JObject { ["productId"] = 900, ["paintId"] = 3 }));
Check(attempts.Count == 2, "Missing ACK did not retry");
string Instance(byte[] raw) => JObject.Parse(Encoding.UTF8.GetString(raw).Split("\r\n\r\n")[1])["ProductData"][0].Value<string>("InstanceID");
Check(Instance(attempts[0]) == Instance(attempts[1]), "Automatic retry changed instance ID");
attempts.Clear();
socket.OnSend = raw => attempts.Add(raw);
try { await relay.SpawnLiveAsync(new JArray(new JObject { ["productId"] = 901, ["paintId"] = 0 })); throw new Exception("Unacknowledged delivery reported success"); }
catch (IOException) { Check(attempts.Count == 3, "Retries were not bounded"); }
normalSend(attempts[0]); // A late local ACK must still be consumed.
attempts.Clear();
socket.OnSend = raw => {
    attempts.Add(raw);
    if (attempts.Count == 2) normalSend(attempts[0]); // First request ACK arrives during second wait.
};
await relay.SpawnLiveAsync(new JArray(new JObject { ["productId"] = 903, ["paintId"] = 0 }));
Check(attempts.Count == 2, "Late first acknowledgement was discarded during retry");
socket.OnSend = normalSend;
bool switched = false;
socket.OnSend = raw => {
    if (!switched) {
        switched = true;
        var replacement = Activator.CreateInstance(sessionType, BindingFlags.Instance | BindingFlags.NonPublic, null, new object[] {socket}, null);
        typeof(ProductDeliveryRelay).GetField("liveSession", BindingFlags.NonPublic | BindingFlags.Instance)!.SetValue(relay, replacement);
        ((CancellationTokenSource)sessionType.GetField("Disconnected", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(session)!).Cancel();
    } else normalSend(raw);
};
await relay.SpawnLiveAsync(new JArray(new JObject { ["productId"] = 902, ["paintId"] = 0 }));
Check(switched, "Reconnect test did not replace session");
// A new game connection can use a cached inventory without GetPlayerProducts.
// The launch restore must send existing stable IDs without requiring that call.
var currentSession = typeof(ProductDeliveryRelay).GetField("liveSession", BindingFlags.NonPublic | BindingFlags.Instance)!.GetValue(relay)!;
socket.OnSend = normalSend;
var restoreItems = typeof(ProductDeliveryRelay).GetMethod("RestoreRegisteredItemsAsync", BindingFlags.NonPublic | BindingFlags.Instance)!;
int beforeRestore = socket.Messages;
await (Task)restoreItems.Invoke(relay, new[] { currentSession, null, false })!;
Check(socket.Messages > beforeRestore, "Cached-inventory launch never restored registered items.");
int afterRestore = socket.Messages;
await (Task)restoreItems.Invoke(relay, new[] { currentSession, null, false })!;
Check(socket.Messages == afterRestore, "Repeated restore duplicated already delivered IDs.");
string registryBeforeRecovery = File.ReadAllText(registry);
File.WriteAllText(registry, "[");
Check(LocalProductRegistry.Read(registry).ToString(Newtonsoft.Json.Formatting.None) == registryBeforeRecovery,
    "Interrupted registry write did not recover the complete backup.");
LocalProductRegistry.Update(registry, entries => { });
Check(File.ReadAllText(registry) == registryBeforeRecovery, "Recovery update lost registered instances.");
string parallelRegistry = Path.Combine(folder, "parallel.json");
await Task.WhenAll(Enumerable.Range(0, 32).Select(i => Task.Run(() =>
    LocalProductRegistry.Update(parallelRegistry, entries => entries.Add(new JObject { ["ProductID"] = i + 1 })))));
Check(LocalProductRegistry.Read(parallelRegistry).Count == 32, "Concurrent registry writes lost items.");
LocalProductRegistry.Update(parallelRegistry, entries => entries.Clear());
File.WriteAllText(parallelRegistry, "[");
Check(LocalProductRegistry.Read(parallelRegistry).Count == 0, "Recovery resurrected intentionally removed items.");
Console.WriteLine("PASS: cached-inventory launch restore, stable IDs, reconnect deduplication, interrupted-file recovery, concurrent writes, removal recovery.");
Console.WriteLine("PASS: headers, ACK, paints, stable IDs, visual item order, deduplication, rejection, batching, validation, automatic timeout retry, bounded retries, late ACK.");
await HttpInventoryTests.RunAsync();
await RelayCallerTests.RunAsync();

sealed class GameSocket : WebSocket
{
    internal Action<byte[]> OnSend;
    internal int Messages;
    internal bool Reject;
    public override WebSocketCloseStatus? CloseStatus => null;
    public override string CloseStatusDescription => null;
    public override WebSocketState State => WebSocketState.Open;
    public override string SubProtocol => null;
    public override void Abort() { }
    public override void Dispose() { }
    public override Task CloseAsync(WebSocketCloseStatus status, string desc, CancellationToken token) => Task.CompletedTask;
    public override Task CloseOutputAsync(WebSocketCloseStatus status, string desc, CancellationToken token) => Task.CompletedTask;
    public override Task<WebSocketReceiveResult> ReceiveAsync(ArraySegment<byte> buffer, CancellationToken token) => throw new NotSupportedException();
    public override Task SendAsync(ArraySegment<byte> buffer, WebSocketMessageType type, bool end, CancellationToken token) { Messages++; OnSend(buffer.ToArray()); return Task.CompletedTask; }
}
