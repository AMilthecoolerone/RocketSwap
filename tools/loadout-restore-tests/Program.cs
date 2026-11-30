using System.Reflection;
using Newtonsoft.Json.Linq;

var assembly = Assembly.LoadFrom(Path.GetFullPath(args[0]));
var type = assembly.GetType("Rocket_Swap.TitleCatalogProxy", true)!;
var flags = BindingFlags.NonPublic | BindingFlags.Static;
var ids = ((IEnumerable<int>)type.GetMethod("LiveInventoryProductIds", flags)!.Invoke(null, null)!).ToArray();
if (!ids.SequenceEqual(new[] { 3036 }))
    throw new Exception("Login preparation must not prohibit unspawned boosts or paint finishes");
var spawnedIds = new[] { 23, 24, 3036, 63, 64, 65, 66, 67, 1319, 270, 273, 266, 4127 };
var root = JObject.Parse("{\"ProductsConfig\":{\"ProhibitedProducts\":[{\"ProhibitedID\":999999,\"keep\":true}]}}");
var rewrite = type.GetMethod("RewriteOwningClientProductRules", flags)!;
rewrite.Invoke(null, new object[] { root, spawnedIds });
var rules = (JArray)root["ProductsConfig"]!["ProhibitedProducts"]!;
foreach (int id in spawnedIds) {
    var rule = rules.OfType<JObject>().Single(r => r.Value<int>("ProhibitedID") == id);
    int replacement = rule["Replacement"]!.Value<int>("ProductID");
    if (replacement != (id == 23 ? 24 : 0) || rule.Value<bool>("bShowForOwningClient") != true)
        throw new Exception($"Invalid restoration rule for {id}");
}
if ((int)rewrite.Invoke(null, new object[] { root, spawnedIds })! != 0) throw new Exception("Repeated rewrite changed rules");
var finishRewrite = type.GetMethod("RewritePaintFinishRestoreRules", flags)!;
var finishIds = new[] { 270, 273, 266, 4127 };
finishRewrite.Invoke(null, new object[] { root, spawnedIds, finishIds });
foreach (int id in finishIds) {
    var rule = rules.OfType<JObject>().Single(r => r.Value<int>("ProhibitedID") == id);
    int expected = id == 270 ? 273 : id == 273 ? 0 : 270;
    if (rule["Replacement"]!.Value<int>("ProductID") != expected)
        throw new Exception($"Invalid paint-finish restoration rule for {id}");
}
foreach (int id in spawnedIds) {
    var visited = new HashSet<int>();
    int current = id;
    while (current != 0) {
        if (!visited.Add(current)) throw new Exception($"Replacement cycle for {id}");
        var rule = rules.OfType<JObject>().SingleOrDefault(r => r.Value<int>("ProhibitedID") == current);
        if (rule == null) break;
        current = rule["Replacement"]!.Value<int>("ProductID");
    }
}
if ((int)finishRewrite.Invoke(null, new object[] { root, spawnedIds, finishIds })! != 0)
    throw new Exception("Repeated paint-finish rewrite changed rules");
if (!rules.OfType<JObject>().Single(r => r.Value<int>("ProhibitedID") == 999999).Value<bool>("keep"))
    throw new Exception("Unrelated rule changed");
var configType = assembly.GetType("Rocket_Swap.CatalogProxyConfig", true)!;
var config = configType.GetMethod("Parse", BindingFlags.Public | BindingFlags.Static)!.Invoke(null, new object[] {
    "{\"LocalLoadoutOverride\":{\"Enabled\":true,\"ProductIds\":[4127,63],\"PaintFinishIds\":[4127]}}"
})!;
var fullRewrite = type.GetMethods(flags).Single(method => method.Name == "TryRewriteCatalogJson" &&
    method.GetParameters().Length == 4 && method.GetParameters()[1].ParameterType == configType);
// A fresh install has no spawned products yet. It still needs the local
// inventory endpoint before Rocket League opens its first lobby connection.
var liveOnly = configType.GetMethod("Parse", BindingFlags.Public | BindingFlags.Static)!.Invoke(null,
    new object[] { "{\"LiveInventoryEnabled\":true}" })!;
object[] freshLobby = { "{\"ProductsConfig\":{\"ProhibitedProducts\":[]}}", liveOnly, null!, 0 };
if (!(bool)fullRewrite.Invoke(null, freshLobby)! || freshLobby[2] is not string liveJson)
    throw new Exception("First-launch live inventory did not prepare the catalog");
var liveRoot = JObject.Parse(liveJson);
var titleAttributes = (JArray)liveRoot["ProductsConfig"]!["AllowedAttributeNamesForOnlineDuplication"]!;
if (!titleAttributes.Values<string>().SequenceEqual(new[] { "Quality", "TitleId" }))
    throw new Exception("TitleId was dropped from online-product duplication, or the default Quality attribute was lost");
var existingTitleAttributes = JObject.Parse("{\"ProductsConfig\":{\"AllowedAttributeNamesForOnlineDuplication\":[\"Quality\",\"Painted\",\"CustomAttribute\"]}}");
object[] titleAttributeRewrite = { existingTitleAttributes.ToString(), liveOnly, null!, 0 };
fullRewrite.Invoke(null, titleAttributeRewrite);
var preservedTitleAttributes = JObject.Parse((string)titleAttributeRewrite[2])["ProductsConfig"]!["AllowedAttributeNamesForOnlineDuplication"]!;
if (!preservedTitleAttributes.Values<string>().SequenceEqual(new[] { "Quality", "Painted", "CustomAttribute", "TitleId" }))
    throw new Exception("Spawned title preservation replaced another product's attribute rules");
if (liveRoot["PsyNetUrl"]?["URL"]?.Value<string>() != "https://config.psynet.gg/Services" ||
    liveRoot["PsyNetUrl"]?["URLv2"]?.Value<string>() != "https://config.psynet.gg/rpc")
    throw new Exception("First-launch lobby connection bypassed the live inventory relay");
object[] repeatedLobby = { liveJson, liveOnly, null!, 0 };
fullRewrite.Invoke(null, repeatedLobby);
if ((int)repeatedLobby[3] != 0)
    throw new Exception("Repeated live inventory endpoint rewrite changed the catalog");
object[] arguments = { "{\"ProductsConfig\":{\"ProhibitedProducts\":[]}}", config, null!, 0 };
if (!(bool)fullRewrite.Invoke(null, arguments)! || arguments[2] is not string rewritten)
    throw new Exception("Catalog rewrite did not apply the paint-finish rule");
var integrated = JObject.Parse(rewritten)["ProductsConfig"]!["ProhibitedProducts"]!.Values<JObject>().ToArray();
if (integrated.Single(rule => rule.Value<int>("ProhibitedID") == 4127)["Replacement"]!.Value<int>("ProductID") != 270 ||
    integrated.Single(rule => rule.Value<int>("ProhibitedID") == 63)["Replacement"]!.Value<int>("ProductID") != 0)
    throw new Exception("Integrated catalog rewrite changed an ordinary item or missed the finish");
Console.WriteLine("PASS: no unspawned item rules, finish-specific replacements, no replacement cycles, repeated rewrite, unrelated rule preservation.");
Console.WriteLine("Configuration regression tests only; public-match goal respawns require an in-game check.");
