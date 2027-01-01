using System.Net.WebSockets;
using System.Reflection;
using System.Runtime.Loader;
using System.Text;
using Newtonsoft.Json.Linq;
using Newtonsoft.Json;

const BindingFlags members = BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance | BindingFlags.Static;
string assemblyPath = Path.GetFullPath(args[0]);
AssemblyLoadContext.Default.Resolving += (_, name) => {
    string path = Path.Combine(Path.GetDirectoryName(assemblyPath), name.Name + ".dll");
    return File.Exists(path) ? AssemblyLoadContext.Default.LoadFromAssemblyPath(path) : null;
};
var assembly = Assembly.LoadFrom(assemblyPath);
string spawnedTitleId = args.Length > 2 ? args[2] : "BackupPlan";
var relayType = assembly.GetTypes().Single(type => typeof(IDisposable).IsAssignableFrom(type) &&
    type.GetConstructors(members).Any(ctor => ctor.GetParameters().Select(p => p.ParameterType)
        .SequenceEqual(new[] { typeof(string), typeof(string), typeof(Action<string, bool>) })));
string root = Path.GetFullPath(args[1]);
Directory.CreateDirectory(root);
string registry = Path.Combine(root, "spawned-local-products.json");
string instance = "00112233445566778899aabbccddeeff";
var product = new JObject { ["ProductID"] = 4284, ["InstanceID"] = instance,
    ["Attributes"] = new JArray(new JObject { ["Key"] = "PaintID", ["Value"] = 3 }),
    ["SeriesID"] = 0, ["AddedTimestamp"] = 1791327600L, ["UpdatedTimestamp"] = 1791327600L };
var title = new JObject { ["ProductID"] = 3036, ["InstanceID"] = "ffeeddccbbaa99887766554433221100",
    ["Attributes"] = new JArray(new JObject { ["Key"] = "TitleId", ["Value"] = spawnedTitleId }),
    ["SeriesID"] = 1, ["AddedTimestamp"] = 1791327600L, ["UpdatedTimestamp"] = 1791327600L };
File.WriteAllText(registry, new JArray(product, title).ToString());
var errors = new List<string>();
Action<string, bool> log = (message, error) => { if (error) errors.Add(message); };
using var relay = (IDisposable)Activator.CreateInstance(relayType, members, null,
    new object[] { Path.Combine(root, "pending.json"), registry, log }, null);
var injectorType = relayType.GetNestedTypes(members).Single(type => type.GetConstructors(members)
    .Any(ctor => ctor.GetParameters().Select(p => p.ParameterType).SequenceEqual(new[] { typeof(string), typeof(string) })));
object injector = relayType.GetFields(members).Single(field => field.FieldType == injectorType).GetValue(relay);
var mutate = injectorType.GetMethods(members).Single(method => method.ReturnType == typeof(bool) &&
    method.GetParameters().Select(p => p.ParameterType).SequenceEqual(new[] {
        typeof(string), typeof(string), typeof(string), typeof(byte[]), typeof(byte[]).MakeByRefType(), typeof(string).MakeByRefType() }));
object[] mutation = { "Products/GetPlayerProducts v2", "fixture", "12345",
    Encoding.UTF8.GetBytes("{\"Result\":{\"ProductData\":[]}}"), null, null };
if (!(bool)mutate.Invoke(injector, mutation)) throw new Exception("Packaged inventory response did not restore saved selections: " + string.Join("; ", errors));
var restored = (JArray)JObject.Parse(Encoding.UTF8.GetString((byte[])mutation[4]))["Result"]["ProductData"];
if (restored.Count != 2 || restored[0].Value<int>("ProductID") != 4284 ||
    restored[0].Value<string>("InstanceID") != instance || restored[0]["Attributes"][0].Value<int>("Value") != 3)
    throw new Exception("Packaged product/paint JSON contract changed.");
