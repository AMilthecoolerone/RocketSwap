using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;

namespace RocketSwapRedirect;

internal static partial class EncryptedPackageLayout
{
    private sealed record TitleExport(int Outer, string Name, int Size, long Offset, int TableEntry);

    private static byte[] ApplyScoreboardTitle(byte[] bytes, IReadOnlyList<byte[]> keys)
    {
        Layout layout = Read(bytes, keys);
        int summary = 12; SkipString(bytes, ref summary);
        int nameCount = Read32(bytes, summary + 4), exportCount = Read32(bytes, summary + 12);
        int importCount = Read32(bytes, summary + 20);
        int exportCursor = Read32(bytes, summary + 16) - layout.NameOffset;
        int importCursor = Read32(bytes, summary + 24) - layout.NameOffset;
        var names = new List<string>();
        int nameCursor = 0;
        for (int i = 0; i < nameCount; ++i) {
            int length = Read32(layout.Plain, nameCursor); nameCursor += 4;
            int size = length < 0 ? checked(-length * 2) : length;
            RequireRange(layout.Plain.Length, nameCursor, size);
            names.Add(length < 0
                ? Encoding.Unicode.GetString(layout.Plain, nameCursor, Math.Max(0, size - 2))
                : Encoding.Latin1.GetString(layout.Plain, nameCursor, Math.Max(0, size - 1)));
            nameCursor = checked(nameCursor + size + 8);
        }
        var exports = new List<TitleExport>();
        for (int i = 0; i < exportCount; ++i) {
            exports.Add(new(Read32(layout.Plain, exportCursor + 8),
                names[Read32(layout.Plain, exportCursor + 12)], Read32(layout.Plain, exportCursor + 32),
                Read64(layout.Plain, exportCursor + 36), exportCursor));
            int generations = Read32(layout.Plain, exportCursor + 48);
            if (generations < 0 || generations > 1000000) throw new InvalidDataException("Invalid title export generations.");
            exportCursor = checked(exportCursor + 72 + generations * 4);
        }
        int Find(string name, int outer) {
            var matches = exports.Select((e, i) => (e, i)).Where(x => x.e.Name == name && x.e.Outer == outer).ToArray();
            if (matches.Length != 1) throw new InvalidDataException("Missing or ambiguous scoreboard symbol: " + name);
            return matches[0].i + 1;
        }
        var imports = new List<(int Outer, string Name)>();
        for (int i = 0; i < importCount; ++i, importCursor += 28)
            imports.Add((Read32(layout.Plain, importCursor + 16), names[Read32(layout.Plain, importCursor + 20)]));
        string ImportPath(int index, int depth = 0) {
            if (index == 0 || index < -imports.Count || index > exports.Count || depth > 32) throw new InvalidDataException("Invalid scoreboard import.");
            var item = index < 0 ? imports[-index - 1] : (exports[index - 1].Outer, exports[index - 1].Name);
            return item.Outer == 0 ? item.Name : ImportPath(item.Outer, depth + 1) + "." + item.Name;
        }
        int shellField = Enumerable.Range(1, imports.Count).Select(i => -i)
            .Where(i => imports[-i - 1].Name == "Shell")
            .Single(i => ImportPath(i) == "ProjectX.GFxDataRow_X.Shell");
        int row = Find("GFxData_PRI_TA", 0), shell = Find("GFxShell_TA", 0);
        int setter = Find("SetPlayerTitle", row), getProfile = Find("GetProfile", shell);
        var export = exports[setter - 1];
        int containing = layout.Chunks.FindIndex(c => export.Offset >= c.LogicalOffset &&
            export.Offset + export.Size <= c.LogicalOffset + c.LogicalSize);
        if (containing < 0) throw new InvalidDataException("Scoreboard title function crosses a chunk boundary.");
        byte[] containingData = InflateTitleChunk(layout, containing);
        byte[] function = containingData.AsSpan(checked((int)(export.Offset - layout.Chunks[containing].LogicalOffset)), export.Size).ToArray();
        byte[] originalScript = Convert.FromHexString("0F2B2FB401002E5BE300005E19001900190001AFF0FFFF09009DF0FFFF00019DF0FFFF09003BF1FFFF00013BF1FFFF090072F1FFFF000172F1FFFF07AB0082CE012C9400002A16182B005E1900012C9400001300AB860100001CAD8601002B2FB4010016160F01319400001F00040B0F2BBD9400005E19001CD8F8FFFF202AFBFFFF16130083EDFFFF001CE6F2FFFF2BBE94000016075F01CE012C9400002A160F2BBD9400005E12002072E1010046006DE10100001C71E101001CD8F8FFFF202AFBFFFF162BBD9400005E1900012C940000090094E20100000194E201001607C4012D013F9400005E19011900190001AFF0FFFF0900F4FAFFFF0001F4FAFFFF1400ADF0FFFF001C6BF5FFFF203393000048160A0000000000001C43E50100160F013094000035CAEDFFFF2CEFFFFF00002BBD9400000F012F94000035C9EDFFFF2CEFFFFF00002BBD9400000F01319400003590EEFFFF2CEFFFFF00002BBD940000040B4C");
        var prefix = ScoreboardTitlePrefix(Find("bLocalPlayer", row), shell, shellField,
            getProfile, Find("ReturnValue", getProfile), Find("LoadoutSave", Find("Profile_TA", 0)),
            Find("PlayerTitle", Find("ProfileLoadoutSave_TA", 0)), Find("TitleId", setter));
        byte[] movedScript = (byte[])originalScript.Clone();
        // These are the three absolute branch targets in the exact supported
        // setter. Context and short-circuit skips remain relative and unchanged.
        foreach (var branch in new[] { (59, 171), (149, 351), (223, 452) }) {
            if (movedScript[branch.Item1] != 0x07 ||
                BitConverter.ToUInt16(movedScript, branch.Item1 + 1) != branch.Item2)
                throw new InvalidDataException("Unsupported scoreboard branch layout.");
            BitConverter.GetBytes(checked((ushort)(branch.Item2 + prefix.MemorySize))).CopyTo(movedScript, branch.Item1 + 1);
        }
        byte[] newScript = prefix.Bytes.Concat(movedScript).ToArray();
        int newMemorySize = checked(569 + prefix.MemorySize);
        bool installed = function.Length == 67 + newScript.Length &&
            Read32(function, 40) == newMemorySize && Read32(function, 44) == newScript.Length &&
            function.AsSpan(48, newScript.Length).SequenceEqual(newScript);
        if (installed) return bytes;
        if (function.Length != 424 || Read32(function, 40) != 569 || Read32(function, 44) != 357 ||
            !function.AsSpan(48, 357).SequenceEqual(originalScript))
            throw new InvalidDataException("The game's scoreboard title script is unsupported. No game file was changed.");
        byte[] replacement = new byte[function.Length + prefix.Bytes.Length];
        function.AsSpan(0, 48).CopyTo(replacement);
        Write32(replacement, 40, newMemorySize); Write32(replacement, 44, newScript.Length);
        newScript.CopyTo(replacement, 48);
        function.AsSpan(405).CopyTo(replacement.AsSpan(48 + newScript.Length));

        // Relocate only this export to appended space. Existing exports and all
        // their serialized absolute offsets remain untouched; no global shift.
        int last = layout.Chunks.Count - 1;
        Chunk lastChunk = layout.Chunks[last];
        byte[] payload = AppendTitleChunk(layout, last, replacement);
        byte[] header = (byte[])layout.Plain.Clone();
        Write32(header, export.TableEntry + 32, replacement.Length);
        Write64(header, export.TableEntry + 36, lastChunk.LogicalOffset + lastChunk.LogicalSize);
        int lastEntry = layout.TableOffset + 4 + last * layout.Width;
        Write32(header, lastEntry + 8, checked(lastChunk.LogicalSize + replacement.Length));
        Write32(header, lastEntry + 20, payload.Length);
        using var aes = Aes.Create(); aes.Key = layout.Key;
        using var output = new MemoryStream();
        output.Write(bytes.AsSpan(0, layout.NameOffset));
        output.Write(aes.EncryptEcb(header, PaddingMode.None));
        output.Write(bytes.AsSpan(layout.GapStart, checked((int)lastChunk.DiskOffset) - layout.GapStart));
        output.Write(payload);
        byte[] result = output.ToArray();
        Layout verified = Read(result, keys); RequireCompatible(layout, verified); ValidatePayloads(verified);
        return result;
    }

