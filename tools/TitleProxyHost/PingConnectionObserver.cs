using System.Diagnostics;
using System.Net;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;

namespace Rocket_Swap;

// Passive, explicitly armed diagnostic. Never modifies or logs service bodies.
internal static class PingConnectionObserver
{
    private static readonly object Gate = new();
    private static readonly string Root = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "RocketSwapRS", "PingTests");
    internal static string JsonBody(string text)
    {
        if (text.TrimStart().StartsWith("{") || text.TrimStart().StartsWith("[")) return text;
        int separator = text.IndexOf("\r\n\r\n", StringComparison.Ordinal);
        if (separator >= 0) return text[(separator + 4)..];
        separator = text.IndexOf("\n\n", StringComparison.Ordinal);
        return separator >= 0 ? text[(separator + 2)..] : "";
    }

    private static void Stage(string folder, string stage)
    {
        // Fixed stage labels only: never log response content or credential values.
        try { lock (Gate) File.WriteAllText(Path.Combine(folder, "observer-" + stage + ".txt"), "Observed"); }
        catch { }
    }

    internal static void Observe(byte[] payload)
    {
        try
        {
            string requestPath = Path.Combine(Root, "active.json");
            if (!File.Exists(requestPath) || payload.Length > 4 * 1024 * 1024) return;
            var request = JObject.Parse(File.ReadAllText(requestPath));
            if (request.Value<int>("ownerProcessId") != Environment.ProcessId) return;
            DateTimeOffset expires = request["expiresUtc"]?.ToObject<DateTimeOffset>() ?? DateTimeOffset.MinValue;
            if (expires < DateTimeOffset.UtcNow || expires > DateTimeOffset.UtcNow.AddMinutes(5)) return;
            string folder = Path.GetFullPath(request.Value<string>("outputDirectory") ?? "");
            if (!string.Equals(Path.GetDirectoryName(folder), Path.GetFullPath(Root), StringComparison.OrdinalIgnoreCase)
                || !Directory.Exists(folder) || File.Exists(Path.Combine(folder, "cancel"))) return;
            Stage(folder, "relay-response");
            string text = JsonBody(Encoding.UTF8.GetString(payload));
            if (!text.Contains("\"Keys\"", StringComparison.OrdinalIgnoreCase)
                && !text.Contains("\"MessagePayload\"", StringComparison.OrdinalIgnoreCase)) return;
            Stage(folder, "keys-field");
            JToken root = JToken.Parse(text, new JsonLoadSettings { DuplicatePropertyNameHandling = DuplicatePropertyNameHandling.Error });
            Stage(folder, "keys-json");
            foreach (var record in Extract(root))
            {
                Stage(folder, "matching-reservation");
                string endpoint = record.Value<string>("endpoint")!;
                string name = "connection-" + Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(endpoint))).ToLowerInvariant() + ".dpapi";
                byte[] plain = Encoding.UTF8.GetBytes(record.ToString(Formatting.None));
                try
                {
                    byte[] protectedBytes = Protect(plain);
                    lock (Gate)
                    {
                        if (File.Exists(Path.Combine(folder, "cancel")) || !File.Exists(requestPath)) return;
                        // Recheck the request: a cancelled run may have been replaced.
                        if (!string.Equals(File.ReadAllText(requestPath), request.ToString(Formatting.None), StringComparison.Ordinal))
                        {
                            var current = JObject.Parse(File.ReadAllText(requestPath));
                            if (current.Value<string>("outputDirectory") != folder || current.Value<int>("ownerProcessId") != Environment.ProcessId) return;
                        }
                        string destination = Path.Combine(folder, name);
                        File.WriteAllBytes(destination + ".tmp", protectedBytes);
                        File.Move(destination + ".tmp", destination, true);
                        File.WriteAllText(Path.Combine(folder, "connection-status.txt"), "Protected match connection material recorded.");
                    }
                }
                finally { CryptographicOperations.ZeroMemory(plain); }
            }
        }
        catch { /* An optional diagnostic must never interrupt login or a match. */ }
    }

    internal static IEnumerable<JObject> Extract(JToken root) => Extract(root, 0);

    private static IEnumerable<JObject> Extract(JToken root, int depth)
    {
        if (root is not JContainer container) yield break;
        foreach (JObject item in container.DescendantsAndSelf().OfType<JObject>())
        {
            // Beacon payloads are JSON encoded inside a JSON string. Never modify
            // the original relay body, and bound recursive decoding.
            if (depth < 2 && item.GetValue("MessagePayload", StringComparison.OrdinalIgnoreCase) is JValue nested
                && nested.Type == JTokenType.String && nested.Value<string>() is string body && body.Length <= 1024 * 1024)
            {
                JToken? decoded = null;
                try { decoded = JToken.Parse(body, new JsonLoadSettings { DuplicatePropertyNameHandling = DuplicatePropertyNameHandling.Error }); }
                catch (JsonException) { }
                if (decoded != null)
                    foreach (var record in Extract(decoded, depth + 1)) yield return record;
            }
            var keys = item.GetValue("Keys", StringComparison.OrdinalIgnoreCase) as JObject;
            string? ip = item.GetValue("IP", StringComparison.OrdinalIgnoreCase)?.Value<string>();
            string? portText = item.GetValue("Port", StringComparison.OrdinalIgnoreCase)?.ToString();
            if (item.GetValue("ServerAddress", StringComparison.OrdinalIgnoreCase) is JValue server && server.Type == JTokenType.String)
            {
                string[] parts = server.Value<string>()!.Split(':');
                if (parts.Length != 2) continue;
                ip = parts[0];
                portText = parts[1];
            }
            if (keys == null || !IPAddress.TryParse(ip, out var address) || address.AddressFamily != System.Net.Sockets.AddressFamily.InterNetwork) continue;
            if (!int.TryParse(portText, out int port) || port < 1 || port > 65535) continue;
            var selected = new JObject();
            foreach (string field in new[] { "Key", "IV", "HMACKey", "SessionId" })
            {
                JToken? value = keys.GetValue(field, StringComparison.OrdinalIgnoreCase);
                if (value is JArray array && array.Count <= 128 && array.All(v => v.Type == JTokenType.Integer && v.Value<long>() is >= 0 and <= 255)) selected[field] = array.DeepClone();
                else if (value?.Type == JTokenType.String && value.Value<string>()!.Length <= 256) selected[field] = value.DeepClone();
            }
            if (selected["Key"] == null || selected["IV"] == null) continue;
            yield return new JObject { ["endpoint"] = $"{address}:{port}", ["observedUtc"] = DateTimeOffset.UtcNow, ["keys"] = selected };
        }
    }

    [StructLayout(LayoutKind.Sequential)] private struct Blob { public int Length; public nint Data; }
    [DllImport("crypt32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CryptProtectData(ref Blob input, string description, nint entropy, nint reserved, nint prompt, int flags, out Blob output);
    [DllImport("kernel32.dll")] private static extern nint LocalFree(nint memory);
    internal static byte[] Protect(byte[] plain)
    {
        var input = new Blob { Length = plain.Length, Data = Marshal.AllocHGlobal(plain.Length) };
        Blob output = default;
        try
        {
            Marshal.Copy(plain, 0, input.Data, plain.Length);
            if (!CryptProtectData(ref input, "RocketSwap private-match diagnostic", 0, 0, 0, 1, out output)) throw new InvalidOperationException("Windows could not protect the diagnostic.");
            byte[] result = new byte[output.Length]; Marshal.Copy(output.Data, result, 0, result.Length); return result;
        }
        finally
        {
            Marshal.Copy(new byte[plain.Length], 0, input.Data, plain.Length);
            Marshal.FreeHGlobal(input.Data);
            if (output.Data != 0) LocalFree(output.Data);
        }
    }
}
