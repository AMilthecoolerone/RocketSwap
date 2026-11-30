using System.Text.Json.Nodes;

namespace RocketSwap.TrackerBridge;

// Tracks the local player's ranked MMR through tracker.gg and remembers, per
// playlist, the current rating plus the "+X / -Y" from your last ranked result
// in that playlist. The MMR overlay reads this via /api/my_mmr.
//
// tracker.gg is the only local MMR source (Rocket League's stats exporter gives
// no rank), so a change lands a short moment after a match ends rather than
// instantly. State survives a restart via mmr-history.json.
internal static class MmrTracker
{
    private static readonly object Gate = new();
    private static readonly string HistoryPath = Path.Combine(Program.DataDir, "mmr-history.json");
    private static readonly string[] Modes = { "1v1", "2v2", "3v3" };

    // Per-playlist current rating + rank labels.
    private static readonly Dictionary<string, int> lastMmr = new();
    private static readonly Dictionary<string, string> lastTier = new();
    private static readonly Dictionary<string, string> lastDiv = new();
    // Per-playlist last change (so switching modes shows that mode's own delta).
    private static readonly Dictionary<string, int> deltaByMode = new();
    private static readonly Dictionary<string, long> deltaAtByMode = new();   // unix seconds

    // What /api/my_mmr returns. Rebuilt each poll.
    private static JsonObject current = new() { ["ok"] = false };

    // Match-end detection so we can poll harder right after a game finishes.
    private static bool wasActive;
    private static DateTime lastMatchEnd = DateTime.MinValue;

    internal static JsonObject Current { get { lock (Gate) return (JsonObject)current.DeepClone(); } }

    internal static void Start(LocalTracker tracker) { Load(); _ = Task.Run(() => LoopAsync(tracker)); }

    private static async Task LoopAsync(LocalTracker tracker)
    {
        while (true)
        {
            try { await TickAsync(tracker.Snapshot); } catch { }
            // Sample often so a whole game can't pass inside one sleep, and poll
            // hard for a few minutes after a result when tracker.gg publishes the
            // new rating.
            bool hot = DateTime.UtcNow - lastMatchEnd < TimeSpan.FromMinutes(4);
            bool active = tracker.Snapshot.Live.Active;
            await Task.Delay(TimeSpan.FromSeconds(hot ? 4 : active ? 6 : 12));
        }
    }

    private static async Task TickAsync(Snapshot s)
    {
        if (wasActive && !s.Live.Active) lastMatchEnd = DateTime.UtcNow;
        wasActive = s.Live.Active;

        if (!s.Connected || string.IsNullOrWhiteSpace(s.Live.Name)) return;

        PlayerStat? me = s.Live.Players.FirstOrDefault(p => p.Name == s.Live.Name)
                         ?? (s.Live.Players.Length > 0 ? s.Live.Players[0] : null);
        string name = me?.Name ?? s.Live.Name;
        string primaryId = me?.PrimaryId ?? "";
        string platform = LocalWebHost.PlatformOf(primaryId);
        if (platform.Length == 0) platform = "epic";
        string id = LocalWebHost.TrackerIdOf(name, primaryId);

        // The playlist you're in decides which rating to show; when idle keep the
        // last mode we reported so the overlay doesn't blank out between games.
        string mode = ModeKey(s.Live.Playlist);
        if (mode.Length == 0) mode = current["mode"]?.GetValue<string>() ?? "2v2";

        // Redraw immediately from cache when the playlist changes; the network
        // refresh below then updates it in place.
        lock (Gate)
        {
            if ((current["mode"]?.GetValue<string>() ?? "") != mode)
                current = lastMmr.ContainsKey(mode) ? BuildCurrent(mode) : UnavailableCurrent(mode);
        }

        JsonObject ranks = await RankService.RanksNoCacheAsync(platform, id);

        lock (Gate)
        {
            long now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
            // Fold in every playlist tracker.gg returned, computing a per-mode
            // delta whenever a rating actually moved.
            foreach (string key in Modes)
            {
                if (ranks[key] is not JsonObject r) continue;
                int mmr = r["mmr"]?.GetValue<int>() ?? 0;
                if (mmr <= 0) continue;
                if (lastMmr.TryGetValue(key, out int prev) && prev != mmr)
                {
                    deltaByMode[key] = mmr - prev;
                    deltaAtByMode[key] = now;
                }
                lastMmr[key] = mmr;
                lastTier[key] = r["tier"]?.GetValue<string>() ?? "";
                lastDiv[key] = r["div"]?.GetValue<string>() ?? "";
            }

            current = lastMmr.ContainsKey(mode) ? BuildCurrent(mode) : UnavailableCurrent(mode);
            Save();
        }
    }