    private static byte[] InflateTitleChunk(Layout layout, int index)
    {
        Chunk chunk = layout.Chunks[index];
        byte[] payload = layout.Bytes.AsSpan(checked((int)chunk.DiskOffset), chunk.DiskSize).ToArray();
        int size = Read32(payload, 4), count = checked((chunk.LogicalSize + size - 1) / size);
        int cursor = 16 + count * 8;
        using var output = new MemoryStream(chunk.LogicalSize);
        for (int i = 0; i < count; ++i) {
            int disk = Read32(payload, 16 + i * 8), logical = Read32(payload, 20 + i * 8);
            RequireRange(payload.Length, cursor, disk);
            using var zlib = new ZLibStream(new MemoryStream(payload, cursor, disk), CompressionMode.Decompress);
            byte[] part = new byte[logical]; zlib.ReadExactly(part);
            if (zlib.ReadByte() != -1) throw new InvalidDataException("Invalid scoreboard compression block.");
            output.Write(part); cursor += disk;
        }
        if (output.Length != chunk.LogicalSize || cursor != payload.Length) throw new InvalidDataException("Invalid scoreboard chunk.");
        return output.ToArray();
    }

    private static byte[] AppendTitleChunk(Layout layout, int index, byte[] appended)
    {
        Chunk chunk = layout.Chunks[index];
        byte[] original = layout.Bytes.AsSpan(checked((int)chunk.DiskOffset), chunk.DiskSize).ToArray();
        int blockSize = Read32(original, 4);
        if (blockSize < 1 || blockSize > 0x1000000) throw new InvalidDataException("Invalid scoreboard block size.");
        int oldCount = checked((chunk.LogicalSize + blockSize - 1) / blockSize);
        var blocks = new List<byte[]>();
        var logicalSizes = new List<int>();
        byte[] tail = Array.Empty<byte>();
        int offset = 16 + oldCount * 8;
        for (int i = 0; i < oldCount; ++i) {
            int diskSize = Read32(original, 16 + i * 8), logicalSize = Read32(original, 20 + i * 8);
            RequireRange(original.Length, offset, diskSize);
            byte[] disk = original.AsSpan(offset, diskSize).ToArray();
            if (i == oldCount - 1 && logicalSize < blockSize) {
                using var zlib = new ZLibStream(new MemoryStream(disk), CompressionMode.Decompress);
                tail = new byte[logicalSize]; zlib.ReadExactly(tail);
                if (zlib.ReadByte() != -1) throw new InvalidDataException("Invalid scoreboard tail block.");
            } else {
                // Every complete original block stays byte-for-byte intact.
                blocks.Add(disk); logicalSizes.Add(logicalSize);
            }
            offset += diskSize;
        }
        if (offset != original.Length) throw new InvalidDataException("Invalid scoreboard payload boundary.");
        byte[] data = tail.Concat(appended).ToArray();
        for (int cursor = 0; cursor < data.Length; cursor += blockSize) {
            int logicalSize = Math.Min(blockSize, data.Length - cursor);
            using var block = new MemoryStream();
            using (var zlib = new ZLibStream(block, CompressionLevel.SmallestSize, true))
                zlib.Write(data.AsSpan(cursor, logicalSize));
            blocks.Add(block.ToArray()); logicalSizes.Add(logicalSize);
        }
        byte[] payload = new byte[16 + blocks.Count * 8 + blocks.Sum(b => b.Length)];
        Write32(payload, 0, unchecked((int)PackageTag)); Write32(payload, 4, blockSize);
        Write32(payload, 8, blocks.Sum(b => b.Length));
        Write32(payload, 12, checked(chunk.LogicalSize + appended.Length));
        offset = 16 + blocks.Count * 8;
        for (int i = 0; i < blocks.Count; ++i) {
            Write32(payload, 16 + i * 8, blocks[i].Length);
            Write32(payload, 20 + i * 8, logicalSizes[i]);
            blocks[i].CopyTo(payload, offset); offset += blocks[i].Length;
        }
        return payload;
    }

