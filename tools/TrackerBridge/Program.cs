using System.Net.Sockets;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using Microsoft.Web.WebView2.WinForms;

namespace RocketSwap.TrackerBridge;

internal static class Program
{
    internal static readonly string DataDir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "RocketSwapRS");
    internal static readonly string StatePath = Path.Combine(DataDir, "tracker.tsv");
    internal static readonly string OverlayPath = Path.Combine(DataDir, "overlays.tsv");
    [STAThread] private static void Main()
    {
        using var mutex = new Mutex(true, "Local\\RocketSwap.TrackerBridge", out bool first); if (!first) return;
        Directory.CreateDirectory(DataDir); ConfigureStatsApi(); var tracker = new LocalTracker(); _ = Task.Run(tracker.RunAsync); LocalWebHost.Start(tracker); MmrTracker.Start(tracker);
        ApplicationConfiguration.Initialize(); Application.Run(new OverlayContext(tracker));
    }
    private static void ConfigureStatsApi()
    {
        string path = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments), "My Games", "Rocket League", "TAGame", "Config", "TAStatsAPI.ini");
        try { Directory.CreateDirectory(Path.GetDirectoryName(path)!); var lines = File.Exists(path) ? File.ReadAllLines(path).ToList() : new List<string>();
            const string section = "[TAGame.MatchStatsExporter_TA]"; int start=lines.FindIndex(x=>x.Trim().Equals(section,StringComparison.OrdinalIgnoreCase));
            if(start<0){if(lines.Count>0&&lines[^1].Length>0)lines.Add("");lines.Add(section);start=lines.Count-1;}
            int end=lines.FindIndex(start+1,x=>x.TrimStart().StartsWith("["));if(end<0)end=lines.Count;
            Set(lines,start,end,"Port","49123");end=NextSection(lines,start);Set(lines,start,end,"WebPort","49124");end=NextSection(lines,start);Set(lines,start,end,"PacketSendRate","15");
            File.WriteAllLines(path, lines, new UTF8Encoding(false)); } catch { }
    }
    private static int NextSection(List<string> lines,int start){int end=lines.FindIndex(start+1,x=>x.TrimStart().StartsWith("["));return end<0?lines.Count:end;}
    private static void Set(List<string> lines,int start,int end,string key,string value){int i=lines.FindIndex(start+1,Math.Max(0,end-start-1),x=>x.TrimStart().StartsWith(key+"=",StringComparison.OrdinalIgnoreCase));if(i>=0)lines[i]=key+"="+value;else lines.Insert(end,key+"="+value);}
}

