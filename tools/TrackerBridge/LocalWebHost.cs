using System.Net;
using System.Net.WebSockets;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using Microsoft.Web.WebView2.WinForms;

namespace RocketSwap.TrackerBridge;

internal static class LocalWebHost
{
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web);
    private static LocalTracker? tracker;
    // overlays.tsv is written by the native RocketSwap Overlays page now; the
    // bridge only reads it (OverlayContext). Do NOT project over it here.
    internal static void Start(LocalTracker source) { tracker = source; _ = Task.Run(RunAsync); }
    private static async Task RunAsync()
    {
        var server = new HttpListener(); server.Prefixes.Add("http://127.0.0.1:8765/");
        try { server.Start(); } catch { return; }
        while (server.IsListening) { try { _ = HandleAsync(await server.GetContextAsync()); } catch { } }
    }
    private static async Task HandleAsync(HttpListenerContext c)
    {
        try
        {
            string path = c.Request.Url?.AbsolutePath ?? "/";
            string? origin = c.Request.Headers["Origin"];
            string? secFetchSite = c.Request.Headers["Sec-Fetch-Site"];
            if (path.Equals("/rank_icon", StringComparison.OrdinalIgnoreCase))
            {
                if (!LocalRequestPolicy.AllowLocalHttp(origin, secFetchSite)) { c.Response.StatusCode = 403; c.Response.Close(); return; }
                await RankIconAsync(c);
                return;
            }
            if (path.Equals("/ws", StringComparison.OrdinalIgnoreCase) && c.Request.IsWebSocketRequest)
            {
                if (!LocalRequestPolicy.AllowWebSocket(origin)) { c.Response.StatusCode = 403; c.Response.Close(); return; }
                await SocketAsync((await c.AcceptWebSocketAsync(null)).WebSocket);
                return;
            }
            if (path.StartsWith("/api/", StringComparison.OrdinalIgnoreCase))
            {
                if (!LocalRequestPolicy.AllowLocalHttp(origin, secFetchSite)) { c.Response.StatusCode = 403; c.Response.Close(); return; }
                await ApiAsync(c, path);
                return;
            }
            string name = path switch { "/mmr_overlay" => "overlay_mmr.html", "/ballspeed_overlay" => "overlay_ballspeed.html", _ => path.TrimStart('/') };
            if (name.StartsWith("static/", StringComparison.OrdinalIgnoreCase)) name = name[7..];
            string root = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "..", "tracker-web"));
            string rootPrefix = root.EndsWith(Path.DirectorySeparatorChar) ? root : root + Path.DirectorySeparatorChar;
            string file = Path.GetFullPath(Path.Combine(root, name.Replace('/', Path.DirectorySeparatorChar)));
            if (!file.StartsWith(rootPrefix, StringComparison.OrdinalIgnoreCase) || !File.Exists(file)) { c.Response.StatusCode = 404; c.Response.Close(); return; }
            c.Response.ContentType = Path.GetExtension(file).ToLowerInvariant() switch { ".html" => "text/html; charset=utf-8", ".js" => "text/javascript; charset=utf-8", ".css" => "text/css; charset=utf-8", ".png" => "image/png", _ => "application/octet-stream" };
            c.Response.Headers["Content-Security-Policy"] = "default-src 'self' data: blob:; connect-src 'self' ws://127.0.0.1:8765; img-src 'self' data: blob:; style-src 'self' 'unsafe-inline'; script-src 'self' 'unsafe-inline'; object-src 'none'; frame-src 'none'; base-uri 'none'; form-action 'none'";
            c.Response.Headers["X-Content-Type-Options"] = "nosniff";
            c.Response.Headers["Referrer-Policy"] = "no-referrer";
            byte[] bytes = await File.ReadAllBytesAsync(file); c.Response.ContentLength64 = bytes.Length; await c.Response.OutputStream.WriteAsync(bytes); c.Response.Close();
        }
        catch { try { c.Response.StatusCode = 500; c.Response.Close(); } catch { } }
    }
    // Proxies a tracker.gg rank icon so the web UI never reaches outside 127.0.0.1.
    // Only trackercdn.com URLs are honoured; the bridge fetches + caches the PNG.
    private static async Task RankIconAsync(HttpListenerContext c)
    {
        string? u = c.Request.QueryString["u"];
        if (string.IsNullOrEmpty(u) || !u.StartsWith("https://trackercdn.com/", StringComparison.OrdinalIgnoreCase))
        { c.Response.StatusCode = 400; c.Response.Close(); return; }
        byte[]? bytes = await RankService.IconBytesAsync(u);
        if (bytes == null) { c.Response.StatusCode = 404; c.Response.Close(); return; }
        c.Response.ContentType = "image/png";
        c.Response.Headers["Cache-Control"] = "max-age=86400";
        c.Response.ContentLength64 = bytes.Length;
        await c.Response.OutputStream.WriteAsync(bytes);
        c.Response.Close();
    }

    private static async Task ApiAsync(HttpListenerContext c, string path)
    {
        string body = "";
        if (c.Request.HttpMethod == "POST")
        {
            using var reader = new StreamReader(c.Request.InputStream, c.Request.ContentEncoding ?? Encoding.UTF8);
            body = await reader.ReadToEndAsync();
        }
        object value = await RouteAsync(c, path, body, tracker!.Snapshot);
        byte[] data = Encoding.UTF8.GetBytes(value is JsonNode node ? node.ToJsonString(Json) : JsonSerializer.Serialize(value, Json));
        c.Response.ContentType = "application/json; charset=utf-8";
        c.Response.ContentLength64 = data.Length;
        await c.Response.OutputStream.WriteAsync(data);
        c.Response.Close();
    }

    private static async Task<object> RouteAsync(HttpListenerContext c, string path, string body, Snapshot s)
    {
        if (path == "/api/player_ranks")
            return await RankService.PlayerRanksAsync(c.Request.QueryString["players"]);

        if (path == "/api/streaks")
        {
            string? mode = c.Request.QueryString["mode"]; // e.g. ?mode=2v2
            var (cur, maxW, maxL) = ComputeStreaks(s.Recent, mode);
            return new { mode = string.IsNullOrWhiteSpace(mode) ? "all" : mode, current_streak = cur, max_win_streak = maxW, max_loss_streak = maxL };
        }

        object value = path switch
        {
            "/api/ping" => new { ok = true, local_only = true },
            "/api/setup_status" => new { configured = true, connected = s.Connected, port = 49123, local_only = true },
            "/api/accounts" => string.IsNullOrWhiteSpace(s.Live.Name) ? Array.Empty<object>() : new object[] { new { name = s.Live.Name, matches = s.Recent.Length, active = true } },
            "/api/match_history" => s.Recent.Select(m => new { ts=m.At.ToUnix(), time=m.At.ToString("O"), date=m.At.ToString("O"), result=m.Result, won=m.Result=="win", score=m.Score, mode=m.Playlist, goals=m.Goals, assists=m.Assists, saves=m.Saves, shots=m.Shots, touches=0, demos=0, crossbars=0, account=s.Live.Name }).ToArray(),
            "/api/period_stats" => new { wins=s.Wins, losses=s.Losses, matches_played=s.Wins+s.Losses, win_rate=s.Wins+s.Losses==0?0:Math.Round(s.Wins*100.0/(s.Wins+s.Losses),1) },
            "/api/monitors" => new object[] { new { id = 0, index = 0, name = "Primary monitor", primary = true, width = 2560, height = 1440 } },
            // Current ranked MMR for the playlist you're in + the last change,
            // maintained by MmrTracker from tracker.gg. Drives the MMR overlay.
            "/api/my_mmr" => MmrTracker.Current,
            _ => new { ok = false, local_only = true, unavailable = true }
        };
        return value;
    }

    // RL reports PrimaryId like "Epic|<uid>|0". Derive the tracker.network
    // platform slug + lookup id the way the native RankProvider does: steam
    // resolves by numeric id, everyone else by display name on epic.
    internal static string PlatformOf(string primaryId)
    {
        int bar = primaryId.IndexOf('|');
        string p = bar < 0 ? "" : primaryId[..bar].ToLowerInvariant();
        return p switch
        {
            "steam" => "steam",
            "epic" => "epic",
            "psn" or "ps4" or "ps5" => "psn",
            "xbox" or "xbl" or "xboxone" => "xbl",
            _ => p.Length > 0 ? "epic" : "",
        };
    }

    internal static string TrackerIdOf(string name, string primaryId)
    {
        int bar = primaryId.IndexOf('|');
        if (bar >= 0)
        {
            string platform = primaryId[..bar].ToLowerInvariant();
            string id = primaryId[(bar + 1)..];
            int next = id.IndexOfAny(new[] { '|', '/' });
            if (next >= 0) id = id[..next];
            if (platform == "steam" && id.Length > 0 && id.All(char.IsDigit)) return id;
        }
        return name;
    }

    private static async Task SocketAsync(WebSocket ws)
    {
        try { while (ws.State == WebSocketState.Open) { byte[] bytes=Encoding.UTF8.GetBytes(JsonSerializer.Serialize(new { type="state", data=State(tracker!.Snapshot) },Json));await ws.SendAsync(bytes,WebSocketMessageType.Text,true,CancellationToken.None);await Task.Delay(400); } } catch { } finally { try { ws.Dispose(); } catch { } }
    }
    private static JsonObject State(Snapshot s)
    { 
        var (curStreak, maxWin, maxLoss) = ComputeStreaks(s.Recent);
        var core = new
        {
            connected=s.Connected, api_connected=s.Connected, rl_running=s.Connected, current_account=s.Live.Name, player_name=s.Live.Name, app_start_ts=DateTimeOffset.Now.Subtract(s.Duration).ToUnixTimeSeconds(),
            session=new { wins=s.Wins, losses=s.Losses, matches_played=s.Wins+s.Losses, win_rate=s.Wins+s.Losses==0?0:Math.Round(s.Wins*100.0/(s.Wins+s.Losses),1), score=0, avg_score=0.0, goals=s.Goals, assists=s.Assists, saves=s.Saves, shots=s.Shots, touches=0, demos=0, crossbars=0, mvps=0, current_streak=curStreak, max_win_streak=maxWin, max_loss_streak=maxLoss },
            match=new { active=s.Live.Active, status=s.Live.Active?"in progress":"waiting", blue_score=s.Live.Blue, orange_score=s.Live.Orange, time_seconds=s.Live.Time, overtime=s.Live.Overtime, my_team=s.Live.Team, arena="", ball_speed=s.Live.BallSpeed, mode=s.Live.Playlist },
            scoreboard=s.Live.Players.Select(p=>new { name=p.Name,team=p.Team,score=p.Score,goals=p.Goals,assists=p.Assists,saves=p.Saves,shots=p.Shots,touches=p.Touches,crossbars=0,demos=p.Demos,primary_id=p.PrimaryId,platform=PlatformOf(p.PrimaryId),tracker_id=TrackerIdOf(p.Name,p.PrimaryId),is_me=p.Name==s.Live.Name }).ToArray(), log=Array.Empty<object>(), current_players=s.Live.Players.Select(p=>p.Name).ToArray(), api_port=49123, web_port=8765, speed_unit="km/h", local_only=true,
        };
        return JsonSerializer.SerializeToNode(core, Json)!.AsObject();
    }

    private static bool MatchesPlaylist(MatchRow m, string? playlist) =>
        string.IsNullOrWhiteSpace(playlist) || m.Playlist.Equals(playlist, StringComparison.OrdinalIgnoreCase);

    private static (int current, int maxWin, int maxLoss) ComputeStreaks(MatchRow[] recent, string? playlist = null)
    {
        if (recent.Length == 0) return (0, 0, 0);

        // 1. Current streak: recent[0] is the newest match.
        // Stop as soon as a matching game has a different result.
        int current = 0;
        string? first = null;
        foreach (MatchRow m in recent)
        {
            if (!MatchesPlaylist(m, playlist)) continue;

            if (first == null)
            {
                first = m.Result;
                if (first != "win" && first != "loss") break;
            }

            if (m.Result != first) break;
            current += (first == "win") ? 1 : -1; // +3 = 3 win streak, -2 = 2 loss streak
        }

        // 2. Best win streak & longest loss streak across recent history.
        int winRun = 0, lossRun = 0, maxWin = 0, maxLoss = 0;
        foreach (MatchRow m in recent)
        {
            if (!MatchesPlaylist(m, playlist)) continue;

            if (m.Result == "win")
            {
                winRun++;
                lossRun = 0;
                maxWin = Math.Max(maxWin, winRun);
            }
            else if (m.Result == "loss")
            {
                lossRun++;
                winRun = 0;
                maxLoss = Math.Max(maxLoss, lossRun);
            }
            else
            {
                winRun = 0;
                lossRun = 0;
            }
        }

        return (current, maxWin, maxLoss);
    }
    private static long ToUnix(this DateTime value)=>new DateTimeOffset(value).ToUnixTimeSeconds();
}

