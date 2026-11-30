using System.Text;

namespace RocketSwap.Textures;

internal static partial class DecalPatcher
{
    // Read tagged UE3 properties and the actual mip table. Equal byte counts can
    // represent different formats/dimensions; scanning for offsets cannot tell them apart.
    private static TextureExport ReadTextureMetadata(byte[] data, string name, int start, int size)
    {
        int count = BitConverter.ToInt32(data, 25), position = BitConverter.ToInt32(data, 29);
        var names = new List<string>();
        for (int i = 0; i < count; i++) { names.Add(ReadFString(data, ref position)); position += 8; }
        int limit = checked(start + size);
        if (start < 0 || limit > data.Length) throw new InvalidDataException("Texture export is out of bounds.");
        string NameAt(int offset) {
            if (offset < start || offset + 8 > limit) throw new InvalidDataException("Truncated texture property.");
            int index = BitConverter.ToInt32(data, offset);
            if (index < 0 || index >= names.Count || BitConverter.ToInt32(data, offset + 4) != 0)
                throw new InvalidDataException("Invalid texture property name.");
            return names[index];
        }
        for (int prefix = 0; prefix <= 16; prefix += 4) {
            try {
                position = start + prefix;
                string? format = null, cache = null;
                int tags = 0;
                while (true) {
                    string property = NameAt(position); position += 8;
                    if (property == "None") break;
                    if (++tags > 200) throw new InvalidDataException();
                    string type = NameAt(position); position += 8;
                    int bytes = BitConverter.ToInt32(data, position); position += 8; // size + array index
                    if (bytes < 0 || bytes > limit - position) throw new InvalidDataException();
                    if (type == "StructProperty" || type == "ByteProperty") position += 8;
                    if (type == "BoolProperty") position++;
                    if (property == "Format" && type == "ByteProperty" && bytes == 8) format = NameAt(position);
                    if (property == "TextureFileCacheName" && type == "NameProperty" && bytes == 8) cache = NameAt(position);
                    position += bytes;
                }
                string encoding = format switch {
                    "PF_DXT1" => "DXT1", "PF_DXT5" => "DXT5",
                    "PF_A8R8G8B8" => "A8R8G8B8", "PF_BC7" => "BC7",
                    _ => throw new InvalidDataException("Unsupported texture format: " + format)
                };
                position += 12; // source-art bulk data
                int mipCount = BitConverter.ToInt32(data, position); position += 4;
                if (mipCount < 1 || mipCount > 32) throw new InvalidDataException("Invalid texture mip count.");
                var texture = new TextureExport { ExportName = name, TfcName = cache };
                for (int i = 0; i < mipCount; i++) {
                    if (position + 12 > limit) throw new InvalidDataException();
                    int flags = BitConverter.ToInt32(data, position);
                    int rawSize = BitConverter.ToInt32(data, position + 4);
                    int diskSize = BitConverter.ToInt32(data, position + 8);
                    int diskOffset = position + 8;
                    position += 12;
                    bool external = (flags & 3) == 3;
                    var mip = new TextureMip { DiskSize = rawSize, MemSize = diskSize, Format = encoding,
                        MSizeAbs = diskOffset, InlineOffset = -1 };
                    if (external) {
                        if (string.IsNullOrEmpty(cache) || position + 8 > limit) throw new InvalidDataException();
                        mip.Off64Abs = position; mip.TfcOff = BitConverter.ToInt64(data, position); position += 8;
                    } else {
                        // Only raw inline mips are supported; never silently leave old small mips behind.
                        if ((flags & 3) != 0 || diskSize != rawSize || diskSize < 0 || diskSize > limit - position)
                            throw new InvalidDataException("Unsupported inline texture compression.");
                        mip.InlineOffset = position; position += diskSize;
                    }
                    if (position + 8 > limit) throw new InvalidDataException();
                    mip.Width = BitConverter.ToInt32(data, position);
                    mip.Height = BitConverter.ToInt32(data, position + 4); position += 8;
                    if (mip.Width < 1 || mip.Height < 1 || mip.Width > 8192 || mip.Height > 8192)
                        throw new InvalidDataException("Invalid texture dimensions.");
                    int expected = encoding == "A8R8G8B8" ? checked(mip.Width * mip.Height * 4)
                        : checked(((mip.Width + 3) / 4) * ((mip.Height + 3) / 4) * (encoding == "DXT1" ? 8 : 16));
                    if (expected != rawSize) throw new InvalidDataException("Texture mip format/size mismatch.");
                    texture.Mips.Add(mip);
                }
                return texture;
            } catch (Exception error) when (error is InvalidDataException || error is ArgumentException || error is OverflowException) { }
        }
        throw new InvalidDataException("Could not safely read texture metadata: " + name);
    }
}