internal sealed class LocalTracker
{
    private readonly object gate = new(); private DateTime started = DateTime.Now; private readonly List<MatchRow> recent = new();
    private MatchLive live = new(); private int wins, losses, goals, assists, saves, shots; private bool connected; private DateTime lastFinalized=DateTime.MinValue;
    internal Snapshot Snapshot { get { lock (gate) return new(wins, losses, goals, assists, saves, shots, DateTime.Now - started, live.Clone(), recent.ToArray(), connected); } }
    // Reset the running session totals (wins/losses/goals/… and elapsed time)
    // from now, without touching recorded match history. Backs /api/clear_session.
    internal void ClearSession() { lock (gate) { wins = losses = goals = assists = saves = shots = 0; started = DateTime.Now; Save(); } }
    // Clear recorded match history. Backs /api/clear_history.
    internal void ClearHistory() { lock (gate) { recent.Clear(); Save(); } }
    internal async Task RunAsync() { Load(); while (true) { try { await ReceiveAsync(); } catch { lock (gate) { connected = false; Save(); } } await Task.Delay(1500); } }
    private async Task ReceiveAsync()
    {
        using var tcp = new TcpClient { NoDelay = true }; await tcp.ConnectAsync("127.0.0.1", 49123); lock (gate) { connected = true; Save(); }
        using NetworkStream stream = tcp.GetStream(); byte[] bytes = new byte[16384]; var pending = new List<byte>();
        while (true) { int n = await stream.ReadAsync(bytes); if (n == 0) return; pending.AddRange(new ArraySegment<byte>(bytes, 0, n)); Drain(pending); }
    }
    private void Drain(List<byte> pending)
    {
        while (true)
        {
            int start = 0;
            while (start < pending.Count && pending[start] is (byte)' ' or (byte)'\t' or (byte)'\r' or (byte)'\n') start++;
            if (start > 0) pending.RemoveRange(0, start);
            if (pending.Count == 0) return;
            int consumed;
            try { consumed = Measure(CollectionsMarshal.AsSpan(pending)); } catch (JsonException) { return; }
            string json = Encoding.UTF8.GetString(CollectionsMarshal.AsSpan(pending)[..consumed]);
            pending.RemoveRange(0, consumed);
            Process(json);
        }
    }
    private static int Measure(ReadOnlySpan<byte> data)
    {
        var reader = new Utf8JsonReader(data, false, default); int depth = 0; while (reader.Read()) { if (reader.TokenType is JsonTokenType.StartObject or JsonTokenType.StartArray) depth++; else if (reader.TokenType is JsonTokenType.EndObject or JsonTokenType.EndArray && --depth == 0) return (int)reader.BytesConsumed; } throw new JsonException("Incomplete packet");
    }
    private void Process(string json)
    {
        try { JsonObject root = JsonNode.Parse(json)?.AsObject() ?? new(); string ev = Text(root, "Event"); JsonNode? raw = root["Data"];
            JsonObject data = raw is JsonObject obj ? obj : JsonNode.Parse(raw?.GetValue<string>() ?? "{}")?.AsObject() ?? new();
            lock (gate) { if (ev == "MatchCreated") live = new MatchLive { Active = true }; else if (ev == "UpdateState") Update(data); else if (ev is "MatchEnded" or "MatchDestroyed") FinalizeMatch(data); Save(); } } catch { }
    }
    private void Update(JsonObject data)
    {
        if(DateTime.Now-lastFinalized<TimeSpan.FromSeconds(10))return;
        JsonObject game = data["Game"] as JsonObject ?? new(); JsonArray players = data["Players"] as JsonArray ?? new(); if (game["Teams"] is not JsonArray teams || teams.Count < 2) return;
        live.Active = true; live.Time = Number(game, "TimeSeconds"); live.Overtime = Flag(game, "bOvertime"); live.BallSpeed = Decimal(game["Ball"] as JsonObject, "Speed");
        foreach (JsonNode? n in teams) if (n is JsonObject team) { int number = Number(team, "TeamNum"), score = Number(team, "Score"); if (number == 0) live.Blue = score; else if (number == 1) live.Orange = score; }
        // Detect goals from the combined score so the scoreboard can update after a goal.
        int scoreTotal = live.Blue + live.Orange; if (live.ScoreTotal >= 0 && scoreTotal > live.ScoreTotal) live.LastGoal = DateTime.Now; live.ScoreTotal = scoreTotal;
        string target = Text(game["Target"] as JsonObject, "Name"); JsonObject? me = players.OfType<JsonObject>().FirstOrDefault(p => Flag(p, "bLocalPlayer") || Flag(p, "IsLocalPlayer") || (!string.IsNullOrEmpty(target) && Text(p, "Name") == target)); me ??= players.OfType<JsonObject>().FirstOrDefault();
        if (me != null) { live.Name = Text(me, "Name"); live.Team = Number(me, "TeamNum"); live.Goals = Number(me, "Goals"); live.Assists = Number(me, "Assists"); live.Saves = Number(me, "Saves"); live.Shots = Number(me, "Shots"); }
        live.Players = players.OfType<JsonObject>().Select(p => new PlayerStat(Text(p,"Name"),Number(p,"TeamNum"),Number(p,"Score"),Number(p,"Goals"),Number(p,"Assists"),Number(p,"Saves"),Number(p,"Shots"),Number(p,"Touches"),Number(p,"Demolitions")+Number(p,"Demos"),Text(p,"PrimaryId"))).ToArray();
        string detected = DetectPlaylist(game);
        if (detected.Length == 0) {
            int blue = players.OfType<JsonObject>().Count(p => Number(p,"TeamNum") == 0), orange = players.OfType<JsonObject>().Count(p => Number(p,"TeamNum") == 1);
            int perTeam = Math.Max(blue, orange);
            // A one-player exporter snapshot is incomplete, not proof of 1v1.
            if (players.Count > 1 && perTeam is >= 1 and <= 3) detected = perTeam + "v" + perTeam;
        }
        if (detected.Length > 0) live.Playlist = detected;
    }
    private static string DetectPlaylist(JsonNode? node)
    {
        if (node is JsonObject obj) foreach (var kv in obj) {
            string key=kv.Key.ToLowerInvariant(), value=kv.Value?.ToString().ToLowerInvariant()??"";
            // The official Stats API sends Game.PlaylistId as an integer. Use it
            // before any text/roster heuristic so partially populated snapshots
            // can never leave the overlay on the previous playlist.
            if (key == "playlistid" && int.TryParse(value, out int playlistId))
                return playlistId switch { 10 => "1v1", 11 => "2v2", 13 => "3v3", _ => "" };
            if (key.Contains("playlist")||key.Contains("game_mode")||key.Contains("gamemode")||key.Contains("mode")) {
                if (value.Contains("1v1")||value.Contains("duel")) return "1v1";
                if (value.Contains("2v2")||value.Contains("double")) return "2v2";
                if (value.Contains("3v3")||value.Contains("standard")) return "3v3";
            }
            if ((key.Contains("teamsize")||key.Contains("team_size"))&&int.TryParse(value,out int team)&&team is >=1 and <=3) return team+"v"+team;
            if (key.Contains("maxplayers")&&int.TryParse(value,out int max)&&max is 2 or 4 or 6) return (max/2)+"v"+(max/2);
            string nested=DetectPlaylist(kv.Value);if(nested.Length>0)return nested;
        } else if(node is JsonArray arr) foreach(JsonNode? child in arr){string nested=DetectPlaylist(child);if(nested.Length>0)return nested;}
        return "";
    }
    private void FinalizeMatch(JsonObject data)
    {
        if (!live.Active||DateTime.Now-lastFinalized<TimeSpan.FromSeconds(10)){live.Active=false;return;} int winner = data["WinnerTeamNum"]?.GetValue<int>() ?? (live.Blue == live.Orange ? -1 : live.Blue > live.Orange ? 0 : 1); string result = winner < 0 ? "draw" : winner == live.Team ? "win" : "loss";
        if (result == "win") wins++; else if (result == "loss") losses++; goals += live.Goals; assists += live.Assists; saves += live.Saves; shots += live.Shots;
        recent.Insert(0, new(live.Playlist, result, $"{live.Blue} - {live.Orange}", live.Goals, live.Assists, live.Saves, live.Shots, DateTime.Now)); if (recent.Count > 50) recent.RemoveRange(50, recent.Count - 50); live.Active = false;lastFinalized=DateTime.Now;
    }
    private void Save()
    {
        string tmp = Program.StatePath + ".tmp"; var b = new StringBuilder(); b.AppendLine(string.Join('\t', "S", wins, losses, goals, assists, saves, shots, (int)(DateTime.Now - started).TotalSeconds, connected ? 1 : 0));
        b.AppendLine(string.Join('\t', "L", live.Active ? 1 : 0, Clean(live.Playlist), live.Blue, live.Orange, live.Time, live.Overtime ? 1 : 0, live.BallSpeed.ToString("F1", System.Globalization.CultureInfo.InvariantCulture), Clean(live.Name), live.Team));
        foreach(var p in live.Players) b.AppendLine(string.Join('\t', "P", Clean(p.Name), p.Team, p.Score, p.Goals, p.Assists, p.Saves, p.Shots, p.Touches, p.Demos, p.Name==live.Name?1:0, Clean(p.PrimaryId)));
        foreach (var m in recent) b.AppendLine(string.Join('\t', "M", Clean(m.Playlist), m.Result, m.Score, m.Goals, m.Assists, m.Saves, m.Shots, m.At.ToString("O"))); File.WriteAllText(tmp, b.ToString(), new UTF8Encoding(false)); File.Move(tmp, Program.StatePath, true);
    }
    private void Load() { try { foreach (string line in File.ReadLines(Program.StatePath)) { string[] f = line.Split('\t'); if (f.Length >= 9 && f[0] == "M") {var row=new MatchRow(f[1],f[2],f[3],N(f[4]),N(f[5]),N(f[6]),N(f[7]),DateTime.TryParse(f[8],out var at)?at:DateTime.Now);if(recent.Any(x=>x.Playlist==row.Playlist&&x.Result==row.Result&&x.Score==row.Score&&x.Goals==row.Goals&&x.Assists==row.Assists&&x.Saves==row.Saves&&x.Shots==row.Shots&&Math.Abs((x.At-row.At).TotalSeconds)<15))continue;recent.Add(row);} } wins=recent.Count(x=>x.Result=="win");losses=recent.Count(x=>x.Result=="loss");goals=recent.Sum(x=>x.Goals);assists=recent.Sum(x=>x.Assists);saves=recent.Sum(x=>x.Saves);shots=recent.Sum(x=>x.Shots); } catch { } }
    private static int N(string s)=>int.TryParse(s,out int n)?n:0; private static string Clean(string s)=>s.Replace('\t',' ').Replace('\r',' ').Replace('\n',' '); private static string Text(JsonObject? o,string k)=>o?[k]?.ToString()??""; private static int Number(JsonObject? o,string k)=>int.TryParse(o?[k]?.ToString(),out int v)?v:0; private static double Decimal(JsonObject? o,string k)=>double.TryParse(o?[k]?.ToString(),System.Globalization.NumberStyles.Any,System.Globalization.CultureInfo.InvariantCulture,out double v)?v:0; private static bool Flag(JsonObject? o,string k)=>bool.TryParse(o?[k]?.ToString(),out bool v)&&v;
}

