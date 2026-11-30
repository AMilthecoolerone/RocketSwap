using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using Newtonsoft.Json.Linq;
using Rocket_Swap;

static void Check(bool condition, string message)
{
    if (!condition) throw new Exception(message);
}

static byte[] MakeReport(int original, byte[] hmacKey)
{
    byte[] plain = new byte[14 + 32];
    int position = 24;
    void Write(uint value, int bits)
    {
        for (int i = 0; i < bits; i++, position++)
            plain[position / 8] |= (byte)(((value >> i) & 1) << (position % 8));
    }
    Write(0, 14); // Datagram header.
    Write(0, 1);  // Not an ACK.
    Write(0, 1);  // Not control.
    Write(0, 1);  // Not reliable.
    Write(2, 11); // Ping report channel.
    Write(40, 12); // Report bit length.
    Write(184, 8); // Report type.
    Write((uint)original, 32);
    Check(position == 104, "Unexpected test packet layout.");
    plain[13] = 1; // End marker: highest set bit is exactly the payload end.
    HMACSHA256.HashData(hmacKey, plain.AsSpan(0, 14)).CopyTo(plain, 14);
    return plain;
}

for (int i = 0; i < 10_000; i++)
{
    byte[] key = RandomNumberGenerator.GetBytes(32);
    byte[] iv = RandomNumberGenerator.GetBytes(16);
    byte[] hmacKey = RandomNumberGenerator.GetBytes(32);
    int originalPing = i % 2_001, requestedPing = i % 1_000;
    byte[] originalPlain = MakeReport(originalPing, hmacKey);
    using var aes = Aes.Create();
    aes.Key = key;
    byte[] packet = aes.EncryptCbc(originalPlain, iv, PaddingMode.PKCS7);
    byte[] rewritten = PingPacketCodec.Rewrite(packet, key, iv, hmacKey, requestedPing, out int? observed);
    Check(observed == originalPing && !ReferenceEquals(packet, rewritten), "Valid ping report was not rewritten.");
    byte[] decoded = aes.DecryptCbc(rewritten, iv, PaddingMode.PKCS7);
    Check(decoded.Length == originalPlain.Length, "Rewritten packet length changed.");
    Check(decoded.AsSpan(0, 9).SequenceEqual(originalPlain.AsSpan(0, 9)) && decoded[13] == originalPlain[13],
        "Unrelated packet fields changed.");
    Check(BitConverter.ToInt32(decoded, 9) == requestedPing, "Requested ping was not encoded.");
    Check(CryptographicOperations.FixedTimeEquals(HMACSHA256.HashData(hmacKey, decoded.AsSpan(0, 14)), decoded.AsSpan(14)),
        "Rewritten packet has an invalid HMAC.");

    if (i == 0)
    {
        byte[] badPlain = (byte[])originalPlain.Clone();
        badPlain[14] ^= 1;
        byte[] badPacket = aes.EncryptCbc(badPlain, iv, PaddingMode.PKCS7);
        Check(ReferenceEquals(badPacket, PingPacketCodec.Rewrite(badPacket, key, iv, hmacKey, 500, out observed)) && observed == null,
            "Invalid authentication was not forwarded unchanged.");
        Check(ReferenceEquals(packet, PingPacketCodec.Rewrite(packet, Array.Empty<byte>(), iv, hmacKey, 500, out observed)),
            "Invalid key length was not forwarded unchanged.");
    }
}

for (int i = 0; i < 1_000; i++)
{
    byte[] packet = RandomNumberGenerator.GetBytes(i % 2 == 0 ? 48 : 64);
    byte[] key = RandomNumberGenerator.GetBytes(32);
    byte[] iv = RandomNumberGenerator.GetBytes(16);
    byte[] hmacKey = RandomNumberGenerator.GetBytes(32);
    Check(ReferenceEquals(packet, PingPacketCodec.Rewrite(packet, key, iv, hmacKey, 500, out int? original)) && original == null,
        "Unknown packet shape was not forwarded unchanged.");
}