    // The exporter reports the playlist as "NvN" from team size; only 1v1/2v2/3v3
    // have a ranked MMR on tracker.gg.
    private static string ModeKey(string playlist) => playlist switch
    {
        "1v1" => "1v1",
        "2v2" => "2v2",
        "3v3" => "3v3",
        _ => "",
    };

    private static JsonObject BuildCurrent(string mode)
    {
        var node = new JsonObject
        {
            ["ok"] = true,
            ["mode"] = mode,
            ["mmr"] = lastMmr.GetValueOrDefault(mode, 0),
            ["tier"] = lastTier.GetValueOrDefault(mode, ""),
            ["div"] = lastDiv.GetValueOrDefault(mode, ""),
        };
        if (deltaByMode.TryGetValue(mode, out int d) && d != 0 &&
            deltaAtByMode.TryGetValue(mode, out long at) && at > 0)
        {
            node["delta"] = d;
            node["delta_at"] = at;
        }
        return node;
    }

    private static JsonObject UnavailableCurrent(string mode) => new()
    {
        ["ok"] = true,
        ["available"] = false,
        ["mode"] = mode,
        ["mmr"] = 0,
        ["tier"] = "",
        ["div"] = "",
    };

    private static void Save()
    {
        try
        {
            var byMode = new JsonObject();
            foreach (string mode in lastMmr.Keys)
                byMode[mode] = new JsonObject
                {
                    ["mmr"] = lastMmr[mode],
                    ["tier"] = lastTier.GetValueOrDefault(mode, ""),
                    ["div"] = lastDiv.GetValueOrDefault(mode, ""),
                    ["delta"] = deltaByMode.GetValueOrDefault(mode, 0),
                    ["delta_at"] = deltaAtByMode.GetValueOrDefault(mode, 0L),
                };
            File.WriteAllText(HistoryPath, new JsonObject { ["byMode"] = byMode }.ToJsonString());
        }
        catch { }
    }

    private static void Load()
    {
        try
        {
            if (!File.Exists(HistoryPath)) return;
            if (JsonNode.Parse(File.ReadAllText(HistoryPath)) is not JsonObject doc) return;
            if (doc["byMode"] is JsonObject byMode)
                foreach (var kv in byMode)
                    if (kv.Value is JsonObject d)
                    {
                        string mode = kv.Key;
                        int mmr = d["mmr"]?.GetValue<int>() ?? 0;
                        if (mmr > 0) lastMmr[mode] = mmr;
                        lastTier[mode] = d["tier"]?.GetValue<string>() ?? "";
                        lastDiv[mode] = d["div"]?.GetValue<string>() ?? "";
                        int delta = d["delta"]?.GetValue<int>() ?? 0;
                        long at = d["delta_at"]?.GetValue<long>() ?? 0;
                        if (delta != 0) deltaByMode[mode] = delta;
                        if (at > 0) deltaAtByMode[mode] = at;
                    }
            string start = lastMmr.ContainsKey("2v2") ? "2v2" : lastMmr.Keys.FirstOrDefault() ?? "";
            if (start.Length > 0) current = BuildCurrent(start);
        }
        catch { }
    }
}