internal sealed class DashboardForm : Form
{
    private readonly WebView2 web = new() { Dock = DockStyle.Fill };
    internal DashboardForm()
    {
        Text="RocketSwap Tracker";StartPosition=FormStartPosition.CenterScreen;MinimumSize=new Size(1120,720);Size=new Size(1480,900);BackColor=Color.FromArgb(18,18,20);Controls.Add(web);Shown+=async(_,_)=>{try{await web.EnsureCoreWebView2Async();web.CoreWebView2.Settings.AreDevToolsEnabled=false;web.CoreWebView2.Settings.AreDefaultContextMenusEnabled=false;WebViewSafety.LockToLoopback(web);web.CoreWebView2.WebMessageReceived+=(_,e)=>RocketSwap.PublicErrors.Report("Tracker");await web.CoreWebView2.AddScriptToExecuteOnDocumentCreatedAsync("window.addEventListener('error',e=>chrome.webview.postMessage('JS '+e.message+' @ '+e.filename+':'+e.lineno));window.addEventListener('unhandledrejection',e=>chrome.webview.postMessage('PROMISE '+String(e.reason))); ");web.Source=new Uri("http://127.0.0.1:8765/");}catch(Exception ex){RocketSwap.PublicErrors.Report("Tracker");}};
    }
}

internal static class WebViewSafety
{
    internal static void LockToLoopback(WebView2 web)
    {
        web.CoreWebView2.AddWebResourceRequestedFilter("*", Microsoft.Web.WebView2.Core.CoreWebView2WebResourceContext.All);
        web.CoreWebView2.WebResourceRequested += (_, e) => { if (!IsAllowed(e.Request.Uri)) e.Response=web.CoreWebView2.Environment.CreateWebResourceResponse(Stream.Null,403,"Blocked by RocketSwap local-only policy","Content-Type: text/plain"); };
        web.CoreWebView2.NewWindowRequested += (_, e) => { e.Handled=true; };
        web.CoreWebView2.NavigationStarting += (_, e) => { if (!IsAllowed(e.Uri)) e.Cancel=true; };
    }

    private static bool IsAllowed(string value)
    {
        if (!Uri.TryCreate(value, UriKind.Absolute, out var uri)) return false;
        if (uri.Scheme is "data" or "blob" or "about") return true;
        return uri.Scheme is "http" or "https" &&
               (uri.Host.Equals("127.0.0.1", StringComparison.OrdinalIgnoreCase) ||
                uri.Host.Equals("localhost", StringComparison.OrdinalIgnoreCase));
    }
}