internal sealed class OverlayContext : ApplicationContext
{
    private readonly LocalTracker tracker; private readonly System.Windows.Forms.Timer timer = new(){Interval=100}; private readonly Dictionary<string,OverlayForm> forms=new();
    internal OverlayContext(LocalTracker tracker){this.tracker=tracker;timer.Tick+=(_,_)=>Sync();timer.Start();Sync();}
    private void Sync(){var wanted=new Dictionary<string,string[]>();try{foreach(string line in File.ReadLines(Program.OverlayPath)){var f=line.Split('\t');if(f.Length>=6&&f[1]=="1")wanted[f[0]]=f;}}catch{}
        foreach(string key in forms.Keys.Except(wanted.Keys).ToArray()){forms[key].Close();forms.Remove(key);} foreach((string key,string[] cfg)in wanted){if(!forms.TryGetValue(key,out var form)){form=new OverlayForm(key,tracker);forms[key]=form;}form.Apply(cfg);if(NativeGame.IsForeground())form.ShowOverGame();else form.Hide();form.Invalidate();}}
}
internal sealed class OverlayForm : Form
{
    [StructLayout(LayoutKind.Sequential)] private struct Margins { public int L, T, R, B; }
    [DllImport("dwmapi.dll")] private static extern int DwmExtendFrameIntoClientArea(IntPtr hwnd, ref Margins m);
    private static readonly IntPtr HwndTopmost = new(-1);
    [DllImport("user32.dll",SetLastError=true)] private static extern bool SetWindowPos(IntPtr hWnd,IntPtr after,int x,int y,int cx,int cy,uint flags);

