using System.Buffers.Binary;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;

namespace RocketSwapRedirect;

internal static partial class EncryptedPackageLayout
{
    internal static byte[] RestoreTitleNameUpdate(byte[] bytes, IReadOnlyList<byte[]> keys) =>
        ApplyOwnedProductRestore(
            ApplyPaintFinishRespawn(ApplyScoreboardTitle(RestoreNativeTitleUpdates(bytes, keys), keys), keys), keys);

    // Retire both earlier PRI patches. UI refreshes can independently consume
    // replicated titles, so restoration belongs in the scoreboard data setter.
    private static byte[] RestoreNativeTitleUpdates(byte[] bytes, IReadOnlyList<byte[]> keys)
    {
        Layout original = Read(bytes, keys);
        int summary = 12;
        SkipString(bytes, ref summary);
        int nameCount = Read32(bytes, summary + 4);
        int exportCount = Read32(bytes, summary + 12);
        int exportCursor = Read32(bytes, summary + 16) - original.NameOffset;
        if (nameCount < 1 || nameCount > 1000000 || exportCount < 1 || exportCount > 1000000)
            throw new InvalidDataException("Unsupported title package tables.");
        var names = new List<string>(nameCount);
        int nameCursor = 0;
        for (int i = 0; i < nameCount; ++i) {
            int length = Read32(original.Plain, nameCursor);
            nameCursor += 4;
            int size = length < 0 ? checked(-length * 2) : length;
            RequireRange(original.Plain.Length, nameCursor, size);
            string name = length < 0
                ? Encoding.Unicode.GetString(original.Plain, nameCursor, Math.Max(0, size - 2))
                : Encoding.Latin1.GetString(original.Plain, nameCursor, Math.Max(0, size - 1));
            names.Add(name);
            nameCursor = checked(nameCursor + size + 8);
        }
        var exports = new List<(int Outer, string Name, int Size, long Offset)>(exportCount);
        for (int i = 0; i < exportCount; ++i) {
            int name = Read32(original.Plain, exportCursor + 12);
            if (name < 0 || name >= names.Count) throw new InvalidDataException("Invalid title export name.");
            exports.Add((Read32(original.Plain, exportCursor + 8), names[name],
                Read32(original.Plain, exportCursor + 32), Read64(original.Plain, exportCursor + 36)));
            int generations = Read32(original.Plain, exportCursor + 48);
            if (generations < 0 || generations > 1000000) throw new InvalidDataException("Invalid title export generations.");
            exportCursor = checked(exportCursor + 72 + generations * 4);
        }
        int Find(string name, int outer) {
            int found = 0;
            for (int i = 0; i < exports.Count; ++i) if (exports[i].Name == name && exports[i].Outer == outer) {
                if (found != 0) throw new InvalidDataException("Ambiguous title function: " + name);
                found = i + 1;
            }
            if (found == 0) throw new InvalidDataException("Missing title function: " + name);
            return found;
        }
        int pri = Find("PRI_TA", 0);
        int update = Find("UpdateTitle", pri);
        int fromLoadout = Find("UpdateTitleFromLoadout", pri);
        int sync = Find("SyncPlayerTitle", pri);
        var function = exports[update - 1];
        var syncFunction = exports[sync - 1];
        if (function.Size < 65) throw new InvalidDataException("Unsupported title function header.");
        int chunkIndex = original.Chunks.FindIndex(c => function.Offset >= c.LogicalOffset &&
            function.Offset + function.Size <= c.LogicalOffset + c.LogicalSize);
        if (chunkIndex < 0) throw new InvalidDataException("Title function crosses a compression boundary.");
        Chunk target = original.Chunks[chunkIndex];
        if (syncFunction.Offset < target.LogicalOffset ||
            syncFunction.Offset + syncFunction.Size > target.LogicalOffset + target.LogicalSize)
            throw new InvalidDataException("Title functions cross a compression boundary.");
        byte[] payload = bytes.AsSpan(checked((int)target.DiskOffset), target.DiskSize).ToArray();
        int blockSize = Read32(payload, 4);
        int count = checked((target.LogicalSize + blockSize - 1) / blockSize);
        int cursor = checked(16 + count * 8);
        var blocks = new List<byte[]>(count);
        using var logical = new MemoryStream(target.LogicalSize);
        for (int i = 0; i < count; ++i) {
            int compressed = Read32(payload, 16 + i * 8), uncompressed = Read32(payload, 20 + i * 8);
            RequireRange(payload.Length, cursor, compressed);
            byte[] disk = payload.AsSpan(cursor, compressed).ToArray();
            blocks.Add(disk);
            using var zlib = new ZLibStream(new MemoryStream(disk), CompressionMode.Decompress);
            byte[] block = new byte[uncompressed]; zlib.ReadExactly(block);
            if (zlib.ReadByte() != -1) throw new InvalidDataException("Invalid title compression boundary.");
            logical.Write(block); cursor += compressed;
        }
        byte[] data = logical.ToArray();
        int start = checked((int)(function.Offset - target.LogicalOffset));
        byte[] expected = new byte[] { 0x1c, 0, 0, 0, 0, 0x16, 0x04, 0x0b, 0x1c,
            0, 0, 0, 0, 0x16, 0x04, 0x0b, 0x4c };
        Write32(expected, 1, fromLoadout); Write32(expected, 9, sync);
        if (Read32(data, start + 40) != 25 || Read32(data, start + 44) != 17)
            throw new InvalidDataException("The installed title update script has changed. No game file was changed.");
        byte[] fixedScript = (byte[])expected.Clone(); Write32(fixedScript, 1, sync);
        int syncStart = checked((int)(syncFunction.Offset - target.LogicalOffset));
        byte[] legacySync = Convert.FromHexString(
            "0F2B50E100001CD8F8FFFF2022CF0000160F2B4FE100005E19002B50E10000130004CF0000001C06CF000001F7EDFFFF1607B3009B57042B4FE10000001F00353A0900003C09000000001A250196E00000161DFFFFFFFF161C58E10000353A0900003C09000000001A250196E000001606EE005E19002B50E10000240000000000001CF7CE000001F7EDFFFF43BC5F0000000000000000000016040B4C");
        if (syncFunction.Size != 224 || Read32(data, syncStart + 44) != legacySync.Length)
            throw new InvalidDataException("The installed title script has changed. No game file was changed.");
        int controller = Find("PlayerControllerBase_TA", 0);
        int profile = Find("Profile_TA", 0);
        int loadout = Find("ProfileLoadoutSave_TA", 0);
        int getProfile = Find("GetProfile", controller);
        // Owner is an existing imported Engine.Actor property. Validate it from
        // the native IsLocalPlayerPRI script instead of assuming a table index.
        var localFunction = exports[Find("IsLocalPlayerPRI", pri) - 1];
        int localStart = checked((int)(localFunction.Offset - target.LogicalOffset));
        RequireRange(data.Length, localStart, localFunction.Size);
        if (localFunction.Size != 123 || data[localStart + 56] != 0x01)
            throw new InvalidDataException("Unsupported local player guard.");
        int owner = Read32(data, localStart + 57);
        if (owner >= 0) throw new InvalidDataException("Invalid owner reference.");
        var code = BuildLocalTitleScript(fromLoadout, Find("IsLocalPlayerPRI", pri),
            Find("SetTitle", pri), controller, owner, getProfile,
            Find("ReturnValue", getProfile), Find("LoadoutSave", profile),
            Find("PlayerTitle", loadout), legacySync.Length);
        bool updateReady = data.AsSpan(start + 48, 17).SequenceEqual(fixedScript);
        bool syncReady = Read32(data, syncStart + 40) == code.MemorySize &&
            data.AsSpan(syncStart + 48, code.Bytes.Length).SequenceEqual(code.Bytes);
        bool updateOriginal = data.AsSpan(start + 48, 17).SequenceEqual(expected);
        bool syncOriginal = Read32(data, syncStart + 40) == 241 &&
            data.AsSpan(syncStart + 48, legacySync.Length).SequenceEqual(legacySync);
        if (updateOriginal && syncOriginal) return bytes;
        if (!updateReady && !data.AsSpan(start + 48, 17).SequenceEqual(expected))
            throw new InvalidDataException("The installed title update script has changed. No game file was changed.");
        if (!syncReady && (Read32(data, syncStart + 40) != 241 ||
            !data.AsSpan(syncStart + 48, legacySync.Length).SequenceEqual(legacySync)))
            throw new InvalidDataException("The installed title sync script has changed. No game file was changed.");
        expected.CopyTo(data, start + 48);
        Write32(data, syncStart + 40, 241);
        legacySync.CopyTo(data, syncStart + 48);
        var changedBlocks = new HashSet<int>();
        void Mark(int offset, int length) {
            for (int block = offset / blockSize; block <= (offset + length - 1) / blockSize; ++block)
                changedBlocks.Add(block);
        }
        Mark(start + 49, 4); Mark(syncStart + 40, 4); Mark(syncStart + 48, code.Bytes.Length);
        foreach (int changedBlock in changedBlocks) {
            using var output = new MemoryStream();
            using (var zlib = new ZLibStream(output, CompressionLevel.SmallestSize, true))
                zlib.Write(data.AsSpan(changedBlock * blockSize,
                    Math.Min(blockSize, data.Length - changedBlock * blockSize)));
            blocks[changedBlock] = output.ToArray();
        }
        int compressedTotal = blocks.Sum(b => b.Length);
        byte[] newPayload = new byte[checked(16 + count * 8 + compressedTotal)];
        payload.AsSpan(0, 16).CopyTo(newPayload); Write32(newPayload, 8, compressedTotal);
        cursor = 16 + count * 8;
        for (int i = 0; i < count; ++i) {
            Write32(newPayload, 16 + i * 8, blocks[i].Length);
            Write32(newPayload, 20 + i * 8, Read32(payload, 20 + i * 8));
            blocks[i].CopyTo(newPayload, cursor); cursor += blocks[i].Length;
        }
        byte[] header = (byte[])original.Plain.Clone();
        int diskOffset = checked((int)original.Chunks[0].DiskOffset);
        for (int i = 0; i < original.Chunks.Count; ++i) {
            int entry = original.TableOffset + 4 + i * original.Width;
            int size = i == chunkIndex ? newPayload.Length : original.Chunks[i].DiskSize;
            Write64(header, entry + 12, diskOffset); Write32(header, entry + 20, size);
            diskOffset = checked(diskOffset + size);
        }
        using var aes = Aes.Create(); aes.Key = original.Key;
        using var result = new MemoryStream(diskOffset);
        result.Write(bytes.AsSpan(0, original.NameOffset));
        result.Write(aes.EncryptEcb(header, PaddingMode.None));
        result.Write(bytes.AsSpan(original.GapStart, original.GapEnd - original.GapStart));
        for (int i = 0; i < original.Chunks.Count; ++i)
            if (i == chunkIndex) result.Write(newPayload);
            else result.Write(bytes.AsSpan(checked((int)original.Chunks[i].DiskOffset), original.Chunks[i].DiskSize));
        byte[] rebuilt = result.ToArray();
        Layout validated = Read(rebuilt, keys);
        RequireCompatible(original, validated); ValidatePayloads(validated);
        return rebuilt;
    }
    // UE3 stores object references in four bytes on disk and eight in the
    // loaded script. Context skips and branch destinations use loaded offsets.
    private sealed record TitleCode(byte[] Bytes, int MemorySize);
    private static TitleCode BuildLocalTitleScript(int fromLoadout, int isLocal,
        int setTitle, int controller, int owner, int getProfile, int profileReturn,
        int loadoutSave, int playerTitle, int capacity)
    {
        TitleCode Raw(params byte[] bytes) => new(bytes, bytes.Length);
        TitleCode Join(params TitleCode[] parts) => new(parts.SelectMany(p => p.Bytes).ToArray(), parts.Sum(p => p.MemorySize));
        TitleCode Ref(int reference) => new(BitConverter.GetBytes(reference), 8);
        TitleCode Call(int function, params TitleCode[] args) => Join(Raw(0x1c), Ref(function), Join(args), Raw(0x16));
        TitleCode Field(int property) => Join(Raw(0x01), Ref(property));
        TitleCode Context(TitleCode obj, int result, TitleCode expression) => Join(
            Raw(0x5e, 0x19, 0x00), obj, Raw(BitConverter.GetBytes(checked((ushort)expression.MemorySize))),
            Ref(result), Raw(0), expression);
        var ownController = Join(Raw(0x2e), Ref(controller), Field(owner));
        var ownProfile = Context(ownController, profileReturn, Call(getProfile));
        var ownLoadout = Context(ownProfile, loadoutSave, Field(loadoutSave));
        var title = Context(ownLoadout, playerTitle, Field(playerTitle));
        var nativeUpdate = Call(fromLoadout);
        var localCondition = Call(isLocal);
        var hasLoadout = Join(Raw(0xce), ownLoadout, Raw(0x2a, 0x16));
        var apply = Call(setTitle, title);
        int returnOffset = nativeUpdate.MemorySize + 3 + localCondition.MemorySize +
            3 + hasLoadout.MemorySize + apply.MemorySize;
        TitleCode Guard(TitleCode condition) => Join(Raw(0x07),
            Raw(BitConverter.GetBytes(checked((ushort)returnOffset))), condition);
        var body = Join(nativeUpdate, Guard(localCondition), Guard(hasLoadout), apply, Raw(0x04, 0x0b));
        if (body.Bytes.Length + 1 > capacity) throw new InvalidDataException("Local title script exceeds its reserved space.");
        return Join(body, Raw(Enumerable.Repeat((byte)0x0b, capacity - body.Bytes.Length - 1).ToArray()), Raw(0x4c));
    }

}
