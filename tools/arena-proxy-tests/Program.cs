using System.Reflection;
using System.Globalization;
using Newtonsoft.Json.Linq;

var assembly = Assembly.Load("RocketSwap.TitleProxyHost");
var configType = assembly.GetType("Rocket_Swap.CatalogProxyConfig", true)!;
var proxyType = assembly.GetType("Rocket_Swap.TitleCatalogProxy", true)!;
var rewrite = proxyType.GetMethods(BindingFlags.Static | BindingFlags.NonPublic)
    .Single(m => m.Name == "TryRewriteCatalogJson" && m.GetParameters()[1].ParameterType == configType);
void Check(bool value, string message) { if (!value) throw new Exception(message); }
object Config(bool enabled) => configType.GetMethod("Parse")!.Invoke(null, new object[] {
    new JObject { ["ArenaTheme"] = new JObject { ["Enabled"] = enabled, ["BlueColor"] = "#FF14B1", ["OrangeColor"] = "#07FFCB" } }.ToString()
})!;
JObject Rewrite(JObject original, bool enabled, out int changes) {
    object[] call = { original.ToString(), Config(enabled), "", 0 };
    rewrite.Invoke(null, call);
    changes = (int)call[3];
    return JObject.Parse((string)call[2]);
}
CultureInfo.CurrentCulture = CultureInfo.GetCultureInfo("de-DE");
var original = JObject.Parse(File.ReadAllText(args[0]));
var updated = Rewrite(original, true, out var changes);
Check(changes > 0, "Enabled configuration did not change");
foreach (var name in new[] { "Training", "UGCTraining", "PrivateMatch", "OnlineFreeplay" }) {
    Check(updated[name]?["TeamColors"] is JArray colors && colors.Count == 2, name + " missing team colors");
    Check(JToken.DeepEquals(original[name]?["bIgnoreAssignTeams"], updated[name]?["bIgnoreAssignTeams"]), "Assignment rule changed");
}
var overrides = (JArray)updated["ClassPropertyConfig"]!["Overrides"]!;
Check(!overrides.OfType<JObject>().Any(x => (string)x["Class"] == "SeqAct_SetStadiumTeamColors_TA"), "Experimental stadium overrides returned");
foreach (var entry in (JArray)original["ClassPropertyConfig"]!["Overrides"]!)
    Check(overrides.Any(x => JToken.DeepEquals(x, entry)), "Unrelated override changed");
Rewrite(updated, true, out var secondChanges);
Check(secondChanges == 0, "Rewrite not idempotent");
var restored = Rewrite(original, false, out var restoredChanges);
Check(restoredChanges == 0 && JToken.DeepEquals(original, restored), "Disabled mode changed upstream colors");
Check(JToken.DeepEquals(original["PlayerTitleConfig"], updated["PlayerTitleConfig"]), "Titles changed");
Console.WriteLine("PASS: training/private playlists, no experimental stadium overrides, idempotence, restore passthrough, unrelated data preserved.");
Console.WriteLine("This validates proxy output only, not live arena rendering.");
var accessible = (JObject)original.DeepClone();
accessible["ProfileSettings"] = new JObject { ["Class"] = "ProfileSettings_TA", ["bColorBlind"] = true };
((JArray)accessible["ClassPropertyConfig"]!["Overrides"]!).Add(new JObject {
    ["Class"] = "TeamColorPreferences_TA", ["Property"] = "bColorBlind", ["Value"] = "true"
});
var accessibleUpdated = Rewrite(accessible, true, out _);
var accessibilityOverrides = (JArray)accessibleUpdated["ClassPropertyConfig"]!["Overrides"]!;
Check(accessibilityOverrides.OfType<JObject>().Count(x => (string)x["Class"] == "TeamColorPreferences_TA" &&
    (string)x["Property"] == "bColorBlind" && (string)x["Value"] == "true") == 1, "Colorblind preference was overridden");
Check(JToken.DeepEquals(accessible["ProfileSettings"], accessibleUpdated["ProfileSettings"]), "Saved accessibility option changed");
Check(JToken.DeepEquals(accessible, Rewrite(accessible, false, out _)), "Disabled mode did not preserve colorblind behavior");
Rewrite(accessibleUpdated, true, out var accessibilityRepeat);
Check(accessibilityRepeat == 0, "Accessibility rewrite not idempotent");
Console.WriteLine("PASS: colorblind preferences left untouched, disabled passthrough, idempotence.");

var supported = new HashSet<string> { "MMBG_EuroDusk", "MMBG_AquaGrass", "MMBG_BeachNightGrass", "MMBG_Woods", "MMBG_TokyoArcade", "MMBG_FutureUtopia", "MMBG_Anniversary", "MMBG_Mall", "MMBG_Paris", "MMBG_FuturaNight", "MMBG_UtopiaSnow", "MMBG_ParkSnowy", "MMBG_FireAndIce", "MMBG_Oasis", "MMBG_Vida", "MMBG_TokyoHax", "MMBG_WoodsNight" };
foreach (var arena in supported.Concat(new[] { "MMBG_Circuit", "MMBG_FireAndIce", "MMBG_Outlaw", "MMBG_ParkSnowy", "MMBG_TokyoHax", "MMBG_UtopiaLux", "MMBG_UtopiaSnow", "MMBG_WoodsNight", "unknown-map" })) {
    var lobby = JObject.Parse("{\"UIConfig\":{\"Class\":\"UIConfig_TA\",\"MainMenuBG\":\"MMBG_Default\",\"bShowAnthems\":true},\"Other\":[1,2]}");
    foreach (var enabled in new[] { true, false }) {
        var config = configType.GetMethod("Parse")!.Invoke(null, new object[] {
            new JObject { ["MainMenuBackground"] = new JObject { ["Enabled"] = enabled, ["ID"] = arena } }.ToString()
        })!;
        object[] call = { lobby.ToString(), config, "", 0 };
        rewrite.Invoke(null, call);
        var result = JObject.Parse((string)call[2]);
        var expected = (JObject)lobby.DeepClone();
        if (enabled && supported.Contains(arena)) expected["UIConfig"]!["MainMenuBG"] = arena;
        Check(JToken.DeepEquals(expected, result), "Lobby rewrite changed unrelated settings or accepted an unknown arena");
        object[] repeat = { result.ToString(), config, "", 0 }; rewrite.Invoke(null, repeat);
        Check((int)repeat[3] == 0, "Lobby rewrite not idempotent");
    }
}
Console.WriteLine("PASS: 17 connected lobby backgrounds, 8 disconnected legacy IDs rejected, invalid IDs, disabled passthrough and unrelated catalog preservation.");
foreach (var extra in new[] { false, true }) {
    var source = JObject.Parse("{\"UIConfig\":{\"MainMenuBG\":\"MMBG_FuturaNight\"}}");
    var config = configType.GetMethod("Parse")!.Invoke(null, new object[] {
        new JObject { ["MainMenuBackground"] = new JObject { ["Enabled"] = true, ["Extra"] = extra, ["ID"] = "MMBG_WoodsNight" } }.ToString()
    })!;
    object[] call = { source.ToString(), config, "", 0 }; rewrite.Invoke(null, call);
    Check((string)JObject.Parse((string)call[2])["UIConfig"]!["MainMenuBG"]! == "MMBG_WoodsNight", "Restored night arena applies with either legacy Extra flag");
}
Console.WriteLine("PASS: Restored night arena accepted with either Extra flag.");