var observe = injectorType.GetMethods(members).Single(method => method.ReturnType == typeof(void) &&
    method.GetParameters().Select(p => p.ParameterType).SequenceEqual(new[] { typeof(string), typeof(string), typeof(byte[]) }));
bool Reply(string service, string id, string request, string response, out JObject rewritten) {
    observe.Invoke(injector, new object[] { service, id, Encoding.UTF8.GetBytes(request) });
    object[] values = { service, id, "12345", Encoding.UTF8.GetBytes(response), null, null };
    bool changed = (bool)mutate.Invoke(injector, values);
    rewritten = JObject.Parse(Encoding.UTF8.GetString((byte[])values[4]));
    return changed;
}
Reply("Auth/AuthPlayer v2", "self-login", "{\"Platform\":\"Epic\",\"PlayerID\":\"00112233445566778899aabbccddeeff\"}", "{\"Result\":{}}", out _);
string ownTitleQuery = "{\"PlayerID\":{\"EpicAccountId\":\"00112233445566778899aabbccddeeff\",\"Platform\":\"Epic\",\"Uid\":0}}";
string titleReply = "{\"Result\":{\"Titles\":[\"Veteran\"],\"Metadata\":\"keep\"}}";
if (!Reply("Players/GetPlayerTitles v1", "match-title", ownTitleQuery, titleReply, out var matchTitles) ||
    !((JArray)matchTitles["Result"]["Titles"]).Values<string>().SequenceEqual(new[] { "Veteran", spawnedTitleId }) ||
    matchTitles["Result"].Value<string>("Metadata") != "keep")
    throw new Exception("Packaged match title refresh did not preserve spawned TitleIds.");
observe.Invoke(injector, new object[] { "Players/GetPlayerTitles v1", "title-response-correlation", Encoding.UTF8.GetBytes(ownTitleQuery) });
var envelopeMutation = injectorType.GetMethods(members).Single(method => method.ReturnType == typeof(bool) &&
    method.GetParameters().Select(p => p.ParameterType).SequenceEqual(new[] { typeof(byte[]), typeof(byte[]).MakeByRefType() }));
object[] dualHeader = { Encoding.UTF8.GetBytes("PsyResponseID: title-response-correlation\r\nPsyRequestID: unrelated-envelope\r\nPsyTime: 12345\r\n\r\n" + titleReply), null };
if (!(bool)envelopeMutation.Invoke(injector, dualHeader) || !Encoding.UTF8.GetString((byte[])dualHeader[1]).Contains(spawnedTitleId))
    throw new Exception("Protected title helper used the wrong response correlation header.");
if (Reply("Players/GetPlayerTitles v1", "repeated-match-title", ownTitleQuery, matchTitles.ToString(), out _))
    throw new Exception("Packaged match title refresh duplicated a TitleId.");
if (Reply("Players/GetPlayerTitles v1", "remote-title", "{\"PlayerID\":{\"EpicAccountId\":\"ffffffffffffffffffffffffffffffff\"}}", titleReply, out var remote) ||
    !JToken.DeepEquals(remote, JObject.Parse(titleReply)))
    throw new Exception("Packaged title refresh changed another player's titles.");
Console.WriteLine("PASS: packaged match title refresh, local account scope, duplicate refusal and real/opponent title preservation.");
var configType = assembly.GetTypes().Single(type => type.GetProperty("LiveInventoryEnabled") != null && type.GetProperty("LocalLoadoutOverride") != null);
var catalogRewrite = assembly.GetTypes().SelectMany(type => type.GetMethods(members))
    .Single(method => method.IsStatic && method.ReturnType == typeof(bool) &&
        method.GetParameters().Select(parameter => parameter.ParameterType).SequenceEqual(new[] {
            typeof(string), configType, typeof(string).MakeByRefType(), typeof(int).MakeByRefType() }));