Console.WriteLine("PASS: 10,000 ping reports match platform AES/HMAC; invalid and unknown packets fail open.");

string testRoot = Path.Combine(Path.GetTempPath(), "RocketSwap-PingRelayTest-" + Guid.NewGuid().ToString("N"));
Directory.CreateDirectory(testRoot);
try
{
    byte[] key = RandomNumberGenerator.GetBytes(32);
    byte[] iv = RandomNumberGenerator.GetBytes(16);
    byte[] hmacKey = RandomNumberGenerator.GetBytes(32);
    var settings = new JObject {
        ["ownerProcessId"] = Environment.ProcessId, ["enabled"] = true,
        ["privateTest"] = true, ["minimum"] = 500, ["maximum"] = 500
    };
    string settingsPath = Path.Combine(testRoot, "settings.json");
    File.WriteAllText(settingsPath, settings.ToString());
    using var upstream = new UdpClient(new IPEndPoint(IPAddress.Loopback, 0));
    using var client = new UdpClient(new IPEndPoint(IPAddress.Loopback, 0));
    using var relay = new ExperimentalPingRelay(() => 12345, testRoot, allowLoopbackRemote: true);
    var reservation = new JObject {
        ["ServerAddress"] = upstream.Client.LocalEndPoint!.ToString(),
        ["Keys"] = new JObject {
            ["Key"] = Convert.ToBase64String(key),
            ["IV"] = Convert.ToBase64String(iv),
            ["HMACKey"] = Convert.ToBase64String(hmacKey)
        }
    };
    byte[] rewrittenReservation = relay.RewriteReservation(Encoding.UTF8.GetBytes(reservation.ToString()));
    var routed = JObject.Parse(Encoding.UTF8.GetString(rewrittenReservation));
    IPEndPoint local = IPEndPoint.Parse(routed.Value<string>("ServerAddress")!);
    Check(IPAddress.IsLoopback(local.Address) && local.Port != ((IPEndPoint)upstream.Client.LocalEndPoint!).Port,
        "Reservation was not routed through the local relay.");

    using var aes = Aes.Create();
    aes.Key = key;
    byte[] packet = aes.EncryptCbc(MakeReport(21, hmacKey), iv, PaddingMode.PKCS7);
    await client.SendAsync(packet, packet.Length, local);
    UdpReceiveResult received = await upstream.ReceiveAsync().WaitAsync(TimeSpan.FromSeconds(5));
    byte[] forwarded = aes.DecryptCbc(received.Buffer, iv, PaddingMode.PKCS7);
    Check(BitConverter.ToInt32(forwarded, 9) == 500 &&
          CryptographicOperations.FixedTimeEquals(HMACSHA256.HashData(hmacKey, forwarded.AsSpan(0, 14)), forwarded.AsSpan(14)),
        "Live UDP forwarding did not rewrite and authenticate the ping report.");

    byte[] serverReply = { 1, 2, 3, 4 };
    await upstream.SendAsync(serverReply, serverReply.Length, received.RemoteEndPoint);
    UdpReceiveResult clientReply = await client.ReceiveAsync().WaitAsync(TimeSpan.FromSeconds(5));
    Check(clientReply.Buffer.AsSpan().SequenceEqual(serverReply), "Server-to-game UDP forwarding failed.");

    settings["enabled"] = false;
    File.WriteAllText(settingsPath, settings.ToString());
    await Task.Delay(300);
    await client.SendAsync(packet, packet.Length, local);
    received = await upstream.ReceiveAsync().WaitAsync(TimeSpan.FromSeconds(5));
    Check(received.Buffer.AsSpan().SequenceEqual(packet), "Turning Ping Spoof off did not fail open in the current session.");
    Console.WriteLine("PASS: reservation routing, bidirectional UDP, live rewrite, and off-state passthrough.");
}
finally
{
    try { Directory.Delete(testRoot, recursive: true); } catch (IOException) { }
}
