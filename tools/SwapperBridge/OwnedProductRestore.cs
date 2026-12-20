using System.Security.Cryptography;
using System.Text;

namespace RocketSwapRedirect;

internal static partial class EncryptedPackageLayout
{
    // PRI_TA.ValidateReplicatedLoadout puts the local player's own item (and
    // its attributes, such as Painted) back over the server's copy only when
    //   OnlineProduct != None && ServerProductID != OnlineProduct.ProductID &&
    //   IsProductIDProhibited(ID) && CanShowForOwningClient(ID).
    // A painted slot default (a Black Standard boost, painted OEM wheels) has
    // the same ID on the server, so the paint was never restored and the car
    // showed the stock item. The match server validates loadouts against its
    // own catalog, so a client-side replacement ID cannot make them differ.
    //
    // The ID check is the expression NotEqual_IntInt(Server, Local). Changing
    // its native to Or_IntInt makes it Server | Local, which is non-zero for
    // any real product, so the check always passes. The script keeps its size,
    // branches and skips; the prohibited/show-for-owning-client checks still
    // limit the restore to items RocketSwap armed. Remote PRIs return before
    // the loop (no local OnlinePlayer), so opponents are never changed.
    private const int OwnedRestoreCheckOffset = 371;
    private const byte NotEqualIntInt = 0x9b, OrIntInt = 0x9e;
    private const string OwnedRestoreStockHash = "625490FAEFE83D6D570D3E34AF2769D8EF86C0A8BC2176795B34D035EE72375E";

    private static byte[] ApplyOwnedProductRestore(byte[] bytes, IReadOnlyList<byte[]> keys)
    {
        Layout layout = Read(bytes, keys);
        int summary = 12; SkipString(bytes, ref summary);
        int nameCount = Read32(bytes, summary + 4), exportCount = Read32(bytes, summary + 12);
        var names = new List<string>(nameCount);
        int cursor = 0;
        for (int i = 0; i < nameCount; ++i) {
            int length = Read32(layout.Plain, cursor); cursor += 4;
            int size = length < 0 ? checked(-length * 2) : length;
            RequireRange(layout.Plain.Length, cursor, size);
            names.Add(length < 0
                ? Encoding.Unicode.GetString(layout.Plain, cursor, Math.Max(0, size - 2))
                : Encoding.Latin1.GetString(layout.Plain, cursor, Math.Max(0, size - 1)));
            cursor = checked(cursor + size + 8);
        }
        var exports = new List<TitleExport>(exportCount);
        cursor = Read32(bytes, summary + 16) - layout.NameOffset;
        for (int i = 0; i < exportCount; ++i) {
            exports.Add(new(Read32(layout.Plain, cursor + 8), names[Read32(layout.Plain, cursor + 12)],
                Read32(layout.Plain, cursor + 32), Read64(layout.Plain, cursor + 36), cursor));
            int generations = Read32(layout.Plain, cursor + 48);
            if (generations < 0 || generations > 1000000) throw new InvalidDataException("Invalid owned-item export table.");
            cursor = checked(cursor + 72 + generations * 4);
        }
        int Find(string name, int outer) {
            var matches = exports.Select((e, i) => (e, i)).Where(x => x.e.Name == name && x.e.Outer == outer).ToArray();
            return matches.Length == 1 ? matches[0].i + 1 : 0;
        }
        int pri = Find("PRI_TA", 0);
        int validate = pri == 0 ? 0 : Find("ValidateReplicatedLoadout", pri);
        // Cosmetic only: a game build without this exact function keeps its
        // stock script, and titles and paint finishes still prepare.
        if (validate == 0) return bytes;
        TitleExport export = exports[validate - 1];
        int containing = layout.Chunks.FindIndex(c => export.Offset >= c.LogicalOffset &&
            export.Offset + export.Size <= c.LogicalOffset + c.LogicalSize);
        if (containing < 0) return bytes;
        byte[] function = InflateTitleChunk(layout, containing)
            .AsSpan(checked((int)(export.Offset - layout.Chunks[containing].LogicalOffset)), export.Size).ToArray();
        const int scriptSize = 708;
        if (function.Length != 775 || Read32(function, 40) != 1104 || Read32(function, 44) != scriptSize) return bytes;
        byte[] script = function.AsSpan(48, scriptSize).ToArray();
        byte check = script[OwnedRestoreCheckOffset];
        script[OwnedRestoreCheckOffset] = NotEqualIntInt;
        if (!Convert.ToHexString(SHA256.HashData(script)).Equals(OwnedRestoreStockHash, StringComparison.Ordinal)) return bytes;
        if (check == OrIntInt) return bytes;
        if (check != NotEqualIntInt) return bytes;

        byte[] replacement = (byte[])function.Clone();
        replacement[48 + OwnedRestoreCheckOffset] = OrIntInt;
        int last = layout.Chunks.Count - 1; var lastChunk = layout.Chunks[last];
        byte[] payload = AppendTitleChunk(layout, last, replacement);
        byte[] header = (byte[])layout.Plain.Clone();
        Write32(header, export.TableEntry + 32, replacement.Length);
        Write64(header, export.TableEntry + 36, lastChunk.LogicalOffset + lastChunk.LogicalSize);
        int entry = layout.TableOffset + 4 + last * layout.Width;
        Write32(header, entry + 8, checked(lastChunk.LogicalSize + replacement.Length));
        Write32(header, entry + 20, payload.Length);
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
}