    private static TitleCode ScoreboardTitlePrefix(int local, int shellClass, int shellField,
        int getProfile, int profileReturn, int loadoutSave, int playerTitle, int titleArgument)
    {
        TitleCode Raw(params byte[] bytes) => new(bytes, bytes.Length);
        TitleCode Join(params TitleCode[] parts) => new(parts.SelectMany(p => p.Bytes).ToArray(), parts.Sum(p => p.MemorySize));
        TitleCode Ref(int reference) => new(BitConverter.GetBytes(reference), 8);
        TitleCode Field(int property) => Join(Raw(0x01), Ref(property));
        TitleCode Context(TitleCode obj, int result, TitleCode expression) => Join(Raw(0x5e, 0x19, 0), obj,
            Raw(BitConverter.GetBytes(checked((ushort)expression.MemorySize))), Ref(result), Raw(0), expression);
        var shell = Join(Raw(0x2e), Ref(shellClass), Field(shellField));
        var profile = Context(shell, profileReturn, Join(Raw(0x1c), Ref(getProfile), Raw(0x16)));
        var loadout = Context(profile, loadoutSave, Field(loadoutSave));
        var title = Context(loadout, playerTitle, Field(playerTitle));
        var isLocal = Join(Raw(0x2d), Field(local));
        var hasLoadout = Join(Raw(0xce), loadout, Raw(0x2a, 0x16));
        var assign = Join(Raw(0x0f, 0x2b), Ref(titleArgument), title);
        int destination = 3 + isLocal.MemorySize + 3 + hasLoadout.MemorySize + assign.MemorySize;
        TitleCode Guard(TitleCode condition) => Join(Raw(0x07), Raw(BitConverter.GetBytes(checked((ushort)destination))), condition);
        return Join(Guard(isLocal), Guard(hasLoadout), assign);
    }
}
