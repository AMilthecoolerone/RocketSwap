using System.Text.Json.Nodes;

internal static class RestoreSelection
{
    internal static void Save(string root, string scope)
    {
        var config = Path.Combine(Directory.GetParent(root)!.FullName, "rank-spoof.tsv");
        var fields = File.Exists(config) ? File.ReadAllText(config).Trim().Split('\t').ToList() : new List<string>();
        while (fields.Count < 6) fields.Add(new[] { "0", "11", "22", "2000", "-1", "-1" }[fields.Count]);
        var path = Path.Combine(root, "Backups", "rank_spoofs.json");
        if (scope == "season") { fields[4] = "-1"; fields[5] = "-1"; }
        else {
            var state = File.Exists(path) ? JsonNode.Parse(File.ReadAllText(path))!.AsObject() : new JsonObject { ["version"] = 1, ["playlists"] = new JsonArray() };
            var playlists = state["playlists"]!.AsArray();
            if (scope == "all") { playlists.Clear(); fields[4] = "-1"; fields[5] = "-1"; }
            else {
                int id = int.Parse(scope);
                for (int i=playlists.Count-1; i>=0; --i)
                    if (playlists[i]!["playlistId"]!.GetValue<int>() == id) playlists.RemoveAt(i);
            }
            // The next launch must not reinsert the selection just removed.
            if (scope == "all" || fields[1] == scope) {
                if (playlists.Count == 0) fields[0] = "0";
                else {
                    var next = playlists[0]!;
                    fields[0]="1"; fields[1]=next["playlistId"]!.ToString();
                    fields[2]=next["rankTier"]!.ToString(); fields[3]=next["mmr"]!.ToString();
                }
            }
            File.WriteAllText(path + ".tmp", state.ToJsonString());
            File.Move(path + ".tmp", path, true);
        }
        File.WriteAllText(config + ".tmp", string.Join('\t', fields));
        File.Move(config + ".tmp", config, true);
    }
}