object config = JsonConvert.DeserializeObject("{\"LiveInventoryEnabled\":true}", configType);
object[] catalogArgs = { "{\"ProductsConfig\":{\"ProhibitedProducts\":[],\"AllowedAttributeNamesForOnlineDuplication\":[\"Quality\",\"Painted\"]}}", config, null, 0 };
catalogRewrite.Invoke(null, catalogArgs);
var allowed = JObject.Parse((string)catalogArgs[2])["ProductsConfig"]["AllowedAttributeNamesForOnlineDuplication"];
if (!allowed.Values<string>().SequenceEqual(new[] { "Quality", "Painted", "TitleId" }))
    throw new Exception("Packaged online duplication stripped TitleId or another product attribute.");
Console.WriteLine("PASS: packaged title attribute survives online product duplication without replacing existing rules.");
var sessionType = relayType.GetNestedTypes(members).Single(type => type.GetConstructors(members)
    .Any(ctor => ctor.GetParameters().Select(p => p.ParameterType).SequenceEqual(new[] { typeof(WebSocket) })));
var socket = new TestSocket();
object session = Activator.CreateInstance(sessionType, members, null, new object[] { socket }, null);
relayType.GetFields(members).Single(field => field.FieldType == sessionType).SetValue(relay, session);
var consume = relayType.GetMethods(members).Single(method => method.ReturnType == typeof(bool) &&
    method.GetParameters().Select(p => p.ParameterType).SequenceEqual(new[] { typeof(WebSocket), typeof(byte[]), sessionType }));
socket.OnSend = raw => {
    string text = Encoding.UTF8.GetString(raw);
    string id = text.Split("\r\n").Single(line => line.StartsWith("PsyRequestID:")).Split(':')[1].Trim();
    var body = JObject.Parse(text.Split("\r\n\r\n")[1]);
    if (body["ProductData"][0].Value<string>("InstanceID") != instance)
        throw new Exception("Packaged launch replay changed the registered item ID.");
    byte[] reply = Encoding.UTF8.GetBytes("PsyResponseID: " + id + "\r\n\r\n");
    if (!(bool)consume.Invoke(relay, new object[] { socket, reply, session })) throw new Exception("Packaged acknowledgement was not consumed.");
};
var replay = relayType.GetMethods(members).Single(method => method.ReturnType == typeof(Task) &&
    method.GetParameters().Select(p => p.ParameterType).SequenceEqual(new[] { sessionType, typeof(TimeSpan?), typeof(bool) }));
await (Task)replay.Invoke(relay, new[] { session, null, false });
if (socket.Messages != 1 || errors.Count != 0) throw new Exception("Packaged cached-inventory launch replay failed: " + string.Join("; ", errors));
if (!File.Exists(Path.Combine(root, "local-product-session.json"))) throw new Exception("Delivered item ownership was not recorded.");
Console.WriteLine("PASS: packaged saved-inventory injection, stable IDs, painted item serialization, launch replay and cleanup ownership.");

sealed class TestSocket : WebSocket
{
    internal Action<byte[]> OnSend;
    internal int Messages;
    public override WebSocketCloseStatus? CloseStatus => null;
    public override string CloseStatusDescription => null;
    public override WebSocketState State => WebSocketState.Open;
    public override string SubProtocol => null;
    public override void Abort() { }
    public override void Dispose() { }
    public override Task CloseAsync(WebSocketCloseStatus status, string description, CancellationToken token) => Task.CompletedTask;
    public override Task CloseOutputAsync(WebSocketCloseStatus status, string description, CancellationToken token) => Task.CompletedTask;
    public override Task<WebSocketReceiveResult> ReceiveAsync(ArraySegment<byte> bytes, CancellationToken token) => throw new NotSupportedException();
    public override Task SendAsync(ArraySegment<byte> bytes, WebSocketMessageType type, bool end, CancellationToken token)
    { Messages++; OnSend(bytes.ToArray()); return Task.CompletedTask; }
}
