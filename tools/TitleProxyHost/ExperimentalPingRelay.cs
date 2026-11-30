using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;
using Org.BouncyCastle.Crypto.Digests;

namespace Rocket_Swap;

// Explicitly armed private-match experiment. A reservation is redirected only
// after its localhost socket is bound. Off keeps forwarding the current match.
internal sealed class ExperimentalPingRelay : IDisposable
{
    private static readonly string DefaultRoot = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "RocketSwapRS", "PingControl");
    private readonly string root;
    private readonly bool allowLoopbackRemote;
    private readonly object gate = new();
    private readonly Dictionary<string, Session> sessions = new();
    private readonly CancellationTokenSource stop = new();
    private readonly Task settingsLoop;
    private volatile Settings settings = new(false, 0, 0);
    private readonly Func<int> gameProcessId;
    private int previousGameProcessId;
    private string? pendingStatus;
    private long recoverableErrors;
    private sealed record Settings(bool Enabled, int Minimum, int Maximum);

    private static string SessionKeyId(byte[] key)
    {
        var digest = new Sha256Digest();
        digest.BlockUpdate(key, 0, key.Length);
        byte[] hash = new byte[digest.GetDigestSize()];
        digest.DoFinal(hash, 0);
        return Convert.ToHexString(hash);
    }

    internal ExperimentalPingRelay(Func<int>? gameProcessId = null, string? settingsRoot = null, bool allowLoopbackRemote = false)
    {
        this.gameProcessId = gameProcessId ?? CurrentGameProcessId;
        root = settingsRoot ?? DefaultRoot;
        this.allowLoopbackRemote = allowLoopbackRemote;
        RefreshSettings();
        settingsLoop = Task.Run(ReadSettingsAsync);
    }

    private static int CurrentGameProcessId()
    {
        var processes = System.Diagnostics.Process.GetProcessesByName("RocketLeague");
        try { return processes.FirstOrDefault()?.Id ?? 0; }
        finally { foreach (var process in processes) process.Dispose(); }
    }

    private void RefreshGameSession()
    {
        int current;
        try { current = gameProcessId(); }
        catch { return; } // An unavailable process query must not interrupt forwarding.
        // Only a positively identified replacement process proves a restart.
        // A temporary empty query previously disposed every active match socket.
        if (current <= 0) return;
        lock (gate)
        {
            if (previousGameProcessId != 0 && previousGameProcessId != current)
            {
                foreach (var session in sessions.Values) session.Dispose();
                sessions.Clear();
                if (settings.Enabled) Status("Game restarted. Join a new match through RocketSwap.");
            }
            previousGameProcessId = current;
        }
    }

    private void RefreshSettings()
    {
        try
        {
            var json = JObject.Parse(File.ReadAllText(Path.Combine(root, "settings.json")));
            int min = json.Value<int>("minimum"), max = json.Value<int>("maximum");
            bool valid = json.Value<int>("ownerProcessId") == Environment.ProcessId && json.Value<bool>("privateTest")
                && min >= 0 && max <= 999 && min <= max;
            bool enabled = valid && json.Value<bool>("enabled");
            if (enabled && !settings.Enabled) Status("Ready. Join a new match through RocketSwap.");
            settings = new(enabled, min, max);
        }
        catch { settings = new(false, 0, 0); }
    }

    private async Task ReadSettingsAsync()
    {
        while (!stop.IsCancellationRequested)
        {
            RefreshSettings();
            string? message = Interlocked.Exchange(ref pendingStatus, null);
            if (message != null) Status(message);
            try { await Task.Delay(100, stop.Token); } catch (OperationCanceledException) { break; }
        }
    }

    private void Status(string message)
    {
        try { Directory.CreateDirectory(root); File.WriteAllText(Path.Combine(root, $"status-{Environment.ProcessId}.txt"), message); } catch { }
    }

    private void PublishStatus(string message) => Interlocked.Exchange(ref pendingStatus, message);

    internal static bool IsRecoverable(SocketError error) => error is SocketError.ConnectionReset
        or SocketError.ConnectionRefused or SocketError.TimedOut or SocketError.WouldBlock
        or SocketError.NoBufferSpaceAvailable or SocketError.Interrupted;

    internal static async ValueTask<T> RetrySocketAsync<T>(Func<ValueTask<T>> operation,
        CancellationToken token, Action<SocketError>? recovered = null)
    {
        for (int attempt = 0; ; attempt++)
        {
            token.ThrowIfCancellationRequested();
            try { return await operation().ConfigureAwait(false); }
            catch (SocketException ex) when (IsRecoverable(ex.SocketErrorCode) && attempt < 7)
            {
                recovered?.Invoke(ex.SocketErrorCode);
                await Task.Delay(Math.Min(5 << attempt, 50), token).ConfigureAwait(false);
            }
        }
    }

    internal byte[] RewriteReservation(byte[] raw)
    {
        if (!settings.Enabled || raw.Length > 4 * 1024 * 1024) return raw;
        try
        {
            RefreshGameSession();
            var root = JToken.Parse(Encoding.UTF8.GetString(raw), new JsonLoadSettings { DuplicatePropertyNameHandling = DuplicatePropertyNameHandling.Error });
            bool changed = Visit(root, 0);
            return changed ? Encoding.UTF8.GetBytes(root.ToString(Formatting.None)) : raw;
        }
        catch { return raw; }
    }

    private bool Visit(JToken root, int depth)
    {
        if (root is not JContainer container) return false;
        bool changed = false;
        foreach (var item in container.DescendantsAndSelf().OfType<JObject>().ToList())
        {
            if (depth < 2 && item["MessagePayload"]?.Type == JTokenType.String && item.Value<string>("MessagePayload") is string payload && payload.Length <= 1024 * 1024)
            {
                try
                {
                    JToken nested = JToken.Parse(payload, new JsonLoadSettings { DuplicatePropertyNameHandling = DuplicatePropertyNameHandling.Error });
                    if (Visit(nested, depth + 1)) { item["MessagePayload"] = nested.ToString(Formatting.None); changed = true; }
                }
                catch (JsonException) { }
            }
            if (item["Keys"] is not JObject keys || item["ServerAddress"]?.Type != JTokenType.String) continue;
            if (!IPEndPoint.TryParse(item.Value<string>("ServerAddress") ?? "", out var remote)
                || remote.AddressFamily != AddressFamily.InterNetwork || remote.Port == 0 ||
                (IPAddress.IsLoopback(remote.Address) && !allowLoopbackRemote)) continue;
            static byte[] Bytes(JToken? value) => value is JArray array ? array.Select(v => checked((byte)v.Value<int>())).ToArray()
                : Convert.FromBase64String(value?.Value<string>() ?? "");
            byte[] key = Bytes(keys["Key"]), iv = Bytes(keys["IV"]), auth = Bytes(keys["HMACKey"]);
            if (key.Length != 32 || iv.Length != 16 || auth.Length == 0) continue;
            string identity = remote + ":" + SessionKeyId(key);
            Session session;
            lock (gate)
            {
                if (stop.IsCancellationRequested) return changed;
                foreach (string stale in sessions.Where(pair => pair.Value.Stopped).Select(pair => pair.Key).ToArray())
                {
                    sessions[stale].Dispose(); sessions.Remove(stale);
                }
                if (sessions.TryGetValue(identity, out session!) && session.Stopped)
                {
                    session.Dispose(); sessions.Remove(identity);
                }
                if (!sessions.TryGetValue(identity, out session!))
                {
                    // Keep a small bound without interrupting any existing relay.
                    if (sessions.Count >= 8) continue;
                    session = new Session(this, remote, key, iv, auth, stop.Token);
                    sessions.Add(identity, session);
                }
            }
            item["ServerAddress"] = session.Local.ToString();
            changed = true;
            Status("Connected. Waiting for the first ping report.");
        }
        return changed;
    }

    private sealed class Session : IDisposable
    {
        private readonly ExperimentalPingRelay owner;
        private readonly UdpClient local = new(new IPEndPoint(IPAddress.Loopback, 0));
        private readonly UdpClient upstream = new(AddressFamily.InterNetwork);
        private readonly byte[] key, iv, auth;
        private readonly CancellationTokenSource cancellation;
        private readonly Task pump;
        private IPEndPoint? client;
        private int matched;
        internal IPEndPoint Local => (IPEndPoint)local.Client.LocalEndPoint!;
        internal bool Stopped => pump.IsCompleted;

        internal Session(ExperimentalPingRelay owner, IPEndPoint remote, byte[] key, byte[] iv, byte[] auth, CancellationToken token)
        {
            this.owner = owner; this.key = key; this.iv = iv; this.auth = auth;
            cancellation = CancellationTokenSource.CreateLinkedTokenSource(token);
            try
            {
                local.Client.ReceiveBufferSize = upstream.Client.ReceiveBufferSize = 256 * 1024;
                local.Client.SendBufferSize = upstream.Client.SendBufferSize = 256 * 1024;
                upstream.Connect(remote);
            }
            catch { local.Dispose(); upstream.Dispose(); cancellation.Dispose(); throw; }
            pump = RunAsync();
        }
        private async Task RunAsync()
        {
            Task outgoing = OutboundAsync(), incoming = InboundAsync();
            try
            {
                Task finished = await Task.WhenAny(outgoing, incoming);
                cancellation.Cancel();
                try { await Task.WhenAll(outgoing, incoming); }
                catch when (finished.IsFaulted) { throw finished.Exception!.GetBaseException(); }
            }
            catch (OperationCanceledException) { }
            catch (ObjectDisposedException) { }
            catch (Exception ex)
            {
                string reason = ex is SocketException socket ? socket.SocketErrorCode.ToString() : ex.GetType().Name;
                owner.PublishStatus($"Connection interrupted ({reason}). Turn off and rejoin the match.");
                cancellation.Cancel();
            }
            finally
            {
                local.Dispose(); upstream.Dispose();
                CryptographicOperations.ZeroMemory(key); CryptographicOperations.ZeroMemory(iv); CryptographicOperations.ZeroMemory(auth);
            }
        }
        private void Recovered(SocketError error) => Interlocked.Increment(ref owner.recoverableErrors);
        private async Task OutboundAsync()
        {
            while (!cancellation.IsCancellationRequested)
            {
                var received = await RetrySocketAsync(() => local.ReceiveAsync(cancellation.Token), cancellation.Token, Recovered);
                client ??= received.RemoteEndPoint;
                if (!received.RemoteEndPoint.Equals(client)) continue;
                byte[] outgoing = received.Buffer;
                var config = owner.settings;
                int? original = null;
                int target = config.Enabled ? Random.Shared.Next(config.Minimum, config.Maximum + 1) : 0;
                if (config.Enabled)
                {
                    try { outgoing = PingPacketCodec.Rewrite(outgoing, key, iv, auth, target, out original); }
                    catch (Exception)
                    {
                        // A packet transform must never tear down the live UDP
                        // socket. Forward the original datagram instead.
                        outgoing = received.Buffer;
                        owner.PublishStatus("Ping rewrite failed; forwarding original game traffic.");
                    }
                }
                await RetrySocketAsync(() => upstream.SendAsync(outgoing, cancellation.Token), cancellation.Token, Recovered);
                if (original.HasValue)
                {
                    matched++;
                    owner.PublishStatus($"Reported: {target} ms  |  Original: {original.Value} ms  |  Updates: {matched}");
                }
            }
        }
        private async Task InboundAsync()
        {
            while (!cancellation.IsCancellationRequested)
            {
                var received = await RetrySocketAsync(() => upstream.ReceiveAsync(cancellation.Token), cancellation.Token, Recovered);
                if (client != null) await RetrySocketAsync(() => local.SendAsync(received.Buffer, client, cancellation.Token), cancellation.Token, Recovered);
            }
        }
        public void Dispose() { cancellation.Cancel(); local.Dispose(); upstream.Dispose(); }
    }

    public void Dispose()
    {
        stop.Cancel();
        lock (gate) { foreach (var session in sessions.Values) session.Dispose(); sessions.Clear(); }
        if (settings.Enabled) Status("Game connection closed. Launch Rocket League through RocketSwap again to reconnect ping settings.");
    }
}
