using System.Net.WebSockets;
using System.Security.Cryptography;
using System.Text;
namespace Rocket_Swap;
internal static class ExperimentalSecureWebSocket
{
        internal static async Task<WebSocket> AcceptSecureWebSocketAsync(Stream stream, string method, string target,
            IReadOnlyList<KeyValuePair<string,string>> headers, CancellationToken token)
        {
            string Header(string name) => headers.FirstOrDefault(h => h.Key.Equals(name, StringComparison.OrdinalIgnoreCase)).Value ?? "";
            string key = Header("Sec-WebSocket-Key");
            bool validKey;
            try { validKey = Convert.FromBase64String(key).Length == 16; } catch (FormatException) { validKey = false; }
            string host = Header("Host");
            if (method != "GET" || target != "/ws/gc2" ||
                !(host.Equals("config.psynet.gg", StringComparison.OrdinalIgnoreCase) || host.Equals("config.psynet.gg:443", StringComparison.OrdinalIgnoreCase)) ||
                !Header("Upgrade").Equals("websocket", StringComparison.OrdinalIgnoreCase) ||
                !Header("Connection").Split(',').Any(v => v.Trim().Equals("upgrade", StringComparison.OrdinalIgnoreCase)) ||
                Header("Sec-WebSocket-Version") != "13" || !validKey)
                throw new InvalidDataException("Invalid secure inventory WebSocket upgrade.");
            string accept = Convert.ToBase64String(SHA1.HashData(Encoding.ASCII.GetBytes(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11")));
            byte[] response = Encoding.ASCII.GetBytes("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " + accept + "\r\n\r\n");
            await stream.WriteAsync(response, token).ConfigureAwait(false);
            await stream.FlushAsync(token).ConfigureAwait(false);
            return WebSocket.CreateFromStream(stream, new WebSocketCreationOptions { IsServer = true, KeepAliveInterval = TimeSpan.FromSeconds(30) });
        }

}
