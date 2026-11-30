using System.Buffers.Binary;
using System.IO.Compression;
using System.Security.Cryptography;

namespace RocketSwapRedirect;

// Frozen paint helpers can still emit the old 24-byte chunk records. The game
// must receive the record width of the installed package, including its reserved
// trailer. Hashing or reopening with an auto-detecting reader cannot prove that.
internal static partial class EncryptedPackageLayout
{
    private const uint PackageTag = 0x9E2A83C1;
    private sealed record Chunk(long LogicalOffset, int LogicalSize, long DiskOffset, int DiskSize);
    private sealed record Layout(byte[] Bytes, byte[] Plain, byte[] Key, int NameOffset,
        int MetaOffset, int TableOffset, int Width, int TrailerMetadata, List<Chunk> Chunks)
    {
        internal int GapStart => NameOffset + Plain.Length;
        internal int GapEnd => checked((int)Chunks[0].DiskOffset);
    }

    internal static void Preserve(string originalPath, string outputPath, IReadOnlyList<byte[]> keys)
    {
        Layout original = Read(File.ReadAllBytes(originalPath), keys);
        Layout painted = Read(File.ReadAllBytes(outputPath), keys);
        if (!painted.Key.AsSpan().SequenceEqual(original.Key) || original.Chunks.Count != painted.Chunks.Count)
            throw new InvalidDataException("The paint helper changed the package encryption or chunk count.");

        ValidatePayloads(painted);
        int tableEnd = checked(painted.TableOffset + 4 + painted.Chunks.Count * original.Width);
        byte[] plain = new byte[Align16(tableEnd)];
        painted.Plain.AsSpan(0, painted.TableOffset).CopyTo(plain);
        Write32(plain, painted.TableOffset, painted.Chunks.Count);
        byte[] gap = original.Bytes.AsSpan(original.GapStart, original.GapEnd - original.GapStart).ToArray();
        int firstChunk = checked(painted.NameOffset + plain.Length + gap.Length);
        int diskOffset = firstChunk;
        for (int index = 0; index < painted.Chunks.Count; index++)
        {
            Chunk chunk = painted.Chunks[index];
            int entry = painted.TableOffset + 4 + index * original.Width;
            Write64(plain, entry, chunk.LogicalOffset);
            Write32(plain, entry + 8, chunk.LogicalSize);
            Write64(plain, entry + 12, diskOffset);
            Write32(plain, entry + 20, chunk.DiskSize);
            diskOffset = checked(diskOffset + chunk.DiskSize);
        }

        byte[] prefix = painted.Bytes.AsSpan(0, painted.NameOffset).ToArray();
        Write32(prefix, 8, firstChunk);
        // GarbageSize includes the AES alignment tail, which overlaps the
        // encrypted header physically. Do not duplicate it before the chunks.
        Write32(prefix, painted.MetaOffset, checked(gap.Length + plain.Length - tableEnd));
        Write32(prefix, painted.MetaOffset + 8, original.TrailerMetadata);
        using var aes = Aes.Create();
        aes.Key = original.Key;
        byte[] encrypted = aes.EncryptEcb(plain, PaddingMode.None);
        using var stream = new MemoryStream(diskOffset);
        stream.Write(prefix);
        stream.Write(encrypted);
        stream.Write(gap);
        foreach (Chunk chunk in painted.Chunks)
            stream.Write(painted.Bytes.AsSpan(checked((int)chunk.DiskOffset), chunk.DiskSize));
        byte[] rebuilt = stream.ToArray();
        Layout checkedLayout = Read(rebuilt, keys);
        RequireCompatible(original, checkedLayout);
        if (!checkedLayout.Plain.AsSpan(0, painted.TableOffset).SequenceEqual(painted.Plain.AsSpan(0, painted.TableOffset)))
            throw new InvalidDataException("Preserving the package layout changed its object tables.");
        for (int index = 0; index < painted.Chunks.Count; index++)
        {
            Chunk before = painted.Chunks[index], after = checkedLayout.Chunks[index];
            if (before.LogicalOffset != after.LogicalOffset || before.LogicalSize != after.LogicalSize ||
                !painted.Bytes.AsSpan(checked((int)before.DiskOffset), before.DiskSize)
                    .SequenceEqual(rebuilt.AsSpan(checked((int)after.DiskOffset), after.DiskSize)))
                throw new InvalidDataException("Preserving the package layout changed a painted payload.");
        }
        File.WriteAllBytes(outputPath, rebuilt);
    }

