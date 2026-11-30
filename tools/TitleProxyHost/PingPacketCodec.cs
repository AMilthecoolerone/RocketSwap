using System.Security.Cryptography;
using Org.BouncyCastle.Crypto;
using Org.BouncyCastle.Crypto.Digests;
using Org.BouncyCastle.Crypto.Engines;
using Org.BouncyCastle.Crypto.Macs;
using Org.BouncyCastle.Crypto.Modes;
using Org.BouncyCastle.Crypto.Paddings;
using Org.BouncyCastle.Crypto.Parameters;

namespace Rocket_Swap;

// Experimental mapping corroborated by two captures and installed package metadata.
// Unknown packet shapes are returned unchanged. Never delay packets to simulate ping.
internal static class PingPacketCodec
{
    // The in-process relay previously crashed inside Windows BCryptHash while
    // rewriting a live UDP report. Keep this narrow packet transform entirely
    // inside the managed Bouncy Castle implementation instead of invoking CNG.
    private static byte[] Hmac(byte[] key, byte[] data, int length)
    {
        var mac = new HMac(new Sha256Digest());
        mac.Init(new KeyParameter(key));
        mac.BlockUpdate(data, 0, length);
        byte[] hash = new byte[mac.GetMacSize()];
        mac.DoFinal(hash, 0);
        return hash;
    }

    private static byte[] AesCbc(byte[] input, byte[] key, byte[] iv, bool encrypt)
    {
        var cipher = new PaddedBufferedBlockCipher(new CbcBlockCipher(new AesEngine()));
        cipher.Init(encrypt, new ParametersWithIV(new KeyParameter(key), iv));
        byte[] output = new byte[cipher.GetOutputSize(input.Length)];
        int length = cipher.ProcessBytes(input, 0, input.Length, output, 0);
        length += cipher.DoFinal(output, length);
        if (length != output.Length) Array.Resize(ref output, length);
        return output;
    }

    internal static byte[] Rewrite(byte[] packet, byte[] key, byte[] iv, byte[] hmacKey,
        int requested, out int? original)
    {
        original = null;
        if (requested is < 0 or > 999 || packet.Length < 48 || packet.Length > 65535 ||
            packet.Length % 16 != 0 || key.Length != 32 || iv.Length != 16 || hmacKey.Length == 0) return packet;
        byte[]? plain = null;
        try
        {
            plain = AesCbc(packet, key, iv, encrypt: false);
            if (plain.Length < 40) return packet;
            int bodyLength = plain.Length - 32;
            if (!CryptographicOperations.FixedTimeEquals(Hmac(hmacKey, plain, bodyLength), plain.AsSpan(bodyLength))) return packet;
            int last = plain[bodyLength - 1];
            if (last == 0) return packet;
            int highBit = 0;
            while ((last >>= 1) != 0) highBit++;
            int end = (bodyLength - 1) * 8 + highBit;
            int position = 24;
            int Read(int bits)
            {
                if (bits < 0 || bits > 32 || position + bits > end) throw new InvalidDataException();
                uint result = 0;
                for (int i = 0; i < bits; i++, position++) result |= (uint)((plain[position / 8] >> (position % 8)) & 1) << i;
                return unchecked((int)result);
            }
            Read(14);
            var candidates = new List<(int Offset, int Value)>();
            while (position < end)
            {
                if (Read(1) != 0) { Read(14); continue; }
                bool control = Read(1) != 0;
                bool open = control && Read(1) != 0;
                bool close = control && Read(1) != 0;
                bool reliable = Read(1) != 0;
                int channel = Read(11);
                if (reliable) Read(10);
                if (reliable || open) Read(3);
                int size = Read(12);
                int start = position;
                if (size > end - start) return packet;
                if (channel == 2 && !reliable && !open && !close && size == 40 && Read(8) == 184)
                {
                    int value = Read(32);
                    if (value is >= 0 and <= 2000) candidates.Add((start + 8, value));
                }
                position = start + size;
            }
            // Multiple matches in one datagram are not part of the verified pattern.
            if (position != end || candidates.Count != 1) return packet;
            var candidate = candidates[0];
            for (int i = 0; i < 32; i++)
            {
                int bit = candidate.Offset + i, mask = 1 << (bit % 8);
                plain[bit / 8] = (byte)((plain[bit / 8] & ~mask) | (((requested >> i) & 1) << (bit % 8)));
            }
            Hmac(hmacKey, plain, bodyLength).CopyTo(plain, bodyLength);
            byte[] rewritten = AesCbc(plain, key, iv, encrypt: true);
            original = candidate.Value;
            return rewritten;
        }
        catch (Exception ex) when (ex is CryptoException or CryptographicException or InvalidDataException or ArgumentException) { return packet; }
        finally { if (plain != null) CryptographicOperations.ZeroMemory(plain); }
    }
}