    private readonly string kind;
    // Controller background fully transparent (ARGB 0,0,0,0) so the HTML's own
    // transparency shows through — matches RocketSwap's OverlayWindow.
    private readonly WebView2 web = new() { Dock = DockStyle.Fill, DefaultBackgroundColor = Color.FromArgb(0, 0, 0, 0) };
    private bool loaded;
    private double opacity = 0.9;

    // The overlay's intrinsic size at scale 1.0, before the user's scale slider.
    private Size BaseSize() => kind switch
    {
        "Ball Speed" => new Size(160, 70),
        _ => new Size(304, 84),   // MMR Tracker
    };
    // The HTML page each overlay loads.
    private string Route() => kind switch
    {
        "Ball Speed" => "ballspeed_overlay",
        _ => "mmr_overlay",
    };
    internal OverlayForm(string kind, LocalTracker tracker)
    {
        this.kind = kind; FormBorderStyle = FormBorderStyle.None; ShowInTaskbar = false; TopMost = true;
        BackColor = Color.Black; Controls.Add(web);
        Shown += async (_, _) => { if (loaded) return; loaded = true; await web.EnsureCoreWebView2Async(); web.CoreWebView2.Settings.AreDevToolsEnabled = false; web.CoreWebView2.Settings.AreDefaultContextMenusEnabled = false; WebViewSafety.LockToLoopback(web); web.Source = new Uri($"http://127.0.0.1:8765/{Route()}?o={opacity.ToString(System.Globalization.CultureInfo.InvariantCulture)}"); };
    }
    // "Sheet of glass": extend the DWM frame across the entire client area. With a
    // black form background + transparent WebView2, this is what actually makes the
    // overlay composite over Rocket League (TransparencyKey does NOT work with
    // WebView2's DirectComposition surface, which is why it painted nothing before).
    protected override void OnHandleCreated(EventArgs e)
    {
        base.OnHandleCreated(e);
        var m = new Margins { L = -1, T = -1, R = -1, B = -1 }; DwmExtendFrameIntoClientArea(Handle, ref m);
    }
    protected override void OnPaintBackground(PaintEventArgs e) { e.Graphics.Clear(Color.Black); }
    protected override bool ShowWithoutActivation => true;
    internal void ShowOverGame()
    {
        if (!Visible) Show();
        SetWindowPos(Handle,HwndTopmost,Left,Top,Width,Height,0x0010|0x0040);
    }
    // WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT (click-through) | WS_EX_NOACTIVATE.
    protected override CreateParams CreateParams { get { var cp = base.CreateParams; cp.ExStyle |= 0x80 | 0x20 | 0x8000000; return cp; } }
    // Row: name \t enabled \t opacity(0-1) \t scale \t posX(0-1) \t posY(0-1).
    // posX/posY are the overlay's normalised top-left: 0 pins it to the left/top
    // working-area edge, 1 to the right/bottom edge (set by dragging in the app).
    internal void Apply(string[] c)
    {
        var ns = System.Globalization.NumberStyles.Any;
        var ci = System.Globalization.CultureInfo.InvariantCulture;
        double op = c.Length > 2 && double.TryParse(c[2], ns, ci, out double o) ? o : 0.9;
        double sc = c.Length > 3 && double.TryParse(c[3], ns, ci, out double s) ? s : 1.0;
        double px = c.Length > 4 && double.TryParse(c[4], ns, ci, out double x) ? x : 0.0;
        double py = c.Length > 5 && double.TryParse(c[5], ns, ci, out double y) ? y : 0.0;
        op = Math.Clamp(op, 0.2, 1.0); sc = Math.Clamp(sc, 0.6, 1.8);
        px = Math.Clamp(px, 0.0, 1.0); py = Math.Clamp(py, 0.0, 1.0);

        Size b = BaseSize();
        Size = new Size((int)Math.Round(b.Width * sc), (int)Math.Round(b.Height * sc));

        // Opacity is applied inside the page (see __setOpacity) — a Form.Opacity < 1
        // turns this into a layered window, which breaks the DWM "sheet of glass"
        // the overlay composites through.
        Rectangle wa = Screen.PrimaryScreen!.WorkingArea;
        Left = wa.Left + (int)Math.Round((wa.Width - Width) * px);
        Top = wa.Top + (int)Math.Round((wa.Height - Height) * py);

        if (Math.Abs(op - opacity) > 0.001) { opacity = op; PushOpacity(); }
    }
    // Live-update the page's opacity without reloading (which would flicker and
    // drop the /ws feed). The page defines window.__setOpacity.
    private void PushOpacity()
    {
        if (!loaded) return;
        try { _ = web.ExecuteScriptAsync($"window.__setOpacity&&window.__setOpacity({opacity.ToString(System.Globalization.CultureInfo.InvariantCulture)})"); } catch { }
    }
}