    internal static void Validate(string originalPath, string paintedPath, IReadOnlyList<byte[]> keys)
    {
        Layout original = Read(File.ReadAllBytes(originalPath), keys);
        Layout painted = Read(File.ReadAllBytes(paintedPath), keys);
        RequireCompatible(original, painted);
        ValidatePayloads(painted);
    }

    internal static int RecordWidth(string path, IReadOnlyList<byte[]> keys) => Read(File.ReadAllBytes(path), keys).Width;

    private static void RequireCompatible(Layout original, Layout painted)
    {
        if (painted.Width != original.Width || painted.TrailerMetadata != original.TrailerMetadata ||
            !painted.Key.AsSpan().SequenceEqual(original.Key) ||
            !painted.Bytes.AsSpan(painted.GapStart, painted.GapEnd - painted.GapStart)
                .SequenceEqual(original.Bytes.AsSpan(original.GapStart, original.GapEnd - original.GapStart)))
            throw new InvalidDataException("The painted package layout differs from the installed game's format. Clear and rebuild this swap.");
    }

    private static Layout Read(byte[] bytes, IReadOnlyList<byte[]> keys)
    {
        if (bytes.Length < 128 || unchecked((uint)Read32(bytes, 0)) != PackageTag)
            throw new InvalidDataException("The paint package is not an Unreal package.");
        int cursor = 12;
        SkipString(bytes, ref cursor);
        int nameOffset = Read32(bytes, cursor + 8);
        int dependsOffset = Read32(bytes, cursor + 28);
        cursor = checked(cursor + 64);
        int generations = Count(bytes, ref cursor);
        cursor = checked(cursor + generations * 12 + 12);
        int publicChunks = Count(bytes, ref cursor);
        cursor = checked(cursor + publicChunks * 16 + 4);
        int packages = Count(bytes, ref cursor);
        for (int index = 0; index < packages; index++) SkipString(bytes, ref cursor);
        int allocations = Count(bytes, ref cursor);
        for (int index = 0; index < allocations; index++)
        {
            cursor = checked(cursor + 20);
            int types = Count(bytes, ref cursor);
            cursor = checked(cursor + types * 4);
        }
        int metaOffset = cursor;
        int garbage = Read32(bytes, cursor);
        int tableOffset = Read32(bytes, cursor + 4);
        int trailerMetadata = Read32(bytes, cursor + 8);
        int headerSize = Read32(bytes, 8);
        if (nameOffset < cursor + 12 || garbage < 0 || headerSize > bytes.Length ||
            tableOffset != dependsOffset - nameOffset)
            throw new InvalidDataException("The paint package header has inconsistent offsets.");
        int encryptedSize = Align16(checked(headerSize - garbage - nameOffset));
        RequireRange(bytes.Length, nameOffset, encryptedSize);
        if (tableOffset < 0 || tableOffset > encryptedSize - 4)
            throw new InvalidDataException("The paint package encrypted chunk table failed validation.");
        // ECB blocks are independent. Reject wrong keys using only the block(s)
        // holding the chunk count, rather than decrypting the entire multi-MB
        // header for every key in the catalog. A candidate still goes through
        // the complete original table and payload validation below.
        int probeOffset = tableOffset & ~15;
        int probeSize = Align16(tableOffset - probeOffset + 4);
        foreach (byte[] key in keys)
        {
            if (key.Length is not (16 or 24 or 32)) continue;
            using var aes = Aes.Create();
            aes.Key = key;
            byte[] probe = aes.DecryptEcb(bytes.AsSpan(nameOffset + probeOffset, probeSize), PaddingMode.None);
            int count = Read32(probe, tableOffset - probeOffset);
            if (count < 1 || count > 100000) continue;
            bool fits = false;
            foreach (int width in new[] { 36, 32, 24 }) {
                long end = (long)tableOffset + 4 + (long)count * width;
                if (end <= encryptedSize && encryptedSize - end < 16) { fits = true; break; }
            }
            if (!fits) continue;
            byte[] plain = aes.DecryptEcb(bytes.AsSpan(nameOffset, encryptedSize), PaddingMode.None);
            foreach (int width in new[] { 36, 32, 24 })
            {
                long tableEnd = (long)tableOffset + 4 + (long)count * width;
                if (tableEnd > plain.Length || plain.Length - tableEnd >= 16) continue;
                var chunks = new List<Chunk>(count);
                bool valid = true;
                long diskEnd = nameOffset + encryptedSize, logicalEnd = dependsOffset;
                for (int index = 0; index < count; index++)
                {
                    int entry = checked(tableOffset + 4 + index * width);
                    var chunk = new Chunk(Read64(plain, entry), Read32(plain, entry + 8),
                        Read64(plain, entry + 12), Read32(plain, entry + 20));
                    if (chunk.LogicalOffset != logicalEnd || chunk.LogicalSize <= 0 ||
                        chunk.DiskOffset < diskEnd || chunk.DiskSize < 24 ||
                        chunk.DiskOffset > bytes.Length - (long)chunk.DiskSize ||
                        (index == 0 && chunk.DiskOffset != headerSize) ||
                        plain.AsSpan(entry + 24, width - 24).ContainsAnyExcept((byte)0))
                    { valid = false; break; }
                    logicalEnd = checked(chunk.LogicalOffset + chunk.LogicalSize);
                    diskEnd = checked(chunk.DiskOffset + chunk.DiskSize);
                    chunks.Add(chunk);
                }
                if (valid && diskEnd == bytes.Length)
                    return new Layout(bytes, plain, key, nameOffset, metaOffset, tableOffset, width, trailerMetadata, chunks);
            }
        }
        throw new InvalidDataException("The paint package encrypted chunk table failed validation.");
    }

