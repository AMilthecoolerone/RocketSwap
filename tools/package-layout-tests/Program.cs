using System.Buffers.Binary;
using System.IO.Compression;
using System.Security.Cryptography;
using RocketSwapRedirect;

string root = Path.GetFullPath(args[0]);
Directory.CreateDirectory(root);
byte[] key = Enumerable.Range(1, 16).Select(value => (byte)value).ToArray();
IReadOnlyList<byte[]> keys = new[] { key };

byte[] Package(int width, bool corruptPayload = false, int tableOffset = 64, byte[]? encryptionKey = null)
{
    const int nameOffset = 256, metaOffset = 117;
    byte[] prefix = new byte[nameOffset];
    void I32(byte[] bytes, int at, int value) => BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(at), value);
    void I64(byte[] bytes, int at, long value) => BinaryPrimitives.WriteInt64LittleEndian(bytes.AsSpan(at), value);
    I32(prefix, 0, unchecked((int)0x9E2A83C1));
    I32(prefix, 4, 868 | 34 << 16);
    I32(prefix, 12, 5);
    "None\0"u8.CopyTo(prefix.AsSpan(16));
    I32(prefix, 25, 1); // name count
    I32(prefix, 29, nameOffset);
    I32(prefix, 33, 1); // export count
    I32(prefix, 37, nameOffset + 32);
    I32(prefix, 45, nameOffset + 16);
    I32(prefix, 49, nameOffset + tableOffset);
    I32(prefix, 53, nameOffset + tableOffset);
    I32(prefix, 89, 10897);
    I32(prefix, 93, 136);
    I32(prefix, 97, 1);
    int tableEnd = tableOffset + 4 + 2 * width;
    byte[] header = new byte[(tableEnd + 15) & ~15];
    byte[] gap = Enumerable.Range(0, 37).Select(value => (byte)(value * 3)).ToArray();
    int diskOffset = nameOffset + header.Length + gap.Length;
    I32(prefix, 8, diskOffset);
    I32(prefix, metaOffset, gap.Length + header.Length - tableEnd);
    I32(prefix, metaOffset + 4, tableOffset);
    I32(prefix, metaOffset + 8, 12);
    I32(header, tableOffset, 2);
    var payloads = new List<byte[]>();
    int logicalOffset = nameOffset + tableOffset;
    for (int index = 0; index < 2; index++)
    {
        byte[] content = Enumerable.Range(0, 500 + 200 * index).Select(value => (byte)(value % 251)).ToArray();
        using var compressedStream = new MemoryStream();
        using (var compressor = new ZLibStream(compressedStream, CompressionLevel.Optimal, leaveOpen: true)) compressor.Write(content);
        byte[] compressed = compressedStream.ToArray();
        byte[] payload = new byte[24 + compressed.Length];
        I32(payload, 0, unchecked((int)0x9E2A83C1));
        I32(payload, 4, 131072);
        I32(payload, 8, compressed.Length);
        I32(payload, 12, content.Length);
        I32(payload, 16, compressed.Length);
        I32(payload, 20, content.Length);
        compressed.CopyTo(payload, 24);
        if (corruptPayload && index == 1) payload[24] ^= 0xFF;
        int entry = tableOffset + 4 + width * index;
        I64(header, entry, logicalOffset);
        I32(header, entry + 8, content.Length);
        I64(header, entry + 12, diskOffset);
        I32(header, entry + 20, payload.Length);
        logicalOffset += content.Length;
        diskOffset += payload.Length;
        payloads.Add(payload);
    }
    using var aes = Aes.Create();
    aes.Key = encryptionKey ?? key;
    using var output = new MemoryStream();
    output.Write(prefix);
    output.Write(aes.EncryptEcb(header, PaddingMode.None));
    output.Write(gap);
    foreach (byte[] payload in payloads) output.Write(payload);
    return output.ToArray();
}

