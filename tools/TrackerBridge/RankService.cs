using System.Collections.Concurrent;
using System.Diagnostics;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json.Nodes;

namespace RocketSwap.TrackerBridge;

// Fetches Rocket League ranks from tracker.gg for the web scoreboard's
// /api/player_ranks endpoint. WinHTTP/HttpClient get a 403 from tracker.gg's
// Cloudflare (TLS/HTTP fingerprint), so — exactly like the native RankProvider —
// this drives Windows' bundled curl.exe as a hidden child process with a
// browser-like request. Results are cached per identity for 15 minutes.
internal static class RankService
{
    private static readonly string Curl =
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "curl.exe");
    private static readonly TimeSpan Ttl = TimeSpan.FromMinutes(15);
    private static readonly ConcurrentDictionary<string, (DateTime At, JsonObject Ranks)> Cache = new();
    private static readonly ConcurrentDictionary<string, Task<JsonObject>> InFlight = new();

    // players param is a JSON array of { name, platform, tracker_id }.
    // Returns { playerName: { mode: { tier, div, mmr, icon_url, peak_mmr } } }.
    internal static async Task<object> PlayerRanksAsync(string? playersJson)
    {
        var result = new JsonObject();
        if (string.IsNullOrWhiteSpace(playersJson)) return result;
        JsonArray? players;
        try { players = JsonNode.Parse(playersJson) as JsonArray; } catch { players = null; }
        if (players == null) return result;

        var tasks = new List<(string Name, Task<JsonObject> Task)>();
        foreach (JsonNode? node in players)
        {
            if (node is not JsonObject p) continue;
            string name = p["name"]?.GetValue<string>() ?? "";
            if (string.IsNullOrWhiteSpace(name)) continue;
            string platform = Slug(p["platform"]?.GetValue<string>());
            string? id = p["tracker_id"]?.GetValue<string>();
            if (string.IsNullOrWhiteSpace(id)) id = name;
            tasks.Add((name, RanksForAsync(platform, id)));
        }
        foreach (var (name, task) in tasks)
        {
            try { result[name] = await task; } catch { }
        }
        return result;
    }

    // Like RanksForAsync but always hits tracker.gg (bypassing the 15-min cache),
    // then refreshes the cache so the scoreboard benefits too. Used by the MMR
    // overlay to notice a rank change promptly after a match ends.
    internal static async Task<JsonObject> RanksNoCacheAsync(string platform, string id)
    {
        string slug = Slug(platform);
        JsonObject ranks;
        try { ranks = await FetchAsync(slug, id); } catch { ranks = new JsonObject(); }
        Cache[slug + "/" + id.ToLowerInvariant()] = (DateTime.UtcNow, ranks);
        return (JsonObject)ranks.DeepClone();
    }

    private static async Task<JsonObject> RanksForAsync(string platform, string id)
    {
        string key = platform + "/" + id.ToLowerInvariant();
        if (Cache.TryGetValue(key, out var hit) && DateTime.UtcNow - hit.At < Ttl)
            return (JsonObject)hit.Ranks.DeepClone();
        JsonObject ranks = await InFlight.GetOrAdd(key, k => LoadAsync(k, platform, id));
        return (JsonObject)ranks.DeepClone();
    }

    private static async Task<JsonObject> LoadAsync(string key, string platform, string id)
    {
        JsonObject ranks;
        try { ranks = await FetchAsync(platform, id); }
        catch { ranks = new JsonObject(); }
        Cache[key] = (DateTime.UtcNow, ranks);
        InFlight.TryRemove(key, out _);
        return ranks;
    }

    private static async Task<JsonObject> FetchAsync(string platform, string id)
    {
        var ranks = new JsonObject();
        string url = $"https://api.tracker.gg/api/v2/rocket-league/standard/profile/{platform}/{Uri.EscapeDataString(id)}";
        string? body = await CurlAsync(url);
        if (string.IsNullOrEmpty(body)) return ranks;

        JsonObject? root;
        try { root = JsonNode.Parse(body) as JsonObject; } catch { return ranks; }
        if (root?["data"]?["segments"] is not JsonArray segments) return ranks;

        foreach (JsonNode? seg in segments)
        {
            if (seg is not JsonObject s || s["type"]?.GetValue<string>() != "playlist") continue;
            int playlistId = IntValue(s["attributes"]?["playlistId"]);
            string mode = playlistId switch {
                10 => "1v1", 11 => "2v2", 13 => "3v3",
                _ => ModeFor(s["metadata"]?["name"]?.GetValue<string>() ?? ""),
            };
            if (mode.Length == 0) continue;
            if (s["stats"] is not JsonObject stats) continue;

            var r = new JsonObject
            {
                ["tier"] = Str(stats["tier"]?["metadata"]?["name"]),
                ["div"] = Str(stats["division"]?["metadata"]?["name"]),
                // Proxy the rank icon through the bridge so the web UI stays
                // loopback-only (strict CSP img-src 'self'); the bridge fetches
                // it server-side, like everything else.
                ["icon_url"] = IconUrl(stats["tier"]?["metadata"]?["iconUrl"]),
                ["mmr"] = Int(stats["rating"]?["value"]),
                ["peak_mmr"] = Int(stats["peakRating"]?["value"]),
            };
            ranks[mode] = r;
        }
        return ranks;
    }

    private static async Task<string?> CurlAsync(string url)
    {
        if (!File.Exists(Curl)) return null;
        var psi = new ProcessStartInfo
        {
            FileName = Curl,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            UseShellExecute = false,
            CreateNoWindow = true,
        };
        // No --http2: Windows' Schannel curl lacks nghttp2 and errors on it.
        foreach (string a in new[]
        {
            "-sf", "--compressed", "-m", "12",
            "-H", "User-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126.0.0.0 Safari/537.36",
            "-H", "Accept: application/json, text/plain, */*",
            "-H", "Accept-Language: en-US,en;q=0.9",
            "-H", "Origin: https://rocketleague.tracker.network",
            "-H", "Referer: https://rocketleague.tracker.network/",
            url,
        }) psi.ArgumentList.Add(a);

        try
        {
            using var proc = Process.Start(psi);
            if (proc == null) return null;
            string output = await proc.StandardOutput.ReadToEndAsync();
            using var cts = new CancellationTokenSource(TimeSpan.FromSeconds(15));
            try { await proc.WaitForExitAsync(cts.Token); } catch { try { proc.Kill(true); } catch { } return null; }
            return proc.ExitCode == 0 && output.Length > 0 ? output : null;
        }
        catch { return null; }
    }

    // tracker.network platform slug. The web scoreboard already sends a slug;
    // this just normalises stray values and defaults to epic.
    private static string Slug(string? platform)
    {
        string p = (platform ?? "").ToLowerInvariant();
        return p switch
        {
            "steam" => "steam",
            "epic" => "epic",
            "psn" or "ps4" or "ps5" => "psn",
            "xbox" or "xbl" or "xboxone" => "xbl",
            _ => "epic",
        };
    }

    private static string ModeFor(string playlist) => playlist switch
    {
        "Ranked Duel 1v1" => "1v1",
        "Ranked Doubles 2v2" => "2v2",
        "Ranked Standard 3v3" => "3v3",
        _ => "",
    };

    private static JsonNode? Str(JsonNode? n) { try { return n == null ? null : JsonValue.Create(n.GetValue<string>()); } catch { return null; } }
    private static JsonNode? Int(JsonNode? n) { try { return n == null ? null : JsonValue.Create((int)Math.Round(n.GetValue<double>())); } catch { return null; } }
    private static int IntValue(JsonNode? n) { try { return n == null ? 0 : (int)Math.Round(n.GetValue<double>()); } catch { return 0; } }

    private static JsonNode? IconUrl(JsonNode? n)
    {
        try
        {
            string u = n?.GetValue<string>() ?? "";
            if (u.StartsWith("https://trackercdn.com/", StringComparison.OrdinalIgnoreCase))
                return JsonValue.Create("/rank_icon?u=" + Uri.EscapeDataString(u));
            return u.Length > 0 ? JsonValue.Create(u) : null;
        }
        catch { return null; }
    }

    // Server-side fetch + cache of a rank icon PNG from trackercdn (called by the
    // bridge's /rank_icon proxy). Host is validated by the caller.
    private static readonly ConcurrentDictionary<string, byte[]> IconCache = new();
    internal static async Task<byte[]?> IconBytesAsync(string url)
    {
        if (IconCache.TryGetValue(url, out byte[]? cached)) return cached;
        string folder = Path.Combine(Program.DataDir, "RankIcons");
        string name = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(url))) + ".png";
        string path = Path.Combine(folder, name);
        try { if (File.Exists(path)) { cached = await File.ReadAllBytesAsync(path); IconCache[url] = cached; return cached; } } catch { }
        byte[]? bytes = await CurlBytesAsync(url);
        if (bytes is { Length: > 0 }) {
            IconCache[url] = bytes;
            try { Directory.CreateDirectory(folder); await File.WriteAllBytesAsync(path, bytes); } catch { }
        }
        return bytes;
    }

    private static async Task<byte[]?> CurlBytesAsync(string url)
    {
        if (!File.Exists(Curl)) return null;
        var psi = new ProcessStartInfo
        {
            FileName = Curl, RedirectStandardOutput = true, RedirectStandardError = true,
            UseShellExecute = false, CreateNoWindow = true,
        };
        foreach (string a in new[]
        {
            "-sf", "--compressed", "-m", "12",
            "-H", "User-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126.0.0.0 Safari/537.36",
            "-H", "Referer: https://rocketleague.tracker.network/",
            url,
        }) psi.ArgumentList.Add(a);
        try
        {
            using var proc = Process.Start(psi);
            if (proc == null) return null;
            using var ms = new MemoryStream();
            Task copy = proc.StandardOutput.BaseStream.CopyToAsync(ms);
            using var cts = new CancellationTokenSource(TimeSpan.FromSeconds(15));
            try { await proc.WaitForExitAsync(cts.Token); await copy; }
            catch { try { proc.Kill(true); } catch { } return null; }
            return proc.ExitCode == 0 && ms.Length > 0 ? ms.ToArray() : null;
        }
        catch { return null; }
    }
}