    private static void ValidatePayloads(Layout layout)
    {
        foreach (Chunk chunk in layout.Chunks)
        {
            ReadOnlySpan<byte> payload = layout.Bytes.AsSpan(checked((int)chunk.DiskOffset), chunk.DiskSize);
            int blockSize = Read32(payload, 4), totalCompressed = Read32(payload, 8);
            if (unchecked((uint)Read32(payload, 0)) != PackageTag || blockSize < 1 ||
                blockSize > 0x1000000 || Read32(payload, 12) != chunk.LogicalSize)
                throw new InvalidDataException("The paint package has a corrupt compression block header.");
            int count = checked((int)(((long)chunk.LogicalSize + blockSize - 1) / blockSize));
            int cursor = checked(16 + count * 8), logicalSize = 0, diskSize = 0;
            RequireRange(payload.Length, 0, cursor);
            for (int index = 0; index < count; index++)
            {
                int compressed = Read32(payload, 16 + index * 8);
                int uncompressed = Read32(payload, 20 + index * 8);
                if (uncompressed < 1 || uncompressed > blockSize || compressed < 1)
                    throw new InvalidDataException("The paint package has an invalid compression block size.");
                RequireRange(payload.Length, cursor, compressed);
                using var input = new MemoryStream(payload.Slice(cursor, compressed).ToArray());
                using var zlib = new ZLibStream(input, CompressionMode.Decompress);
                byte[] block = new byte[uncompressed];
                zlib.ReadExactly(block);
                if (zlib.ReadByte() != -1)
                    throw new InvalidDataException("The paint package decompressed beyond its block boundary.");
                cursor = checked(cursor + compressed);
                diskSize = checked(diskSize + compressed);
                logicalSize = checked(logicalSize + uncompressed);
            }
            if (cursor != payload.Length || diskSize != totalCompressed || logicalSize != chunk.LogicalSize)
                throw new InvalidDataException("The paint package compression sizes do not match its chunk table.");
        }
    }

    private static int Count(byte[] bytes, ref int cursor)
    {
        int value = Read32(bytes, cursor);
        if (value < 0 || value > 1000000) throw new InvalidDataException("Invalid package array count.");
        cursor = checked(cursor + 4);
        return value;
    }
    private static void SkipString(byte[] bytes, ref int cursor)
    {
        int length = Read32(bytes, cursor);
        int size = length < 0 ? checked(-length * 2) : length;
        RequireRange(bytes.Length, cursor + 4, size);
        cursor = checked(cursor + 4 + size);
    }
    private static int Align16(int value)
    {
        if (value <= 0) throw new InvalidDataException("Invalid encrypted package header size.");
        return checked((value + 15) & ~15);
    }
    private static void RequireRange(int length, int offset, int size)
    {
        if (offset < 0 || size < 0 || offset > length - (long)size)
            throw new InvalidDataException("Package data extends outside the file.");
    }
    private static int Read32(ReadOnlySpan<byte> data, int offset)
    { RequireRange(data.Length, offset, 4); return BinaryPrimitives.ReadInt32LittleEndian(data.Slice(offset, 4)); }
    private static long Read64(ReadOnlySpan<byte> data, int offset)
    { RequireRange(data.Length, offset, 8); return BinaryPrimitives.ReadInt64LittleEndian(data.Slice(offset, 8)); }
    private static void Write32(Span<byte> data, int offset, int value) => BinaryPrimitives.WriteInt32LittleEndian(data.Slice(offset, 4), value);
    private static void Write64(Span<byte> data, int offset, long value) => BinaryPrimitives.WriteInt64LittleEndian(data.Slice(offset, 8), value);
}