internal static class NativeGame
{
    [StructLayout(LayoutKind.Sequential)] internal struct Rect { internal int Left,Top,Right,Bottom; }
    [StructLayout(LayoutKind.Sequential)] private struct Gamepad { internal ushort Buttons; internal byte LT,RT; internal short LX,LY,RX,RY; }
    [StructLayout(LayoutKind.Sequential)] private struct XState { internal uint Packet; internal Gamepad Pad; }
    [DllImport("user32.dll")] private static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] private static extern bool GetWindowRect(IntPtr h, out Rect rect);
    [DllImport("user32.dll")] private static extern short GetAsyncKeyState(int key);
    [DllImport("xinput1_4.dll", EntryPoint="XInputGetState")] private static extern uint XInputGetState(uint index, out XState state);
    internal static bool TryWindow(out Rect rect)
    {
        rect=default;IntPtr h=GetForegroundWindow();if(h==IntPtr.Zero)return false;GetWindowThreadProcessId(h,out uint pid);
        try{using var process=Process.GetProcessById((int)pid);if(!process.ProcessName.Equals("RocketLeague",StringComparison.OrdinalIgnoreCase))return false;}catch{return false;}
        return GetWindowRect(h,out rect)&&rect.Right>rect.Left&&rect.Bottom>rect.Top;
    }
    internal static bool IsForeground()=>TryWindow(out _);
    internal static bool ScoreboardHeld()
    {
        if((GetAsyncKeyState(0x09)&0x8000)!=0)return true; // Tab
        // Windows gamepad virtual keys cover GameInput/PS controllers that
        // are not exposed through XInput. View, Menu, L3, LB and RB are the
        // common Rocket League scoreboard bindings.
        foreach(int key in new[]{0xC8,0xCF,0xD1,0xD4,0xD5})if((GetAsyncKeyState(key)&0x8000)!=0)return true;
        try{for(uint i=0;i<4;i++)if(XInputGetState(i,out XState s)==0&&(s.Pad.Buttons&(0x0010|0x0020|0x0040|0x0100|0x0200))!=0)return true;}catch(DllNotFoundException){}catch(EntryPointNotFoundException){}
        return false;
    }
}