void Rejected(Action action, string reason)
{
    try { action(); }
    catch (Exception error) when (error is InvalidDataException or EndOfStreamException) { return; }
    throw new Exception("Not rejected: " + reason);
}

foreach (int width in new[] { 24, 36 })
{
    string source = Path.Combine(root, $"source-{width}.upk"), painted = Path.Combine(root, $"painted-{width}.upk");
    byte[] original = Package(width);
    File.WriteAllBytes(source, original);
    File.WriteAllBytes(painted, Package(width == 36 ? 24 : 36));
    Rejected(() => EncryptedPackageLayout.Validate(source, painted, keys), "game-incompatible chunk width");
    EncryptedPackageLayout.Preserve(source, painted, keys);
    EncryptedPackageLayout.Validate(source, painted, keys);
    if (EncryptedPackageLayout.RecordWidth(painted, keys) != width) throw new Exception("Source format was not preserved.");
    byte[] once = File.ReadAllBytes(painted);
    EncryptedPackageLayout.Preserve(source, painted, keys);
    if (!once.SequenceEqual(File.ReadAllBytes(painted)) || !original.SequenceEqual(File.ReadAllBytes(source)))
        throw new Exception("Layout repair changed the source or was not idempotent.");
    File.WriteAllBytes(painted, Package(width, corruptPayload: true));
    byte[] corrupt = File.ReadAllBytes(painted);
    Rejected(() => EncryptedPackageLayout.Preserve(source, painted, keys), "corrupt zlib payload");
    if (!corrupt.SequenceEqual(File.ReadAllBytes(painted))) throw new Exception("Failure changed staged output.");
    File.WriteAllBytes(painted, original[..^1]);
    Rejected(() => EncryptedPackageLayout.Validate(source, painted, keys), "truncated chunk");
}
// The key probe must support every AES key size and a count that crosses an
// ECB block boundary, without accepting a plausible count as a valid table.
foreach (int width in new[] { 24, 32, 36 })
foreach (int offset in new[] { 64, 76, 77, 78, 79 })
foreach (int size in new[] { 16, 24, 32 }) {
    byte[] actualKey = Enumerable.Range(1, size).Select(i => (byte)(i * 3)).ToArray();
    var trialKeys = Enumerable.Range(0, 64).Select(i => SHA256.HashData(BitConverter.GetBytes(i))).ToList();
    trialKeys.Insert(0, new byte[7]);
    trialKeys.Add(actualKey);
    string path = Path.Combine(root, "key-probe.upk");
    byte[] package = Package(width, tableOffset: offset, encryptionKey: actualKey);
    File.WriteAllBytes(path, package);
    if (EncryptedPackageLayout.RecordWidth(path, trialKeys) != width)
        throw new Exception("Key probing rejected a supported layout or block boundary.");
    Rejected(() => EncryptedPackageLayout.RecordWidth(path, trialKeys.Take(trialKeys.Count - 1).ToArray()), "wrong keys");
    int encryptedLength = ((offset + 4 + width * 2 + 15) / 16) * 16;
    using var aes = Aes.Create(); aes.Key = actualKey;
    byte[] header = aes.DecryptEcb(package.AsSpan(256, encryptedLength), PaddingMode.None);
    BinaryPrimitives.WriteInt64LittleEndian(header.AsSpan(offset + 4 + 12), long.MaxValue);
    aes.EncryptEcb(header, PaddingMode.None).CopyTo(package, 256);
    File.WriteAllBytes(path, package);
    Rejected(() => EncryptedPackageLayout.RecordWidth(path, trialKeys), "valid probe but invalid chunk offsets");
}
Console.WriteLine("PASS: wrong-key rejection, AES 128/192/256, cross-block count probes, all chunk widths and full table validation.");
Console.WriteLine("PASS: legacy/current format preservation, incompatible-format refusal, AES padding, payload corruption, truncation, idempotence and unchanged source packages.");
