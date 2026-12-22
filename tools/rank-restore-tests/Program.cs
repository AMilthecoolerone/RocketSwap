var root = Path.Combine(Path.GetTempPath(), "RocketSwap-rank-test-" + Guid.NewGuid().ToString("N"));
Directory.CreateDirectory(root);
var original = Path.Combine(root, "original");
var live = Path.Combine(root, "live");
void Check(bool value) { if (!value) throw new Exception("Restore regression failed"); }
File.WriteAllText(original, "original fixture");
File.WriteAllText(live, "spoof fixture");
RankFiles.Restore(original, live);
Check(File.ReadAllText(live) == "original fixture");
Check(File.ReadAllText(original) == "original fixture");
Check(!File.Exists(live + ".rocketswap_restore"));
RankFiles.Restore(original, live);
Check(File.ReadAllText(live) == "original fixture");
try { RankFiles.Restore(Path.Combine(root, "missing"), live); throw new Exception("Expected missing backup"); }
catch (FileNotFoundException) { Check(File.ReadAllText(live) == "original fixture"); }
using (var locked = new FileStream(live, FileMode.Open, FileAccess.Read, FileShare.None)) {
    try { RankFiles.Restore(original, live); throw new Exception("Expected locked target"); }
    catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { Check(!File.Exists(live + ".rocketswap_restore")); }
}
Check(File.ReadAllText(live) == "original fixture");
Console.WriteLine("PASS: restore, retained backup, repeated restore, missing backup, locked target, temporary cleanup.");
Directory.CreateDirectory(Path.Combine(root, "Backups"));
var shell = Path.Combine(root, "GFxShell_SF.upk");
var prepared = Path.Combine(root, "prepared");
File.WriteAllText(shell, "current themed menu");
File.WriteAllText(prepared, "reward fixture");
var reward = new RewardSession(root, root);
reward.Apply(prepared);
Check(File.ReadAllText(shell) == "reward fixture");
new RewardSession(root, root).Restore(); // Simulate recovery in a fresh helper.
Check(File.ReadAllText(shell) == "current themed menu");
reward.Restore();
reward.Apply(prepared);
File.WriteAllText(shell, "new game update");
try { reward.Restore(); throw new Exception("Expected changed-file protection"); }
catch (IOException) { Check(File.ReadAllText(shell) == "new game update"); }
Console.WriteLine("PASS: reward staging, session recovery, repeat restore, unrelated update preserved.");
var selectionRoot = Path.Combine(root, "RankSpoofing");
Directory.CreateDirectory(Path.Combine(selectionRoot,"Backups"));
var selectedConfig=Path.Combine(root,"rank-spoof.tsv");
var selectedState=Path.Combine(selectionRoot,"Backups","rank_spoofs.json");
File.WriteAllText(selectedConfig,"1\t10\t22\t3\t7\t9");
File.WriteAllText(selectedState,"{\"version\":1,\"playlists\":[{\"playlistId\":10,\"rankTier\":22,\"mmr\":3},{\"playlistId\":11,\"rankTier\":20,\"mmr\":1600}]}");
RestoreSelection.Save(selectionRoot,"10");
Check(File.ReadAllText(selectedConfig)=="1\t11\t20\t1600\t7\t9");
Check(!File.ReadAllText(selectedState).Contains("\"playlistId\":10"));
RestoreSelection.Save(selectionRoot,"season");
Check(File.ReadAllText(selectedConfig)=="1\t11\t20\t1600\t-1\t-1");
File.WriteAllText(selectedConfig,"1\t11\t20\t1600\t7\t9");
RestoreSelection.Save(selectionRoot,"all");
Check(File.ReadAllText(selectedConfig).StartsWith("0\t"));
Check(File.ReadAllText(selectedConfig).EndsWith("\t-1\t-1"));
Check(System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(selectedState))!["playlists"]!.AsArray().Count==0);
Console.WriteLine("PASS: selected playlist removed, other playlist retained, season-only restore, all ranks cleared.");