#if false // Custom profile-picture overlays removed.
internal sealed class PfpOverlayForm : Form
{
    private static readonly IntPtr HwndTopmost=new(-1);
    private const uint SwpNoSize=0x0001,SwpNoMove=0x0002,SwpNoActivate=0x0010,SwpShowWindow=0x0040;
    [DllImport("user32.dll",SetLastError=true)]private static extern bool SetWindowPos(IntPtr hWnd,IntPtr hWndInsertAfter,int x,int y,int cx,int cy,uint flags);
    private readonly PictureBox picture=new(){Dock=DockStyle.Fill,SizeMode=PictureBoxSizeMode.StretchImage,BackColor=Color.Magenta};
    private string loadedImage="",lastState="";
    internal PfpOverlayForm(){FormBorderStyle=FormBorderStyle.None;ShowInTaskbar=false;TopMost=true;BackColor=Color.Magenta;TransparencyKey=Color.Magenta;Controls.Add(picture);}
    protected override bool ShowWithoutActivation=>true;
    protected override CreateParams CreateParams{get{var cp=base.CreateParams;cp.ExStyle|=0x80|0x20|0x08000000;return cp;}}
    internal void Sync(Snapshot snapshot)
    {
        // Show while the scoreboard button is held, or automatically in the window
        // after a goal (3.5s delay, ~11s visible) when RL surfaces the scoreboard.
        double sinceGoal=(DateTime.Now-snapshot.Live.LastGoal).TotalSeconds; bool afterGoal=sinceGoal>=3.5&&sinceGoal<14.5;
        if(!TryConfig(out string account,out string image,out double uiScale)){State("disabled-or-invalid-config");Hide();return;}
        if(!snapshot.Live.Active){State("waiting-for-active-match");Hide();return;}
        if(!NativeGame.TryWindow(out var game)){State("waiting-for-rocket-league-focus");Hide();return;}
        if(!(NativeGame.ScoreboardHeld()||afterGoal)){State("waiting-for-scoreboard-button");Hide();return;}
        PlayerStat? target=snapshot.Live.Players.FirstOrDefault(p=>Matches(p,account,snapshot.Live.Name));if(target==null){State("account-not-found: "+account);Hide();return;}
        var blue=snapshot.Live.Players.Where(p=>p.Team==0).OrderByDescending(p=>p.Score).ToArray();var orange=snapshot.Live.Players.Where(p=>p.Team==1).OrderByDescending(p=>p.Score).ToArray();var team=target.Team==0?blue:orange;int row=Array.IndexOf(team,target);if(row<0){Hide();return;}int teamSize=Math.Clamp(Math.Max(blue.Length,orange.Length),1,4);
        if(!LoadImage(image)){State("image-load-failed: "+image);Hide();return;}var bounds=Slot(game,uiScale,teamSize,target.Team,row);Bounds=bounds;if(!Visible)Show();SetWindowPos(Handle,HwndTopmost,0,0,0,0,SwpNoMove|SwpNoSize|SwpNoActivate|SwpShowWindow);Invalidate(true);State($"visible: {bounds.X},{bounds.Y} {bounds.Width}x{bounds.Height}");
    }
    private void State(string value) { if(value==lastState)return;lastState=value;RocketSwap.PublicErrors.FromStatus("Tracker",value); }
    private static bool Matches(PlayerStat p,string account,string localName)
    {
        if(account.Equals("local",StringComparison.OrdinalIgnoreCase))return p.Name==localName;
        string id=p.PrimaryId;
        if(string.IsNullOrWhiteSpace(id)||string.IsNullOrWhiteSpace(account))return false;
        if(id.Equals(account,StringComparison.OrdinalIgnoreCase))return true;
        // Rocket League reports ids like "Epic|<uid>/0"; accept a match on the bare
        // uid regardless of the platform prefix or the splitscreen "/N" suffix, so a
        // user-typed account id still lines up. Mirrors LocalWebHost.AvatarUrl.
        if(account.Length>=4&&id.Contains(account,StringComparison.OrdinalIgnoreCase))return true;
        return id.Split('|','/').Any(part=>part.Equals(account,StringComparison.OrdinalIgnoreCase));
    }
    private bool LoadImage(string path)
    {
        if(path==loadedImage&&picture.Image!=null)return true;
        try{using var source=Image.FromFile(path);var next=new Bitmap(source);var old=picture.Image;picture.Image=next;old?.Dispose();loadedImage=path;return true;}catch{return false;}
    }
    private static bool TryConfig(out string account,out string image,out double scale)
    {
        account=image="";scale=.75;try{string[]f=File.ReadAllText(Path.Combine(Program.DataDir,"CustomPfps","config.tsv")).Split('\t');if(f.Length<3||f[0]!="1"||!File.Exists(f[2]))return false;account=string.IsNullOrWhiteSpace(f[1])?"local":f[1];image=f[2];if(f.Length>=4&&double.TryParse(f[3],System.Globalization.NumberStyles.Any,System.Globalization.CultureInfo.InvariantCulture,out double parsed))scale=Math.Clamp(parsed,.5,1.0);return true;}catch{return false;}
    }
    // Exact scoreboard calibration ported from xplodingeggo/rl-profiles-linux.
    // Reference resolution is 2560x1440 at Rocket League UI scale 0.75.
    private static Rectangle Slot(NativeGame.Rect game,double scale,int teamSize,int team,int row)
    {
        double x=-756.0*scale+1281.0;double refY=teamSize switch{4=>team==0?428:756,3=>team==0?490:754,2=>team==0?553:756,_=>team==0?617:761};double yDelta=(4*scale*scale-179*scale+685)-(4*.75*.75-179*.75+685);double rowHeight=88*scale*scale-86*scale+72;double size=64*scale;double y=refY+yDelta+row*rowHeight;double sx=(game.Right-game.Left)/2560.0,sy=(game.Bottom-game.Top)/1440.0;return new Rectangle(game.Left+(int)Math.Ceiling(x*sx),game.Top+(int)Math.Ceiling(y*sy),Math.Max(1,(int)Math.Ceiling(size*sx)),Math.Max(1,(int)Math.Ceiling(size*sy)));
    }
}
#endif
internal sealed class MatchLive{internal bool Active,Overtime;internal string Name="",Playlist="Match";internal int Team,Blue,Orange,Time,Goals,Assists,Saves,Shots;internal double BallSpeed;internal DateTime LastGoal=DateTime.MinValue;internal int ScoreTotal=-1;internal PlayerStat[] Players=Array.Empty<PlayerStat>();internal MatchLive Clone(){var c=(MatchLive)MemberwiseClone();c.Players=Players.ToArray();return c;}}
internal sealed record PlayerStat(string Name,int Team,int Score,int Goals,int Assists,int Saves,int Shots,int Touches,int Demos,string PrimaryId);
internal sealed record MatchRow(string Playlist,string Result,string Score,int Goals,int Assists,int Saves,int Shots,DateTime At);
internal sealed record Snapshot(int Wins,int Losses,int Goals,int Assists,int Saves,int Shots,TimeSpan Duration,MatchLive Live,MatchRow[] Recent,bool Connected);
