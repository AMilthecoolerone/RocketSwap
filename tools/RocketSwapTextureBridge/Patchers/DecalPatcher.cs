using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using BCnEncoder.Encoder;
using BCnEncoder.Shared;

namespace RocketSwap.Textures;

[Obfuscation(Exclude = false)]
internal static partial class DecalPatcher
{
	private record UpkHeaderFields(int Ths, int No, int Gs, int Ccio, int DependsOffset);

	internal record UpkChunkInfo(long UncOff, int UncSz, long CmpOff, int CmpSz);

	internal class TextureMip
	{
		public long TfcOff;

		public int DiskSize;

		public int MemSize;

		public string Format = "DXT5";

		public int Off64Abs;

		public int MSizeAbs;

		public bool LegacyOffset;
        public int Width, Height;
        public int InlineOffset = -1;
	}

	internal class TextureExport
	{
		public string ExportName = "";

		public string? TfcName;

		public List<TextureMip> Mips = new List<TextureMip>();
	}

	public class DecalZipEntry
	{
		public string PackName = "";

		public int BodyId;

		public int? SkinId;

		public Dictionary<string, byte[]> Fields = new Dictionary<string, byte[]>();

		public Dictionary<string, string> FieldLabels = new Dictionary<string, string>();

		public string ManifestKey = "";
        public bool OpaqueArtwork;
        public bool BodyTextureMode;
	}

	private const uint Magic = 2653586369u;

	private const int BlockSize = 131072;

	private static readonly byte[] DefaultAesKey = new byte[32]
	{
		199, 223, 107, 19, 37, 42, 204, 113, 71, 187,
		81, 201, 138, 215, 227, 75, 127, 229, 0, 183,
		127, 165, 250, 178, 147, 226, 242, 78, 107, 23,
		231, 121
	};

	private static readonly Dictionary<int, string> BodyUpkMap = new Dictionary<int, string> { [4284] = "body_grain_SF.upk" };

	private static readonly Dictionary<int, Dictionary<string, string>> StartupUpkFieldOverrides = new Dictionary<int, Dictionary<string, string>> { [23] = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
	{
		["diffuse"] = "Pepe_Body_D",
		["1_diffuse_skin"] = "Pepe_Body_D",
		["curvaturepack"] = "Body_Octane_Curvature_New",
		["blankskin"] = "Pepe_Body_BlankSkin"
		,["chassisdiffuse"] = "Chasis_Pepe_D"
	} };

	private static List<byte[]>? _cachedKeys;

	private static readonly string[] TechnicalFieldHints = new string[5] { "mask", "normal", "curvature", "emissive", "detail" };

	private static readonly Dictionary<string, string[]> FieldExportKeywords = new Dictionary<string, string[]>
	{
		["diffuse"] = new string[3] { "_d", "_diffuse", "_basecolor" },
		["1_diffuse_skin"] = new string[3] { "_d", "_diffuse", "_basecolor" },
		["curvaturepack"] = new string[1] { "curvature" },
		["masks"] = new string[2] { "mask", "_rgb" },
		["bodymasks"] = new string[2] { "mask", "_rgb" },
		["2_diffuse_skin_mask"] = new string[2] { "mask", "_rgb" },
		["normal"] = new string[2] { "_n", "_normal" },
		["f1detailnormal"] = new string[2] { "detailnormal", "detail_n" },
		["f2detailnormal"] = new string[2] { "detailnormal", "detail_n" },
		["detail_emissive"] = new string[2] { "emissive", "_e" },
		["trimsheet"] = new string[1] { "_logo" }
		,["blankskin_custom"] = new string[1] { "blankskin" }
		,["blankskin"] = new string[1] { "blankskin" }
	};

	private static readonly (string Token, string[] Keywords)[] KeywordTokens = new(string, string[])[8]
	{
		("diffuse", new string[3] { "_d", "_diffuse", "_basecolor" }),
		("curvature", new string[1] { "curvature" }),
		("normal", new string[2] { "_n", "_normal" }),
		("mask", new string[2] { "mask", "_rgb" }),
		("emissive", new string[2] { "emissive", "_e" }),
		("pbr", new string[1] { "pbr" }),
		("metallic", new string[2] { "metallic", "pbr" }),
		("roughness", new string[2] { "roughness", "pbr" })
	};

	private static readonly string[] SkinVariantHints = new string[2] { "skin", "esport" };

	private static readonly string[] NonDiffuseHints = new string[17]
	{
		"mask", "rgb", "normal", "curvature", "emissive", "pbr", "metallic", "roughness", "guide", "autouni",
		"bevel", "specular", "gloss", "cavity", "_ao", "clut", "logo"
	};

	private static readonly byte[] BlackDxt5Block = new byte[16]
	{
		255, 255, 0, 0, 0, 0, 0, 0, 1, 0,
		0, 0, 85, 85, 85, 85
	};

	private static readonly Regex RegionBakRe = new Regex("^(.+)_(\\d+)_(tfc|upk)\\.bin$");

	private static readonly Regex AppendLenRe = new Regex("^(.+)_APPENDLEN\\.txt$");

	private static TextureExport? ResolveTextureForField(int bodyId, string fieldKey, List<TextureExport> textures, string? excludeExport, bool skinSpecificUpk, bool requireStockBody = false)
	{
        if (!skinSpecificUpk && StartupUpkFieldOverrides.TryGetValue(bodyId, out var knownFields) && knownFields.TryGetValue(fieldKey, out var knownName))
            return textures.FirstOrDefault(t => string.Equals(t.ExportName, knownName, StringComparison.OrdinalIgnoreCase));
        if (!skinSpecificUpk && fieldKey == "chassisdiffuse") {
            var chassis = textures.Where(t => t.ExportName != excludeExport &&
                (t.ExportName.Contains("chassis", StringComparison.OrdinalIgnoreCase) || t.ExportName.Contains("chasis", StringComparison.OrdinalIgnoreCase)) &&
                (t.ExportName.EndsWith("_D", StringComparison.OrdinalIgnoreCase) || t.ExportName.EndsWith("_Diffuse", StringComparison.OrdinalIgnoreCase) || t.ExportName.EndsWith("_BaseColor", StringComparison.OrdinalIgnoreCase))).ToArray();
            if (chassis.Length == 1) return chassis[0];
            if (chassis.Length > 1) throw new InvalidDataException("This car has multiple chassis textures; no texture was guessed.");
            return null;
        }
		if (StartupUpkFieldOverrides.TryGetValue(bodyId, out Dictionary<string, string> value) && value.TryGetValue(fieldKey, out var pinnedName))
		{
			TextureExport textureExport = textures.FirstOrDefault((TextureExport t) => !string.Equals(t.ExportName, excludeExport, StringComparison.OrdinalIgnoreCase) && string.Equals(t.ExportName, pinnedName, StringComparison.OrdinalIgnoreCase));
			if (textureExport != null)
			{
				return textureExport;
			}
		}
        if (!skinSpecificUpk && fieldKey == "diffuse") {
            var body = textures.Where(t => t.ExportName != excludeExport && t.ExportName.Contains("body", StringComparison.OrdinalIgnoreCase) &&
                !t.ExportName.Contains("skin", StringComparison.OrdinalIgnoreCase) && !t.ExportName.Contains("chassis", StringComparison.OrdinalIgnoreCase) && !t.ExportName.Contains("chasis", StringComparison.OrdinalIgnoreCase) &&
                (t.ExportName.EndsWith("_D", StringComparison.OrdinalIgnoreCase) || t.ExportName.EndsWith("_Diffuse", StringComparison.OrdinalIgnoreCase) || t.ExportName.EndsWith("_BaseColor", StringComparison.OrdinalIgnoreCase))).ToArray();
            if (body.Length == 1) return body[0];
            if (body.Length > 1) throw new InvalidDataException("This car has multiple body textures; no texture was guessed.");
            if (requireStockBody) {
                var diffuse = textures.Where(t => t.ExportName != excludeExport &&
                    !NonDiffuseHints.Any(h => t.ExportName.Contains(h, StringComparison.OrdinalIgnoreCase)) &&
                    !new[]{"skin", "chassis", "chasis", "wheel", "glass", "trim"}.Any(h => t.ExportName.Contains(h, StringComparison.OrdinalIgnoreCase)) &&
                    (t.ExportName.EndsWith("_D", StringComparison.OrdinalIgnoreCase) || t.ExportName.EndsWith("_Diffuse", StringComparison.OrdinalIgnoreCase) || t.ExportName.EndsWith("_BaseColor", StringComparison.OrdinalIgnoreCase))).ToArray();
                if (diffuse.Length > 1) throw new InvalidDataException("This car's body diffuse could not be resolved uniquely.");
                return diffuse.SingleOrDefault();
            }
        }
		return MatchTextureForField(fieldKey, textures, excludeExport, skinSpecificUpk);
	}

	private static List<byte[]> GetAllKeys()
	{
		if (_cachedKeys != null)
		{
			return _cachedKeys;
		}
		List<byte[]> list = new List<byte[]> { DefaultAesKey };
		try
		{
			string text = EmbeddedFiles.ReadAllText("assets/upk_keys.txt");
			if (text != null)
			{
				string[] array = text.Split('\n');
				for (int i = 0; i < array.Length; i++)
				{
					string text2 = array[i].Trim();
					if (text2.Length == 0)
					{
						continue;
					}
					try
					{
						byte[] array2 = Convert.FromBase64String(text2);
						if (array2.Length == 32)
						{
							list.Add(array2);
						}
					}
					catch
					{
					}
				}
			}
		}
		catch
		{
		}
		_cachedKeys = list;
		return list;
	}

	private static byte[] AesEcbDecrypt(byte[] data, byte[] key)
	{
		using Aes aes = Aes.Create();
		aes.Key = key;
		aes.Mode = CipherMode.ECB;
		aes.Padding = PaddingMode.None;
		using ICryptoTransform cryptoTransform = aes.CreateDecryptor();
		return cryptoTransform.TransformFinalBlock(data, 0, data.Length);
	}

	private static byte[] AesEcbEncrypt(byte[] data, byte[] key)
	{
		using Aes aes = Aes.Create();
		aes.Key = key;
		aes.Mode = CipherMode.ECB;
		aes.Padding = PaddingMode.None;
		using ICryptoTransform cryptoTransform = aes.CreateEncryptor();
		return cryptoTransform.TransformFinalBlock(data, 0, data.Length);
	}

	private static UpkHeaderFields ReadUpkHeaderFields(byte[] raw)
	{
		UpkHeaderCommon.Fields fields = UpkHeaderCommon.Read(raw);
		return new UpkHeaderFields(fields.Ths, fields.No, fields.Gs, fields.Ccio, fields.Depends);
	}

	private static byte[] ResolveAesKey(byte[] raw)
	{
		UpkHeaderFields upkHeaderFields = ReadUpkHeaderFields(raw);
		int num = (upkHeaderFields.Ths - upkHeaderFields.Gs - upkHeaderFields.No + 15) & -16;
		if (upkHeaderFields.No + num > raw.Length)
		{
			throw new InvalidDataException("File too short for encrypted region");
		}
		byte[] subArray = raw[upkHeaderFields.No..(upkHeaderFields.No + num)];
		foreach (byte[] allKey in GetAllKeys())
		{
			if (upkHeaderFields.Ccio + 8 <= num)
			{
				byte[] value;
				try
				{
					value = AesEcbDecrypt(subArray, allKey);
				}
				catch
				{
					continue;
				}
				int num2 = BitConverter.ToInt32(value, upkHeaderFields.Ccio);
				if (num2 >= 1 && num2 < 1000 && BitConverter.ToInt32(value, upkHeaderFields.Ccio + 4) == upkHeaderFields.DependsOffset)
				{
					return allKey;
				}
			}
		}
		throw new InvalidDataException($"No known AES key works for this UPK (tried {GetAllKeys().Count} keys). " + "File corrupted or a new key not present in upk_keys.txt.");
	}

	private static (byte[] Dec, byte[] Key, List<UpkChunkInfo> Chunks) DecompressUpk(byte[] raw, byte[]? key = null)
	{
		if (key == null)
		{
			key = ResolveAesKey(raw);
		}
		UpkHeaderFields upkHeaderFields = ReadUpkHeaderFields(raw);
		int num = (upkHeaderFields.Ths - upkHeaderFields.Gs - upkHeaderFields.No + 15) & -16;
		if (upkHeaderFields.No + num > raw.Length)
		{
			throw new InvalidDataException("File too short for encrypted region");
		}
		byte[] array = AesEcbDecrypt(raw[upkHeaderFields.No..(upkHeaderFields.No + num)], key);
		int num2 = BitConverter.ToInt32(array, upkHeaderFields.Ccio);
		int num3 = UpkHeaderCommon.DetectChunkStride(array, upkHeaderFields.Ccio, num2);
		int num4 = upkHeaderFields.Ccio + 4;
		List<UpkChunkInfo> list = new List<UpkChunkInfo>(num2);
		for (int i = 0; i < num2; i++)
		{
			long uncOff = BitConverter.ToInt64(array, num4);
			int uncSz = BitConverter.ToInt32(array, num4 + 8);
			long cmpOff = BitConverter.ToInt64(array, num4 + 12);
			int cmpSz = BitConverter.ToInt32(array, num4 + 20);
			list.Add(new UpkChunkInfo(uncOff, uncSz, cmpOff, cmpSz));
			num4 += num3;
		}
		long val;
		if (list.Count <= 0)
		{
			val = upkHeaderFields.Ths;
		}
		else
		{
			val = list[list.Count - 1].UncOff + list[list.Count - 1].UncSz;
		}
		byte[] array2 = new byte[Math.Max(val, upkHeaderFields.Ths)];
		Buffer.BlockCopy(raw, 0, array2, 0, upkHeaderFields.No);
		Buffer.BlockCopy(array, 0, array2, upkHeaderFields.No, num);
		foreach (UpkChunkInfo item4 in list)
		{
			long num5 = item4.CmpOff + 12;
			int num6 = BitConverter.ToInt32(raw, (int)num5);
			num5 += 4;
			int num7 = BitConverter.ToInt32(raw, (int)item4.CmpOff + 4);
			int num8 = (num6 + num7 - 1) / num7;
			(int, int)[] array3 = new(int, int)[num8];
			for (int j = 0; j < num8; j++)
			{
				int item = BitConverter.ToInt32(raw, (int)num5);
				num5 += 4;
				int item2 = BitConverter.ToInt32(raw, (int)num5);
				num5 += 4;
				array3[j] = (item, item2);
			}
			long num9 = item4.UncOff;
			(int, int)[] array4 = array3;
			for (int k = 0; k < array4.Length; k++)
			{
				int item3 = array4[k].Item1;
				byte[] array5 = BallPatcher.ZlibDecompress(raw, (int)num5, item3);
				Buffer.BlockCopy(array5, 0, array2, (int)num9, array5.Length);
				num5 += item3;
				num9 += array5.Length;
			}
		}
		return (Dec: array2, Key: key, Chunks: list);
	}

	private static string ReadFString(byte[] data, ref int pos)
	{
		int num = BitConverter.ToInt32(data, pos);
		pos += 4;
		if (num == 0)
		{
			return "";
		}
		if (num < 0)
		{
			int num2 = -num;
			string result = Encoding.Unicode.GetString(data, pos, num2 * 2 - 2);
			pos += num2 * 2;
			return result;
		}
		string result2 = Encoding.Latin1.GetString(data, pos, num - 1);
		pos += num;
		return result2;
	}

	private static List<TextureExport> ParseBulkDataSafe(byte[] dec, string? gameDir = null)
	{
		try
		{
			return ParseBulkData(dec, gameDir);
		}
		catch
		{
			return ParseBulkDataByteScan(dec, gameDir);
		}
	}

    public static void PrepareGaragePackage(string source, string destination)
    {
        if (Path.GetFullPath(source).Equals(Path.GetFullPath(destination), StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("Garage output must be a separate cache file.");
        var (data, _, _) = DecompressUpk(File.ReadAllBytes(source));
        int folderLength = BitConverter.ToInt32(data, 12);
        int flagsOffset = checked(16 + (folderLength < 0 ? -folderLength * 2 : folderLength));
        uint flags = BitConverter.ToUInt32(data, flagsOffset);
        BitConverter.GetBytes(flags & ~0x02000008u).CopyTo(data, flagsOffset);
        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(destination))!);
        File.WriteAllBytes(destination, data);
    }

    // Garage extraction reads package/cache data and writes only to its output directory.
    public static Dictionary<string, string> ExportGarageTextures(string package, string cooked, string output, string[]? names = null)
    {
        var (data, _, _) = DecompressUpk(File.ReadAllBytes(package));
        var textures = ParseBulkDataSafe(data, cooked);
        Directory.CreateDirectory(output);
        var exported = new Dictionary<string, string>();
        foreach (var texture in textures)
        {
            if (names != null && !names.Contains(texture.ExportName, StringComparer.OrdinalIgnoreCase)) continue;
            if (string.IsNullOrEmpty(texture.TfcName)) continue;
            var cache = Path.Combine(cooked, Path.GetFileName(texture.TfcName) + ".tfc");
            if (!File.Exists(cache)) continue;
            foreach (var mip in texture.Mips.OrderByDescending(m => m.DiskSize))
            {
                try
                {
                    int side = (int)Math.Sqrt(mip.Format == "DXT1" ? mip.DiskSize * 2 : mip.Format == "A8R8G8B8" ? mip.DiskSize / 4 : mip.DiskSize);
                    if (side < 4 || side > 2048) continue;
                    using var stream = File.OpenRead(cache);
                    if (mip.TfcOff < 0 || mip.TfcOff + mip.MemSize > stream.Length || mip.MemSize > 32 * 1024 * 1024) continue;
                    stream.Position = mip.TfcOff;
                    using var reader = new BinaryReader(stream);
                    if (reader.ReadUInt32() != Magic) continue;
                    int blockSize = reader.ReadInt32(); reader.ReadInt32(); int rawSize = reader.ReadInt32();
                    if (blockSize <= 0 || rawSize != mip.DiskSize) continue;
                    int count = (rawSize + blockSize - 1) / blockSize;
                    if (count > 4096) continue;
                    var sizes = new (int Packed, int Raw)[count];
                    for (int i = 0; i < count; i++) sizes[i] = (reader.ReadInt32(), reader.ReadInt32());
                    using var raw = new MemoryStream();
                    foreach (var size in sizes)
                    {
                        if (size.Packed < 0 || size.Packed > mip.MemSize) throw new InvalidDataException();
                        byte[] packed = reader.ReadBytes(size.Packed);
                        byte[] block = BallPatcher.ZlibDecompress(packed, 0, packed.Length);
                        if (block.Length != size.Raw) throw new InvalidDataException();
                        raw.Write(block);
                    }
                    if (raw.Length != rawSize) continue;
                    byte[] pixels;
                    if (mip.Format == "A8R8G8B8") pixels = raw.ToArray();
                    else
                    {
                        var colors = new BCnEncoder.Decoder.BcDecoder().DecodeRaw(raw.ToArray(), side, side,
                            mip.Format == "DXT1" ? CompressionFormat.Bc1 : CompressionFormat.Bc3);
                        pixels = new byte[side * side * 4];
                        for (int i = 0; i < colors.Length; i++)
                        { pixels[i*4] = colors[i].b; pixels[i*4+1] = colors[i].g; pixels[i*4+2] = colors[i].r; pixels[i*4+3] = colors[i].a; }
                    }
                    using var bitmap = new Bitmap(side, side, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
                    var bits = bitmap.LockBits(new Rectangle(0, 0, side, side), ImageLockMode.WriteOnly, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
                    try { Marshal.Copy(pixels, 0, bits.Scan0, pixels.Length); } finally { bitmap.UnlockBits(bits); }
                    string name = string.Concat(texture.ExportName.Select(c => char.IsLetterOrDigit(c) || c == '_' ? c : '_'));
                    string destination = Path.Combine(output, name + ".png");
                    bitmap.Save(destination, ImageFormat.Png); exported[texture.ExportName] = destination;
                    break;
                }
                catch (Exception) { /* Try a smaller valid mip. */ }
            }
        }
        return exported;
    }

	private static List<TextureExport> ParseBulkDataByteScan(byte[] dec, string? gameDir = null)
	{
		int num = BitConverter.ToInt32(dec, 25);
		int num2 = BitConverter.ToInt32(dec, 29);
		int num3 = BitConverter.ToInt32(dec, 37);
		int num4 = BitConverter.ToInt32(dec, 41);
		int num5 = BitConverter.ToInt32(dec, 45);
		List<string> list = new List<string>(num);
		int pos = num2;
		for (int i = 0; i < num; i++)
		{
			list.Add(ReadFString(dec, ref pos));
			pos += 8;
		}
		Dictionary<int, string> dictionary = new Dictionary<int, string>();
		Regex regex = new Regex("^Textures\\d*$");
		for (int j = 0; j < list.Count; j++)
		{
			if (regex.IsMatch(list[j]))
			{
				dictionary[j] = list[j];
			}
		}
		int[] array = new int[num4];
		pos = num5;
		for (int k = 0; k < num4; k++)
		{
			pos += 8;
			pos += 8;
			pos += 4;
			array[k] = BitConverter.ToInt32(dec, pos);
			pos += 4;
			pos += 4;
		}
		int? num6 = null;
		for (int l = 0; l < num4; l++)
		{
			int num7 = array[l];
			if (num7 >= 0 && num7 < list.Count && list[num7] == "Texture2D")
			{
				num6 = -(l + 1);
				break;
			}
		}
		if (!num6.HasValue)
		{
			throw new InvalidDataException("Texture2D class not found in import table");
		}
		List<(string, int, int)> list2 = new List<(string, int, int)>();
		HashSet<int> hashSet = new HashSet<int>();
		int value = num6.Value;
		for (int m = num3; m <= dec.Length - 40; m += 4)
		{
			if (BitConverter.ToInt32(dec, m) != value)
			{
				continue;
			}
			int num8 = BitConverter.ToInt32(dec, m + 12);
			if (num8 >= 0 && num8 < list.Count)
			{
				int num9 = BitConverter.ToInt32(dec, m + 32);
				int num10 = BitConverter.ToInt32(dec, m + 36);
				if (num10 > 0 && num10 < dec.Length && num9 > 0 && num9 < 50000000 && num10 + num9 <= dec.Length && hashSet.Add(num10))
				{
					list2.Add((list[num8], num10, num9));
				}
			}
		}
		return ExtractTextureMipsFromExports(dec, list2, dictionary, gameDir);
	}

	private static List<TextureMip> SanitizeMipChain(List<TextureMip> mips)
	{
		List<TextureMip> list = new List<TextureMip>();
		foreach (TextureMip mip in mips)
		{
			if (list.Count > 0)
			{
				if (mip.Format != list[0].Format)
				{
					break;
				}
				if (mip.MemSize >= list[list.Count - 1].MemSize)
				{
					break;
				}
				if (mip.DiskSize >= list[list.Count - 1].DiskSize)
				{
					break;
				}
			}
			list.Add(mip);
		}
		return list;
	}

	private static string? ReadTextureFormatProperty(byte[] dec, int srlOff, int srlSz)
	{
		try
		{
			int num = BitConverter.ToInt32(dec, 25);
			int num2 = BitConverter.ToInt32(dec, 29);
			List<string> list = new List<string>(num);
			int pos = num2;
			for (int i = 0; i < num; i++)
			{
				list.Add(ReadFString(dec, ref pos));
				pos += 8;
			}
			int num3 = list.IndexOf("Format");
			int num4 = list.IndexOf("ByteProperty");
			if (num3 < 0 || num4 < 0)
			{
				return null;
			}
			int num5 = Math.Min(srlOff + srlSz, dec.Length) - 40;
			for (int j = srlOff; j <= num5; j += 4)
			{
				if (BitConverter.ToInt32(dec, j) != num3 || BitConverter.ToInt32(dec, j + 4) != 0 || BitConverter.ToInt32(dec, j + 8) != num4 || BitConverter.ToInt32(dec, j + 12) != 0 || BitConverter.ToInt32(dec, j + 16) != 8 || BitConverter.ToInt32(dec, j + 20) != 0)
				{
					continue;
				}
				int num6 = BitConverter.ToInt32(dec, j + 24);
				if (num6 < 0 || num6 >= list.Count)
				{
					continue;
				}
				int num7 = BitConverter.ToInt32(dec, j + 32);
				if (num7 >= 0 && num7 < list.Count)
				{
					string text = list[num7];
					if (text.StartsWith("PF_", StringComparison.Ordinal))
					{
						return text;
					}
				}
			}
		}
		catch
		{
		}
		return null;
	}

    private static List<TextureExport> ExtractTextureMipsFromExports(byte[] dec, List<(string Name, int SrlOff, int SrlSz)> texExports, Dictionary<int, string> tfcNameIndices, string? gameDir = null)
    {
        var textures = new List<TextureExport>();
        foreach (var export in texExports) {
            try { textures.Add(ReadTextureMetadata(dec, export.Name, export.SrlOff, export.SrlSz)); }
            catch (InvalidDataException) { /* Unsupported auxiliary textures are never patched. */ }
        }
        return textures;
    }

	private static List<TextureMip> ScanLegacyTfcMips(byte[] dec, int sOff, int sSz, string? tfcName, string? gameDir)
	{
		List<TextureMip> list = new List<TextureMip>();
		if (string.IsNullOrEmpty(tfcName) || string.IsNullOrEmpty(gameDir))
		{
			return list;
		}
		string text = Path.Combine(gameDir, tfcName + ".tfc");
		if (!File.Exists(text))
		{
			return list;
		}
		long length;
		try
		{
			length = new FileInfo(text).Length;
		}
		catch
		{
			return list;
		}
		FileStream fileStream = null;
		try
		{
			HashSet<uint> hashSet = new HashSet<uint>();
			byte[] array = new byte[16];
			for (int i = 0; i <= sSz - 8; i++)
			{
				uint num = BitConverter.ToUInt32(dec, sOff + i + 4);
				if (num <= 65536 || num + 16 > length)
				{
					continue;
				}
				int num2 = BitConverter.ToInt32(dec, sOff + i);
				if (num2 <= 0 || num2 > 50000000 || !hashSet.Add(num))
				{
					continue;
				}
				if (fileStream == null)
				{
					fileStream = File.OpenRead(text);
				}
				fileStream.Seek(num, SeekOrigin.Begin);
				if (fileStream.Read(array, 0, 16) >= 16 && BitConverter.ToUInt32(array, 0) == 2653586369u)
				{
					int num3 = BitConverter.ToInt32(array, 12);
					int num4 = (int)Math.Sqrt((double)num3 / 4.0);
					bool flag = num3 % 4 == 0 && num4 > 0 && (long)num4 * (long)num4 * 4 == num3;
					int num5 = (int)Math.Sqrt(num3);
					bool flag2 = num5 > 0 && num5 * num5 == num3;
					int num6 = (int)Math.Sqrt((long)num3 * 2L);
					bool flag3 = !flag && !flag2 && num6 > 0 && num6 * num6 == num3 * 2;
					if (flag || flag2 || flag3)
					{
						list.Add(new TextureMip
						{
							TfcOff = num,
							DiskSize = num3,
							MemSize = num2,
							Format = (flag ? "A8R8G8B8" : (flag2 ? "DXT5" : "DXT1")),
							Off64Abs = sOff + i + 4,
							MSizeAbs = sOff + i,
							LegacyOffset = true
						});
					}
				}
			}
		}
		catch
		{
		}
		finally
		{
			fileStream?.Dispose();
		}
		return list;
	}

	private static List<TextureExport> ParseBulkData(byte[] dec, string? gameDir = null)
	{
		int num = BitConverter.ToInt32(dec, 25);
		int num2 = BitConverter.ToInt32(dec, 29);
		int num3 = BitConverter.ToInt32(dec, 33);
		int num4 = BitConverter.ToInt32(dec, 37);
		int num5 = BitConverter.ToInt32(dec, 41);
		int num6 = BitConverter.ToInt32(dec, 45);
		List<string> list = new List<string>(num);
		int pos = num2;
		for (int i = 0; i < num; i++)
		{
			list.Add(ReadFString(dec, ref pos));
			pos += 8;
		}
		Dictionary<int, string> dictionary = new Dictionary<int, string>();
		Regex regex = new Regex("^Textures\\d*$");
		for (int j = 0; j < list.Count; j++)
		{
			if (regex.IsMatch(list[j]))
			{
				dictionary[j] = list[j];
			}
		}
		int[] array = new int[num5];
		pos = num6;
		for (int k = 0; k < num5; k++)
		{
			pos += 8;
			pos += 8;
			pos += 4;
			array[k] = BitConverter.ToInt32(dec, pos);
			pos += 4;
			pos += 4;
		}
		int? num7 = null;
		for (int l = 0; l < num5; l++)
		{
			int num8 = array[l];
			if (num8 >= 0 && num8 < list.Count && list[num8] == "Texture2D")
			{
				num7 = -(l + 1);
				break;
			}
		}
		if (!num7.HasValue)
		{
			throw new InvalidDataException("Texture2D class not found in import table");
		}
		List<(string, int, int)> list2 = new List<(string, int, int)>();
		pos = num4;
		for (int m = 0; m < num3; m++)
		{
			int num9 = BitConverter.ToInt32(dec, pos);
			pos += 4;
			pos += 8;
			int num10 = BitConverter.ToInt32(dec, pos);
			pos += 4;
			pos += 8;
			pos += 8;
			int item = BitConverter.ToInt32(dec, pos);
			pos += 4;
			int item2 = BitConverter.ToInt32(dec, pos);
			pos += 4;
			int num11 = BitConverter.ToInt32(dec, pos);
			pos += 4;
			pos += num11 * 8;
			pos += 4;
			int num12 = BitConverter.ToInt32(dec, pos);
			pos += 4;
			pos += num12 * 16;
			pos += 20;
			if (num9 == num7 && num10 >= 0 && num10 < list.Count)
			{
				list2.Add((list[num10], item2, item));
			}
		}
		return ExtractTextureMipsFromExports(dec, list2, dictionary, gameDir);
	}

	private static int IndexOf(byte[] haystack, int start, int length, byte[] needle)
	{
		int num = start + length - needle.Length;
		for (int i = start; i <= num; i++)
		{
			bool flag = true;
			for (int j = 0; j < needle.Length; j++)
			{
				if (haystack[i + j] != needle[j])
				{
					flag = false;
					break;
				}
			}
			if (flag)
			{
				return i;
			}
		}
		return -1;
	}

	private unsafe static void GetRgbaPixels(Bitmap bmp, int[] r, int[] g, int[] b, int[] a)
	{
		int width = bmp.Width;
		int height = bmp.Height;
		BitmapData bitmapData = bmp.LockBits(new Rectangle(0, 0, width, height), ImageLockMode.ReadOnly, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
		try
		{
			byte* scan = (byte*)bitmapData.Scan0;
			for (int i = 0; i < height; i++)
			{
				byte* ptr = scan + i * bitmapData.Stride;
				for (int j = 0; j < width; j++)
				{
					int num = i * width + j;
					b[num] = ptr[j * 4];
					g[num] = ptr[j * 4 + 1];
					r[num] = ptr[j * 4 + 2];
					a[num] = ptr[j * 4 + 3];
				}
			}
		}
		finally
		{
			bmp.UnlockBits(bitmapData);
		}
	}

	private unsafe static byte[] ResizeChannelPlane(byte[] src, int srcW, int srcH, int dstW, int dstH)
	{
		using Bitmap bitmap = new Bitmap(srcW, srcH, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
		BitmapData bitmapData = bitmap.LockBits(new Rectangle(0, 0, srcW, srcH), ImageLockMode.WriteOnly, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
		byte* scan = (byte*)bitmapData.Scan0;
		for (int i = 0; i < srcH; i++)
		{
			byte* ptr = scan + i * bitmapData.Stride;
			for (int j = 0; j < srcW; j++)
			{
				ptr[j * 4 + 2] = (ptr[j * 4 + 1] = (ptr[j * 4] = src[i * srcW + j]));
				ptr[j * 4 + 3] = byte.MaxValue;
			}
		}
		bitmap.UnlockBits(bitmapData);
		using Bitmap bitmap2 = new Bitmap(dstW, dstH, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
		using (Graphics graphics = Graphics.FromImage(bitmap2))
		{
			graphics.InterpolationMode = InterpolationMode.HighQualityBicubic;
			graphics.PixelOffsetMode = PixelOffsetMode.HighQuality;
			graphics.DrawImage(bitmap, 0, 0, dstW, dstH);
		}
		byte[] array = new byte[dstW * dstH];
		BitmapData bitmapData2 = bitmap2.LockBits(new Rectangle(0, 0, dstW, dstH), ImageLockMode.ReadOnly, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
		byte* scan2 = (byte*)bitmapData2.Scan0;
		for (int k = 0; k < dstH; k++)
		{
			byte* ptr2 = scan2 + k * bitmapData2.Stride;
			for (int l = 0; l < dstW; l++)
			{
				array[k * dstW + l] = ptr2[l * 4 + 2];
			}
		}
		bitmap2.UnlockBits(bitmapData2);
		return array;
	}

	private unsafe static void GetRgbaBytePlanes(Bitmap bmp, out byte[] r, out byte[] g, out byte[] b, out byte[] a)
	{
		int width = bmp.Width;
		int height = bmp.Height;
		int num = width * height;
		r = new byte[num];
		g = new byte[num];
		b = new byte[num];
		a = new byte[num];
		BitmapData bitmapData = bmp.LockBits(new Rectangle(0, 0, width, height), ImageLockMode.ReadOnly, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
		try
		{
			byte* scan = (byte*)bitmapData.Scan0;
			for (int i = 0; i < height; i++)
			{
				byte* ptr = scan + i * bitmapData.Stride;
				for (int j = 0; j < width; j++)
				{
					int num2 = i * width + j;
					b[num2] = ptr[j * 4];
					g[num2] = ptr[j * 4 + 1];
					r[num2] = ptr[j * 4 + 2];
					a[num2] = ptr[j * 4 + 3];
				}
			}
		}
		finally
		{
			bmp.UnlockBits(bitmapData);
		}
	}

    private static Bitmap LoadAsArgb(byte[] pngBytes, int fallbackW, int fallbackH)
    {
        using var stream = new MemoryStream(pngBytes);
        using var original = new Bitmap(stream);
        // DrawImage uses alpha compositing and erases RGB under transparent
        // pixels. Decal masks use those channels as data, not transparency.
        return original.Clone(new Rectangle(0, 0, original.Width, original.Height),
            System.Drawing.Imaging.PixelFormat.Format32bppArgb);
    }

	private static byte[] PngToDxt5(byte[] pngBytes, int width, int height, bool forceOpaqueAlpha = false, CompressionFormat compression = CompressionFormat.Bc3)
	{
		using Bitmap bitmap = LoadAsArgb(pngBytes, width, height);
		int width2 = bitmap.Width;
		int height2 = bitmap.Height;
		GetRgbaBytePlanes(bitmap, out byte[] r, out byte[] g, out byte[] b, out byte[] a);
		byte[] array = ResizeChannelPlane(r, width2, height2, width, height);
		byte[] array2 = ResizeChannelPlane(g, width2, height2, width, height);
		byte[] array3 = ResizeChannelPlane(b, width2, height2, width, height);
		byte[] array4 = ResizeChannelPlane(a, width2, height2, width, height);
		if (forceOpaqueAlpha)
		{
			Array.Fill(array4, byte.MaxValue);
		}
		byte[] array5 = new byte[width * height * 4];
		for (int i = 0; i < width * height; i++)
		{
			array5[i * 4] = array[i];
			array5[i * 4 + 1] = array2[i];
			array5[i * 4 + 2] = array3[i];
			array5[i * 4 + 3] = array4[i];
		}
		BcEncoder bcEncoder = new BcEncoder();
		bcEncoder.OutputOptions.GenerateMipMaps = false;
		bcEncoder.OutputOptions.Quality = CompressionQuality.BestQuality;
		bcEncoder.OutputOptions.Format = compression;
		int mipWidth;
		int mipHeight;
		return bcEncoder.EncodeToRawBytes(array5, width, height, BCnEncoder.Encoder.PixelFormat.Rgba32, 0, out mipWidth, out mipHeight);
	}

	private static byte[] PngToDxt1(byte[] pngBytes, int width, int height)
	{
		using Bitmap bitmap = LoadAsArgb(pngBytes, width, height);
		int width2 = bitmap.Width;
		int height2 = bitmap.Height;
		GetRgbaBytePlanes(bitmap, out byte[] r, out byte[] g, out byte[] b, out byte[] _);
		byte[] array = ResizeChannelPlane(r, width2, height2, width, height);
		byte[] array2 = ResizeChannelPlane(g, width2, height2, width, height);
		byte[] array3 = ResizeChannelPlane(b, width2, height2, width, height);
		byte[] array4 = new byte[width * height * 4];
		for (int i = 0; i < width * height; i++)
		{
			array4[i * 4] = array[i];
			array4[i * 4 + 1] = array2[i];
			array4[i * 4 + 2] = array3[i];
			array4[i * 4 + 3] = byte.MaxValue;
		}
		BcEncoder bcEncoder = new BcEncoder();
		bcEncoder.OutputOptions.GenerateMipMaps = false;
		bcEncoder.OutputOptions.Quality = CompressionQuality.BestQuality;
		bcEncoder.OutputOptions.Format = CompressionFormat.Bc1;
		int mipWidth;
		int mipHeight;
		return bcEncoder.EncodeToRawBytes(array4, width, height, BCnEncoder.Encoder.PixelFormat.Rgba32, 0, out mipWidth, out mipHeight);
	}

	private static void ResizeChannelsIndependent(int[] srcR, int[] srcG, int[] srcB, int[] srcA, int srcW, int srcH, int[] dstR, int[] dstG, int[] dstB, int[] dstA, int dstW, int dstH)
	{
		double num = ((srcW > 1) ? ((double)(srcW - 1) / (double)Math.Max(dstW - 1, 1)) : 0.0);
		double num2 = ((srcH > 1) ? ((double)(srcH - 1) / (double)Math.Max(dstH - 1, 1)) : 0.0);
		for (int i = 0; i < dstH; i++)
		{
			double fy = (double)i * num2;
			for (int j = 0; j < dstW; j++)
			{
				double fx = (double)j * num;
				int num3 = i * dstW + j;
				dstR[num3] = Sample(srcR, fx, fy);
				dstG[num3] = Sample(srcG, fx, fy);
				dstB[num3] = Sample(srcB, fx, fy);
				dstA[num3] = Sample(srcA, fx, fy);
			}
		}
		int Sample(int[] plane, double num5, double num7)
		{
			int num4 = (int)num5;
			int num6 = (int)num7;
			int num8 = Math.Min(num4 + 1, srcW - 1);
			int num9 = Math.Min(num6 + 1, srcH - 1);
			double num10 = num5 - (double)num4;
			double num11 = num7 - (double)num6;
			double num12 = plane[num6 * srcW + num4];
			double num13 = plane[num6 * srcW + num8];
			double num14 = plane[num9 * srcW + num4];
			double num15 = plane[num9 * srcW + num8];
			double num16 = num12 + (num13 - num12) * num10;
			double num17 = num14 + (num15 - num14) * num10;
			return (int)Math.Round(num16 + (num17 - num16) * num11);
		}
	}

	private static byte[] PngToRawBgra(byte[] pngBytes, int width, int height, bool forceOpaqueAlpha = false)
	{
		using MemoryStream stream = new MemoryStream(pngBytes);
		using Bitmap bitmap = new Bitmap(stream);
		int width2 = bitmap.Width;
		int height2 = bitmap.Height;
		int num = width2 * height2;
		int[] array = new int[num];
		int[] array2 = new int[num];
		int[] array3 = new int[num];
		int[] array4 = new int[num];
		GetRgbaPixels(bitmap, array, array2, array3, array4);
		int num2 = width * height;
		int[] array5;
		int[] array6;
		int[] array7;
		int[] array8;
		if (width2 == width && height2 == height)
		{
			array5 = array;
			array6 = array2;
			array7 = array3;
			array8 = array4;
		}
		else
		{
			array5 = new int[num2];
			array6 = new int[num2];
			array7 = new int[num2];
			array8 = new int[num2];
			ResizeChannelsIndependent(array, array2, array3, array4, width2, height2, array5, array6, array7, array8, width, height);
		}
		byte[] array9 = new byte[num2 * 4];
		for (int i = 0; i < num2; i++)
		{
			array9[i * 4] = (byte)array7[i];
			array9[i * 4 + 1] = (byte)array6[i];
			array9[i * 4 + 2] = (byte)array5[i];
			array9[i * 4 + 3] = forceOpaqueAlpha ? byte.MaxValue : (byte)array8[i];
		}
		return array9;
	}

	private static byte[]? BuildTfcChunk(byte[] dxtBytes, int availCmp)
	{
		int num = dxtBytes.Length;
		int num2 = (int)Math.Ceiling((double)num / 131072.0);
		byte[][] array = new byte[num2][];
		for (int i = 0; i < num2; i++)
		{
			int num3 = i * 131072;
			int num4 = Math.Min(131072, num - num3);
			array[i] = BallPatcher.ZlibCompress(dxtBytes[num3..(num3 + num4)]);
		}
		int num5 = array.Sum((byte[] b) => b.Length);
		if (num5 > availCmp)
		{
			return null;
		}
		byte[] array2 = new byte[16];
		BitConverter.GetBytes(2653586369u).CopyTo(array2, 0);
		BitConverter.GetBytes(131072u).CopyTo(array2, 4);
		BitConverter.GetBytes((uint)num5).CopyTo(array2, 8);
		BitConverter.GetBytes((uint)num).CopyTo(array2, 12);
		byte[] array3 = new byte[num2 * 8];
		for (int num6 = 0; num6 < num2; num6++)
		{
			int value = Math.Min(131072, num - num6 * 131072);
			BitConverter.GetBytes(array[num6].Length).CopyTo(array3, num6 * 8);
			BitConverter.GetBytes(value).CopyTo(array3, num6 * 8 + 4);
		}
		byte[] array4 = new byte[num5];
		int num7 = 0;
		byte[][] array5 = array;
		foreach (byte[] array6 in array5)
		{
			array6.CopyTo(array4, num7);
			num7 += array6.Length;
		}
		byte[] array7 = new byte[availCmp - num5];
		byte[] array8 = new byte[array2.Length + array3.Length + array4.Length + array7.Length];
		int num9 = 0;
		array2.CopyTo(array8, num9);
		num9 += array2.Length;
		array3.CopyTo(array8, num9);
		num9 += array3.Length;
		array4.CopyTo(array8, num9);
		num9 += array4.Length;
		array7.CopyTo(array8, num9);
		return array8;
	}

	private static byte[] BuildTfcChunkExact(byte[] dxtBytes)
	{
		int num = dxtBytes.Length;
		int num2 = (int)Math.Ceiling((double)num / 131072.0);
		int num3 = 0;
		for (int i = 0; i < num2; i++)
		{
			int num4 = i * 131072;
			int num5 = Math.Min(131072, num - num4);
			num3 += BallPatcher.ZlibCompress(dxtBytes[num4..(num4 + num5)]).Length;
		}
		return BuildTfcChunk(dxtBytes, num3) ?? throw new InvalidOperationException("BuildTfcChunkExact: unexpected null chunk");
	}

	private static void PatchRegion(string path, long offset, int size, byte[] payload, string backupDir, string suffix)
	{
		if (payload.Length != size)
		{
			throw new ArgumentException($"payload size {payload.Length} != region size {size}");
		}
		Directory.CreateDirectory(backupDir);
		string fileNameWithoutExtension = Path.GetFileNameWithoutExtension(path);
		string path2 = Path.Combine(backupDir, $"{fileNameWithoutExtension}_{offset}_{suffix}.bin");
		if (!File.Exists(path2))
		{
			using FileStream fileStream = File.OpenRead(path);
			fileStream.Seek(offset, SeekOrigin.Begin);
			byte[] array = new byte[size];
			int i;
			int num;
			for (i = 0; i < size; i += num)
			{
				num = fileStream.Read(array, i, size - i);
				if (num == 0)
				{
					break;
				}
			}
			File.WriteAllBytes(path2, array[..i]);
		}
		using FileStream fileStream2 = new FileStream(path, FileMode.Open, FileAccess.Write);
		fileStream2.Seek(offset, SeekOrigin.Begin);
		fileStream2.Write(payload);
		string path3 = Path.Combine(backupDir, $"{fileNameWithoutExtension}_{offset}_{suffix}.patched.bin");
		try
		{
			File.WriteAllBytes(path3, payload);
		}
		catch
		{
		}
	}

	private static long AppendToTfc(string tfcPath, byte[] payload, string backupDir, bool isolated = false, bool legacyOffset = false)
	{
		Directory.CreateDirectory(backupDir);
		string fileNameWithoutExtension = Path.GetFileNameWithoutExtension(tfcPath);
		string path = Path.Combine(backupDir, fileNameWithoutExtension + "_APPENDLEN.txt");
		string path2 = Path.Combine(backupDir, fileNameWithoutExtension + "_APPENDSTART.txt");
		string path3 = Path.Combine(backupDir, fileNameWithoutExtension + "_APPENDFRONTIER.txt");
		long length = new FileInfo(tfcPath).Length;
		if (!File.Exists(path))
		{
			File.WriteAllText(path, length.ToString());
		}
		using FileStream fileStream = new FileStream(tfcPath, FileMode.Open, FileAccess.Write);
		fileStream.Seek(0L, SeekOrigin.End);
		long num = fileStream.Position;
		string fileName = Path.GetFileName(tfcPath);
		if (BallPatcher.ReservedTfcAppendWindows.TryGetValue(fileName, out (long, long) value) && num < value.Item2)
		{
			num = value.Item2;
		}
        if (legacyOffset && num > uint.MaxValue) throw new InvalidDataException("This car's texture cache has exceeded its supported offset range.");
		fileStream.Seek(num, SeekOrigin.Begin);
		fileStream.Write(payload);
		if (!File.Exists(path2))
		{
			File.WriteAllText(path2, num.ToString());
		}
		File.WriteAllText(path3, (num + payload.Length).ToString());
        if (isolated) {
            string journal = Path.Combine(backupDir, fileNameWithoutExtension + "_ISOLATED_APPEND.json");
            var chunks = File.Exists(journal) ? JsonNode.Parse(File.ReadAllText(journal)) as JsonArray : new JsonArray();
            if (chunks == null) throw new InvalidDataException("The isolated texture recovery journal is invalid.");
            chunks.Add(new JsonObject { ["offset"] = num, ["size"] = payload.Length,
                ["sha256"] = Convert.ToHexString(SHA256.HashData(payload)) });
            File.WriteAllText(journal, chunks.ToJsonString());
        }
		return num;
	}

	private static (string CarKey, string? SkinUpk, string? SkinName)? LookupSkinUpk(int skinId)
	{
		string text = skinId.ToString();
		if (!(CatalogManager.LoadSkinsCatalog()["cars"] is JsonObject jsonObject))
		{
			return null;
		}
		foreach (var (item, jsonNode2) in jsonObject)
		{
			if (!((jsonNode2 as JsonObject)?["skins"] is JsonArray jsonArray))
			{
				continue;
			}
			foreach (JsonNode item2 in jsonArray)
			{
				if (item2 is JsonObject jsonObject2 && jsonObject2["id"]?.GetValue<string>() == text)
				{
					return (item, jsonObject2["skin_upk"]?.GetValue<string>(), jsonObject2["name"]?.GetValue<string>());
				}
			}
		}
		return null;
	}

	private static (string? Upk, string? Name) LookupBodyUpkAndName(int bodyId)
	{
		string text = bodyId.ToString();
		if (CatalogManager.LoadBodiesCatalog()["bodies"] is JsonArray jsonArray)
		{
			foreach (JsonNode item in jsonArray)
			{
				JsonObject jsonObject = item as JsonObject;
				if (jsonObject?["id"]?.GetValue<string>() == text)
				{
					return (Upk: jsonObject["body_upk"]?.GetValue<string>(), Name: jsonObject["name"]?.GetValue<string>());
				}
			}
		}
		string value;
		return (Upk: BodyUpkMap.TryGetValue(bodyId, out value) ? value : null, Name: null);
	}

	private static string? LookupBodyUpk(int bodyId)
	{
		return LookupBodyUpkAndName(bodyId).Upk;
	}

	private static string TitleCaseCarKey(string carKey)
	{
		string[] source = carKey.Replace('_', ' ').Split(' ', StringSplitOptions.RemoveEmptyEntries);
		return string.Join(' ', source.Select((string w) => (w.Length <= 0) ? w : (char.ToUpperInvariant(w[0]) + w.Substring(1, w.Length - 1).ToLowerInvariant())));
	}

	public static string? ResolveDecalTargetUpk(int bodyId, int? skinId)
	{
		if (skinId.HasValue)
		{
			int valueOrDefault = skinId.GetValueOrDefault();
			(string, string, string)? tuple = LookupSkinUpk(valueOrDefault);
			if (tuple.HasValue && tuple.GetValueOrDefault().Item2 != null)
			{
				return tuple.Value.Item2;
			}
		}
		return LookupBodyUpk(bodyId);
	}

	public static (string? CarName, string? SkinName) ResolveDecalDisplayTarget(int bodyId, int? skinId)
	{
		if (skinId.HasValue)
		{
			int valueOrDefault = skinId.GetValueOrDefault();
			(string, string, string)? tuple = LookupSkinUpk(valueOrDefault);
			if (tuple.HasValue && tuple.GetValueOrDefault().Item2 != null)
			{
				string text = TitleCaseCarKey(tuple.Value.Item1);
				string text2 = tuple.Value.Item3;
				if (text2 != null && text != null)
				{
					string text3 = text + ": ";
					if (text2.StartsWith(text3, StringComparison.OrdinalIgnoreCase))
					{
						string text4 = text2;
						int length = text3.Length;
						text2 = text4.Substring(length, text4.Length - length);
					}
				}
				return (CarName: text, SkinName: text2);
			}
		}
		return (CarName: LookupBodyUpkAndName(bodyId).Name, SkinName: null);
	}

	public static string BuildVariantLabel(DecalZipEntry entry)
	{
		var (text, text2) = ResolveDecalDisplayTarget(entry.BodyId, entry.SkinId);
		return (text ?? "Unknown Car") + " · " + (text2 ?? "No Decal");
	}

	public static byte[]? PickPreviewPng(DecalZipEntry entry)
	{
		string text = entry.Fields.Keys.FirstOrDefault((string k) => k.Contains("diffuse") && !k.Contains("mask")) ?? ((entry.Fields.Count == 1 && !LooksLikeTechnicalField(entry.Fields.Keys.First())) ? entry.Fields.Keys.FirstOrDefault() : null);
		if (text == null)
		{
			return null;
		}
		return entry.Fields[text];
	}

	private static bool LooksLikeTechnicalField(string fieldKey)
	{
		return TechnicalFieldHints.Any(fieldKey.Contains);
	}

	private static string[] KeywordsForField(string fieldKey)
	{
		if (FieldExportKeywords.TryGetValue(fieldKey, out string[] value))
		{
			return value;
		}
		(string, string[])[] keywordTokens = KeywordTokens;
		for (int i = 0; i < keywordTokens.Length; i++)
		{
			var (value2, result) = keywordTokens[i];
			if (fieldKey.Contains(value2))
			{
				return result;
			}
		}
		return Array.Empty<string>();
	}

	public static bool DebugFieldIsMatchable(string fieldKey, int totalFieldCount)
	{
		return KeywordsForField(EffectiveFieldKeyForMatching(fieldKey, totalFieldCount)).Length != 0;
	}

	private static string EffectiveFieldKeyForMatching(string fieldKey, int totalFieldCount)
	{
		if (totalFieldCount != 1 || KeywordsForField(fieldKey).Length != 0)
		{
			return fieldKey;
		}
		return "diffuse";
	}

	private static bool IsGenericArtworkField(string fieldKey) =>
		fieldKey.Equals("skin", StringComparison.OrdinalIgnoreCase) ||
		fieldKey.Equals("diffuse", StringComparison.OrdinalIgnoreCase) ||
		fieldKey.Equals("1_diffuse_skin", StringComparison.OrdinalIgnoreCase);

	private static TextureExport? ResolveNamedSkinArtwork(string upkName, List<TextureExport> textures)
	{
		// A named decal UPK also contains ordinary car/body exports. Matching a
		// generic "skin" field to the first _D export changes the shared body
		// texture while leaving the selected decal's artwork untouched.
		string stem = Path.GetFileNameWithoutExtension(upkName);
		string[] parts = stem.Split('_', StringSplitOptions.RemoveEmptyEntries);
		if (parts.Length < 4 || !parts[0].Equals("skin", StringComparison.OrdinalIgnoreCase))
			return null;
		string variant = string.Concat(parts.Skip(2).Take(parts.Length - 3)
            .Where(part => !part.Equals("esports", StringComparison.OrdinalIgnoreCase) &&
                           !part.Equals("tierall", StringComparison.OrdinalIgnoreCase)))
			.ToLowerInvariant(); // strip skin_<body>_ and _SF
		if (variant.Length < 3) return null;
		static string Compact(string name) => new string(name.Where(char.IsLetterOrDigit)
			.Select(char.ToLowerInvariant).ToArray());
		return textures
			.Where(texture => !string.IsNullOrEmpty(texture.TfcName) && texture.Mips.Count > 0 &&
				Compact(texture.ExportName).Contains(variant, StringComparison.Ordinal) &&
				!new[] { "blankskin", "curvature", "normal", "emissive", "specular", "roughness", "pbr" }
					.Any(hint => texture.ExportName.Contains(hint, StringComparison.OrdinalIgnoreCase)))
			.OrderByDescending(texture => {
				string name = texture.ExportName.ToLowerInvariant();
				if (name.EndsWith("_basecolor") || name.EndsWith("_diffuse") || name.EndsWith("_d")) return 3;
				if (name.EndsWith("_rgb")) return 2;
				return 1;
			})
			.FirstOrDefault();
	}

	private static bool IsMaskArtworkName(string exportName)
	{
		string lower = (exportName ?? "").ToLowerInvariant();
		return lower.EndsWith("_rgb") || lower.EndsWith("_mask") || lower.EndsWith("_m");
	}

	private static bool HasFullColorDiffuseParameter(byte[] upkData)
	{
		if (upkData == null || upkData.Length == 0) return false;
		// Full-color Rocket League decals bind their artwork to the Diffuse_Skin
		// (1_Diffuse_Skin) shader parameter; RGB/color-mask decals (e.g. Flames, Suji)
		// do not have this parameter and tint through primary/secondary car colors.
		ReadOnlySpan<byte> needle = "diffuse_skin"u8;
		int max = upkData.Length - needle.Length;
		for (int i = 0; i <= max; i++)
		{
			bool match = true;
			for (int j = 0; j < needle.Length; j++)
			{
				byte b = upkData[i + j];
				if (b >= (byte)'A' && b <= (byte)'Z') b = (byte)(b + 32);
				if (b != needle[j]) { match = false; break; }
			}
			if (match) return true;
		}
		return false;
	}

	private static bool TryDecodeSmallMip(TextureExport texture, string gameDir, out byte[] rgba)
	{
		rgba = Array.Empty<byte>();
		if (string.IsNullOrEmpty(texture.TfcName) || texture.Mips.Count == 0) return false;
		string cache = Path.Combine(gameDir, Path.GetFileName(texture.TfcName) + ".tfc");
		if (!File.Exists(cache)) return false;

		var orderedMips = texture.Mips
			.Select(m => (Mip: m, Side: (int)Math.Sqrt(m.Format == "DXT1" ? m.DiskSize * 2 : m.Format == "A8R8G8B8" ? m.DiskSize / 4 : m.DiskSize)))
			.Where(x => x.Side >= 16 && x.Side <= 2048)
			.OrderBy(x => x.Side >= 64 && x.Side <= 256 ? 0 : 1)
			.ThenBy(x => x.Side);

		foreach (var (mip, side) in orderedMips)
		{
			try
			{
				using var stream = File.OpenRead(cache);
				if (mip.TfcOff < 0 || mip.TfcOff + mip.MemSize > stream.Length || mip.MemSize > 32 * 1024 * 1024) continue;
				stream.Position = mip.TfcOff;
				using var reader = new BinaryReader(stream);
				if (reader.ReadUInt32() != Magic) continue;
				int blockSize = reader.ReadInt32();
				reader.ReadInt32();
				int rawSize = reader.ReadInt32();
				if (blockSize <= 0 || rawSize != mip.DiskSize) continue;
				int count = (rawSize + blockSize - 1) / blockSize;
				if (count <= 0 || count > 4096) continue;
				var sizes = new (int Packed, int Raw)[count];
				for (int i = 0; i < count; i++) sizes[i] = (reader.ReadInt32(), reader.ReadInt32());
				using var raw = new MemoryStream(rawSize);
				foreach (var size in sizes)
				{
					if (size.Packed < 0 || size.Packed > mip.MemSize) throw new InvalidDataException();
					byte[] packed = reader.ReadBytes(size.Packed);
					byte[] block = BallPatcher.ZlibDecompress(packed, 0, packed.Length);
					if (block.Length != size.Raw) throw new InvalidDataException();
					raw.Write(block);
				}
				if (raw.Length != rawSize) continue;
				byte[] rawBytes = raw.ToArray();
				if (mip.Format == "A8R8G8B8")
				{
					rgba = new byte[rawBytes.Length];
					for (int i = 0; i + 3 < rawBytes.Length; i += 4)
					{
						rgba[i] = rawBytes[i + 2];
						rgba[i + 1] = rawBytes[i + 1];
						rgba[i + 2] = rawBytes[i];
						rgba[i + 3] = rawBytes[i + 3];
					}
					return true;
				}
				var fmt = mip.Format == "DXT1" ? CompressionFormat.Bc1 : CompressionFormat.Bc3;
				var colors = new BCnEncoder.Decoder.BcDecoder().DecodeRaw(rawBytes, side, side, fmt);
				rgba = new byte[colors.Length * 4];
				for (int i = 0; i < colors.Length; i++)
				{
					rgba[i * 4] = colors[i].r;
					rgba[i * 4 + 1] = colors[i].g;
					rgba[i * 4 + 2] = colors[i].b;
					rgba[i * 4 + 3] = colors[i].a;
				}
				return true;
			}
			catch { }
		}
		return false;
	}

	private static bool IsRgbChannelMaskPixels(byte[] rgba)
	{
		int total = rgba.Length / 4;
		if (total == 0) return false;
		int pureChromaticCorners = 0;
		int midtoneColor = 0;
		int nonBlack = 0;
		for (int i = 0; i < rgba.Length; i += 4)
		{
			byte r = rgba[i], g = rgba[i + 1], b = rgba[i + 2];
			bool rLow = r <= 28, rHigh = r >= 227;
			bool gLow = g <= 28, gHigh = g >= 227;
			bool bLow = b <= 28, bHigh = b >= 227;
			bool isBlack = rLow && gLow && bLow;
			bool isWhite = rHigh && gHigh && bHigh;
			if (!isBlack) nonBlack++;
			if ((rLow || rHigh) && (gLow || gHigh) && (bLow || bHigh))
			{
				if (!isBlack && !isWhite) pureChromaticCorners++;
			}
			else
			{
				int max = Math.Max(r, Math.Max(g, b));
				int min = Math.Min(r, Math.Min(g, b));
				if (max - min > 18 && max < 227 && min > 12) midtoneColor++;
			}
		}
		double chromaticRatio = (double)pureChromaticCorners / total;
		double chromaticOfNonBlack = nonBlack > 0 ? (double)pureChromaticCorners / nonBlack : 0.0;
		double midtoneRatio = (double)midtoneColor / total;
		// Rocket League RGB channel masks pack independent binary/edge masks into pure R/G/B/C/M/Y
		// channels (e.g. Suji, CheckWreck, Sticker Bomb), with near-zero natural midtone shading.
		// Full-color diffuse artwork (e.g. esports decals) uses PBR albedo values rather than pure
		// 255/0 channel corners.
		return midtoneRatio < 0.02 && (chromaticOfNonBlack >= 0.35 || chromaticRatio >= 0.25);
	}

	private static bool IsMaskArtwork(byte[] upkData, TextureExport artwork, string gameDir)
	{
		if (IsMaskArtworkName(artwork.ExportName)) return true;
		if (HasFullColorDiffuseParameter(upkData)) return false;
		if (TryDecodeSmallMip(artwork, gameDir, out byte[] rgba))
		{
			return IsRgbChannelMaskPixels(rgba);
		}
		return false;
	}

	public static Dictionary<string, object> InspectNamedSkinArtwork(int skinId, string gameDir)
	{
		var skin = LookupSkinUpk(skinId);
		if (!skin.HasValue || string.IsNullOrEmpty(skin.Value.SkinUpk))
			return new Dictionary<string, object> { ["ok"] = false, ["error"] = "Unknown decal target." };
		string package = Path.Combine(gameDir, skin.Value.SkinUpk);
		if (!File.Exists(package))
			return new Dictionary<string, object> { ["ok"] = false, ["error"] = "Selected decal package is missing." };
		try
		{
			var (data, _, _) = DecompressUpk(File.ReadAllBytes(package));
			var exports = ParseBulkDataSafe(data, gameDir);
			var artwork = ResolveNamedSkinArtwork(skin.Value.SkinUpk, exports);
			if (artwork == null)
			{
				return new Dictionary<string, object> {
					["ok"] = false,
					["upk"] = skin.Value.SkinUpk,
					["artworkExport"] = "",
					["exports"] = exports.Select(texture => texture.ExportName).ToArray(),
					["error"] = "The selected decal has no identifiable artwork texture. Choose another target decal or No Decal."
				};
			}
			bool isMask = IsMaskArtwork(data, artwork, gameDir);
			return new Dictionary<string, object> {
				["ok"] = !isMask,
				["isMask"] = isMask,
				["upk"] = skin.Value.SkinUpk,
				["artworkExport"] = artwork.ExportName,
				["exports"] = exports.Select(texture => texture.ExportName).ToArray(),
				["error"] = isMask ? "This decal uses a color mask instead of full-color artwork, so custom colors will not display accurately. Choose a full-color decal or No Decal." : ""
			};
		}
		catch (Exception ex)
		{
			return new Dictionary<string, object> { ["ok"] = false, ["error"] = ex.Message };
		}
	}

	public static List<int> FilterUsableNamedSkins(IEnumerable<int> skinIds, string gameDir)
	{
		var valid = new System.Collections.Concurrent.ConcurrentBag<int>();
		Parallel.ForEach(skinIds.Distinct(), skinId =>
		{
			try
			{
				var info = InspectNamedSkinArtwork(skinId, gameDir);
				if (info.TryGetValue("ok", out object? ok) && ok is true)
					valid.Add(skinId);
			}
			catch { }
		});
		return valid.OrderBy(id => id).ToList();
	}

	private static TextureExport? MatchTextureForField(string fieldKey, List<TextureExport> textures, string? excludeExport, bool skinSpecificUpk)
	{
		fieldKey = fieldKey.ToLowerInvariant();
		string[] array = KeywordsForField(fieldKey);
		if (array.Length == 0)
		{
			return null;
		}
		bool flag = SkinVariantHints.Any((string h) => fieldKey.Contains(h));
		List<TextureExport> list = new List<TextureExport>();
		HashSet<string> hashSet = new HashSet<string>();
		string[] array2 = array;
		foreach (string kw in array2)
		{
			foreach (TextureExport texture in textures)
			{
				if (!(texture.ExportName == excludeExport) && !hashSet.Contains(texture.ExportName) && Matches(texture.ExportName.ToLowerInvariant(), kw))
				{
					list.Add(texture);
					hashSet.Add(texture.ExportName);
				}
			}
		}
		if (list.Count == 0)
		{
			if (skinSpecificUpk && fieldKey.Contains("diffuse"))
			{
				List<TextureExport> list2 = textures.Where((TextureExport t) => t.ExportName != excludeExport && !NonDiffuseHints.Any((string h) => t.ExportName.ToLowerInvariant().Contains(h))).ToList();
				if (list2.Count == 1)
				{
					return list2[0];
				}
			}
			return null;
		}
		if (flag)
		{
			if (Enumerable.Contains(array, "_d") || Enumerable.Contains(array, "_diffuse"))
			{
				List<TextureExport> list3 = textures.Where((TextureExport t) => t.ExportName != excludeExport && (t.ExportName.ToLowerInvariant().StartsWith("skin_") || t.ExportName.ToLowerInvariant().Contains("_skin_")) && !NonDiffuseHints.Any((string h) => t.ExportName.ToLowerInvariant().Contains(h))).ToList();
				if (list3.Count == 1)
				{
					return list3[0];
				}
			}
			List<TextureExport> list4 = list.Where((TextureExport t) => t.ExportName.ToLowerInvariant().StartsWith("skin_") || t.ExportName.ToLowerInvariant().Contains("_skin_")).ToList();
			if (list4.Count <= 0)
			{
				return list[0];
			}
			return list4[0];
		}
		if (skinSpecificUpk && (Enumerable.Contains(array, "_d") || Enumerable.Contains(array, "_diffuse")))
		{
			List<TextureExport> list5 = list.Where((TextureExport t) => t.ExportName.ToLowerInvariant().EndsWith("_basecolor")).ToList();
			if (list5.Count == 1)
			{
				return list5[0];
			}
		}
		List<TextureExport> list6 = list.Where((TextureExport t) => !t.ExportName.ToLowerInvariant().StartsWith("skin_")).ToList();
		if (list6.Count <= 0)
		{
			return list[0];
		}
		return list6[0];
		static bool Matches(string nameLower, string text)
		{
			if (text.StartsWith('_') && !text.StartsWith("_rgb"))
			{
				return nameLower.EndsWith(text);
			}
			if (!nameLower.EndsWith(text))
			{
				return nameLower.Contains(text);
			}
			return true;
		}
	}

	private static void RecompressUpkSurgical(string upkPath, byte[] raw, string backupDir, byte[] key, Dictionary<int, byte[]> edits)
	{
        if (edits.Count == 0) return;
        // Appended texture mips require new package pointers. Never silently
        // skip those pointers when their compressed chunk grows.
        Directory.CreateDirectory(backupDir);
        string backup = Path.Combine(backupDir, Path.GetFileName(upkPath) + ".full-package");
        if (!File.Exists(backup)) File.WriteAllBytes(backup, raw);
        string stage = upkPath + ".rocketswap-stage";
        try {
            var result = ColorScannerService.ApplyRawBytesAtOffsets(upkPath, stage,
                edits.Select(e => (e.Key, e.Value)).ToList());
            if (!result.TryGetValue("ok", out var ok) || ok is not true)
                throw new InvalidDataException(result.TryGetValue("error", out var error)
                    ? error.ToString() : "Could not update decal mip pointers.");
            File.Move(stage, upkPath, true);
            using (FileStream patched = File.OpenRead(upkPath))
                File.WriteAllText(backup + ".patched.sha256", Convert.ToHexString(SHA256.HashData(patched)));
        } finally { if (File.Exists(stage)) File.Delete(stage); }
    }

	private static void PatchBlankSkin(TextureExport blankSkinTexture, HashSet<int> diffusePatchedMipIndices, string gameDir, string backupDir)
	{
		if (string.IsNullOrEmpty(blankSkinTexture.TfcName))
		{
			return;
		}
		string text = Path.Combine(gameDir, blankSkinTexture.TfcName + ".tfc");
		if (!File.Exists(text))
		{
			return;
		}
		long length = new FileInfo(text).Length;
		for (int i = 0; i < blankSkinTexture.Mips.Count; i++)
		{
			if (!diffusePatchedMipIndices.Contains(i))
			{
				continue;
			}
			TextureMip textureMip = blankSkinTexture.Mips[i];
			int num = (int)Math.Sqrt(textureMip.DiskSize);
			if (num * num != textureMip.DiskSize)
			{
				continue;
			}
			int num2 = (int)Math.Ceiling((double)textureMip.DiskSize / 131072.0);
			int num3 = textureMip.MemSize - 16 - num2 * 8;
			int num4 = num / 4 * (num / 4);
			byte[] array = new byte[BlackDxt5Block.Length * num4];
			for (int j = 0; j < num4; j++)
			{
				BlackDxt5Block.CopyTo(array, j * BlackDxt5Block.Length);
			}
			byte[] array2 = BuildTfcChunk(array, num3);
			if (array2 != null)
			{
				long num5 = 16 + num2 * 8 + num3;
				if (textureMip.TfcOff + num5 <= length)
				{
					PatchRegion(text, textureMip.TfcOff, (int)num5, array2, backupDir, "tfc");
				}
			}
		}
	}

	private static HashSet<int> PatchTextureMips(byte[] pngBytes, TextureExport texture, string tfcPath, string backupDir, Dictionary<int, byte[]> headerEdits, string label, Action<int, string>? prog = null, bool forceOpaqueAlpha = false, bool preserveSharedMips = false)
	{
		HashSet<int> hashSet = new HashSet<int>();
		long length = new FileInfo(tfcPath).Length;
		for (int i = 0; i < texture.Mips.Count; i++)
		{
			TextureMip textureMip = texture.Mips[i];
            int width = textureMip.Width, height = textureMip.Height;
            if (width <= 0 || height <= 0) throw new InvalidDataException("Missing exact mip dimensions.");
			int num2 = (int)Math.Ceiling((double)textureMip.DiskSize / 131072.0);
			int num3 = textureMip.MemSize - 16 - num2 * 8;
			string format = textureMip.Format;
			byte[] array = ((format == "DXT1") ? PngToDxt1(pngBytes, width, height) : ((!(format == "A8R8G8B8")) ? PngToDxt5(pngBytes, width, height, forceOpaqueAlpha, format == "BC7" ? CompressionFormat.Bc7 : CompressionFormat.Bc3) : PngToRawBgra(pngBytes, width, height, forceOpaqueAlpha)));
			byte[] array2 = array;
			if (array2.Length != textureMip.DiskSize)
			{
				throw new InvalidDataException($"{textureMip.Format} size mismatch: {array2.Length} != {textureMip.DiskSize}");
			}
			if (textureMip.InlineOffset >= 0) {
                headerEdits[textureMip.InlineOffset] = array2;
                hashSet.Add(i);
                continue;
            }
            // Named decals contain their own Texture2D exports but alias these
            // same stock cache ranges. Only the stock body's mip pointers may
            // select our artwork; overwriting a range changes every alias.
            byte[] array3 = preserveSharedMips ? null : BuildTfcChunk(array2, num3);
			if (array3 != null)
			{
				long num4 = 16 + num2 * 8 + num3;
				if (textureMip.TfcOff + num4 <= length)
				{
					PatchRegion(tfcPath, textureMip.TfcOff, (int)num4, array3, backupDir, "tfc");
					hashSet.Add(i);
					prog?.Invoke(-1, $"[{label}] mip {i}: {width}x{height} in-place OK");
				}
			}
			else
			{
				byte[] array4 = BuildTfcChunkExact(array2);
				long num5 = AppendToTfc(tfcPath, array4, backupDir, preserveSharedMips, textureMip.LegacyOffset);
				headerEdits[textureMip.Off64Abs] = (textureMip.LegacyOffset ? BitConverter.GetBytes((uint)num5) : BitConverter.GetBytes(num5));
				headerEdits[textureMip.MSizeAbs] = BitConverter.GetBytes(array4.Length);
				hashSet.Add(i);
				prog?.Invoke(-1, $"[{label}] mip {i}: {width}x{height} appended to {Path.GetFileName(tfcPath)} @ {num5:X}");
			}
		}
		return hashSet;
	}

	private static string? FindCookedPc()
	{
		return GamePaths.CookedPcConsole;
	}

	private static DecalZipEntry? BuildEntryFromCandidate(ZipArchive zip, string jsonEntryFullName, string packName, JsonObject packData)
	{
		int value = packData["BodyID"].GetValue<int>();
		int? skinId = ((packData.ContainsKey("SkinID") && packData["SkinID"] != null) ? new int?(packData["SkinID"].GetValue<int>()) : ((int?)null));
		string prefix = (jsonEntryFullName.Contains('/') ? jsonEntryFullName.Substring(0, jsonEntryFullName.LastIndexOf('/') + 1) : "");
		DecalZipEntry decalZipEntry = new DecalZipEntry
		{
			PackName = (packName ?? "Decal"),
			BodyId = value,
			SkinId = skinId,
			ManifestKey = jsonEntryFullName + "::" + packName
		};
		string[] array = new string[2] { "Body", "Chassis" };
		foreach (string text in array)
		{
			if (!(packData[text] is JsonObject jsonObject))
			{
				continue;
			}
			foreach (var (text3, jsonNode2) in jsonObject)
			{
				if (!(jsonNode2 is JsonValue jsonValue) || !jsonValue.TryGetValue<string>(out string value2) || string.IsNullOrEmpty(value2) ||
                    (!value2.EndsWith(".png", StringComparison.OrdinalIgnoreCase) && Path.GetExtension(value2).Length != 0))
				{
					continue;
				}
				byte[] array2 = ReadPng(value2);
				if (array2 != null)
				{
					string key = text == "Chassis" ? "chassis" + text3.ToLowerInvariant() : text3.ToLowerInvariant();
					if (!decalZipEntry.Fields.ContainsKey(key))
					{
						decalZipEntry.Fields[key] = array2;
						decalZipEntry.FieldLabels[key] = text + "." + text3;
					}
				}
			}
		}
		return decalZipEntry;
		static string NormalizePath(string p)
		{
			string[] array3 = p.Split('/');
			List<string> list = new List<string>();
			string[] array4 = array3;
			foreach (string text4 in array4)
			{
				switch (text4)
				{
				case "..":
					if (list.Count > 0)
					{
						list.RemoveAt(list.Count - 1);
					}
					break;
				default:
					list.Add(text4);
					break;
				case ".":
				case "":
					break;
				}
			}
			return string.Join("/", list);
		}
		byte[]? ReadPng(string fname)
		{
			if (string.IsNullOrEmpty(fname))
			{
				return null;
			}
			string[] array3 = new string[3]
			{
				NormalizePath(prefix + fname),
				prefix + fname,
				fname
			};
			foreach (string candidate in array3.SelectMany(value => value.EndsWith(".png", StringComparison.OrdinalIgnoreCase) ? new[] { value } : new[] { value, value + ".png" }))
			{
				ZipArchiveEntry zipArchiveEntry = zip.Entries.FirstOrDefault((ZipArchiveEntry e) => string.Equals(e.FullName, candidate, StringComparison.OrdinalIgnoreCase));
				if (zipArchiveEntry != null)
				{
					using (Stream stream = zipArchiveEntry.Open())
					{
						using MemoryStream memoryStream = new MemoryStream();
						stream.CopyTo(memoryStream);
						return memoryStream.ToArray();
					}
				}
			}
			return null;
		}
	}

	public static DecalZipEntry? ParseZip(byte[] zipBytes)
	{
		return ParseZipAll(zipBytes).FirstOrDefault();
	}

	public static List<DecalZipEntry> ParseZipAll(byte[] zipBytes)
	{
		List<DecalZipEntry> list = new List<DecalZipEntry>();
		using MemoryStream stream = new MemoryStream(zipBytes);
		using ZipArchive zipArchive = new ZipArchive(stream, ZipArchiveMode.Read);
		List<ZipArchiveEntry> list2 = zipArchive.Entries.Where((ZipArchiveEntry e) => e.FullName.EndsWith(".json", StringComparison.OrdinalIgnoreCase)).ToList();
		if (list2.Count == 0)
		{
			return list;
		}
		HashSet<string> hashSet = new HashSet<string>();
		foreach (ZipArchiveEntry item in list2)
		{
			JsonNode jsonNode;
			try
			{
				using StreamReader streamReader = new StreamReader(item.Open());
				jsonNode = JsonNode.Parse(streamReader.ReadToEnd());
			}
			catch
			{
				continue;
			}
			if (!(jsonNode is JsonObject jsonObject))
			{
				continue;
			}
			foreach (var (packName, jsonNode3) in jsonObject)
			{
				if (jsonNode3 is JsonObject jsonObject2 && jsonObject2.ContainsKey("BodyID"))
				{
					DecalZipEntry decalZipEntry;
					try
					{
						decalZipEntry = BuildEntryFromCandidate(zipArchive, item.FullName, packName, jsonObject2);
					}
					catch
					{
						continue;
					}
					if (decalZipEntry != null && decalZipEntry.Fields.Count != 0 && hashSet.Add(decalZipEntry.ManifestKey))
					{
						list.Add(decalZipEntry);
					}
				}
			}
		}
		return list;
	}

	public static Dictionary<string, object> ApplyDecal(DecalZipEntry entry, string gameDir, string backupDir, Action<int, string>? progressCb = null)
	{
		try
		{
            if (entry.BodyTextureMode)
                throw new InvalidDataException("Shared body texture editing is disabled because it changes inherited decal templates. Use the private No Decal material builder.");
			if (entry.Fields.Count == 0)
			{
				return new Dictionary<string, object>
				{
					["ok"] = false,
					["error"] = "No PNG fields found in 'Chassis'/'Body'"
				};
			}
			Prog(5, "Resolving target UPK...");
			string text = null;
			bool skinSpecificUpk = false;
			int? skinId = entry.SkinId;
			if (skinId.GetValueOrDefault() > 0)
			{
				int valueOrDefault = skinId.GetValueOrDefault();
				(string, string, string)? tuple = LookupSkinUpk(valueOrDefault);
				if (tuple.HasValue && tuple.GetValueOrDefault().Item2 != null)
				{
					text = tuple.Value.Item2;
					skinSpecificUpk = true;
				}
			}
			if (text == null)
			{
				text = LookupBodyUpk(entry.BodyId);
				if (text == null)
				{
					return new Dictionary<string, object>
					{
						["ok"] = false,
						["error"] = $"BodyID {entry.BodyId} not supported (missing from bodies_catalog.json)"
					};
				}
			}
			List<string> list = new List<string> { text };
			if (!skinSpecificUpk && !string.Equals(text, "Startup.upk", StringComparison.OrdinalIgnoreCase) &&
                (!entry.BodyTextureMode || StartupUpkFieldOverrides.ContainsKey(entry.BodyId)))
			{
				list.Add("Startup.upk");
			}
			string text2 = null;
			byte[] array = null;
			byte[] array2 = null;
			byte[] array3 = null;
			List<TextureExport> list2 = null;
			TextureExport selectedSkinArtwork = null;
			string text3 = null;
			foreach (string item in list)
			{
				string text4 = Path.Combine(gameDir, item);
				if (!File.Exists(text4))
				{
					text3 = "UPK not found: " + item;
					continue;
				}
				Prog(10, "Decrypting and decompressing " + item + "...");
				byte[] array4;
				byte[] array5;
				byte[] array6;
				try
				{
					array4 = File.ReadAllBytes(text4);
					(array5, array6, _) = DecompressUpk(array4);
				}
				catch (Exception ex)
				{
					text3 = ex.Message;
					continue;
				}
				Prog(20, "Extracting texture BulkData...");
				List<TextureExport> candidateTextures = ParseBulkDataSafe(array5, gameDir);
				if (candidateTextures.Count == 0)
				{
					text3 = "No Texture2D with TFC BulkData found in UPK";
					continue;
				}
				TextureExport artwork = skinSpecificUpk ? ResolveNamedSkinArtwork(item, candidateTextures) : null;
				if (!entry.Fields.Keys.Any((string fk) =>
					(IsGenericArtworkField(fk) && skinSpecificUpk ? artwork :
					 ResolveTextureForField(entry.BodyId, EffectiveFieldKeyForMatching(fk, entry.Fields.Count), candidateTextures, null, skinSpecificUpk, entry.BodyTextureMode)) != null))
				{
					text3 = "No matching texture export for any field in this UPK";
					continue;
				}
				text2 = text4;
				array = array4;
				array2 = array5;
				array3 = array6;
				list2 = candidateTextures;
				selectedSkinArtwork = artwork;
				break;
			}
			if (text2 == null || array == null || array2 == null || array3 == null || list2 == null)
			{
				return new Dictionary<string, object>
				{
					["ok"] = false,
					["error"] = text3 ?? "No Texture2D with TFC BulkData found in UPK"
				};
			}
			text = Path.GetFileName(text2);
			List<TextureExport> list3 = list2.Where((TextureExport t) => t.ExportName.ToLowerInvariant().Contains("blankskin")).ToList();
			if (StartupUpkFieldOverrides.TryGetValue(entry.BodyId, out Dictionary<string, string> value) && value.TryGetValue("blankskin", out var pinnedBlankSkinName))
			{
				TextureExport textureExport = list3.FirstOrDefault((TextureExport t) => string.Equals(t.ExportName, pinnedBlankSkinName, StringComparison.OrdinalIgnoreCase));
				if (textureExport != null)
				{
					int num = 1;
					List<TextureExport> list4 = new List<TextureExport>(num);
					CollectionsMarshal.SetCount(list4, num);
					Span<TextureExport> span = CollectionsMarshal.AsSpan(list4);
					int num2 = 0;
					span[num2] = textureExport;
					num2++;
					list3 = list4;
				}
			}
            var resolvedFields = new Dictionary<string, TextureExport>();
            foreach (string field in entry.Fields.Keys) {
                var target = skinSpecificUpk && IsGenericArtworkField(field) ? selectedSkinArtwork :
                    ResolveTextureForField(entry.BodyId, EffectiveFieldKeyForMatching(field, entry.Fields.Count), list2, null, skinSpecificUpk, entry.BodyTextureMode);
                if (target == null) throw new InvalidDataException("The pack field '" + field + "' has no compatible texture in this decal material.");
                if (resolvedFields.Values.Any(other => other.ExportName == target.ExportName))
                    throw new InvalidDataException("Two pack fields resolve to the same texture. Use the pack's original compatible decal material.");
                if (string.IsNullOrEmpty(target.TfcName) || !File.Exists(Path.Combine(gameDir, target.TfcName + ".tfc")))
                    throw new InvalidDataException("The selected decal's texture cache is missing.");
                resolvedFields[field] = target;
            }
            TextureExport? neutralMask = null;
            if (entry.BodyTextureMode) {
                var masks = list3.Count == 1 ? list3.ToArray() : list3.Where(t => t.ExportName.Contains("body", StringComparison.OrdinalIgnoreCase)).ToArray();
                if (masks.Length != 1) throw new InvalidDataException("This car's default paint mask could not be resolved uniquely.");
                neutralMask = masks[0];
                if (neutralMask.Mips.Count == 0 || !File.Exists(Path.Combine(gameDir, neutralMask.TfcName + ".tfc")))
                    throw new InvalidDataException("The car's default paint cache is missing.");
                // Keep recovery available even if encoding a later field fails
                // before any modified package is committed.
                Directory.CreateDirectory(backupDir);
                string snapshot = Path.Combine(backupDir, Path.GetFileName(text2) + ".full-package");
                if (!File.Exists(snapshot)) File.WriteAllBytes(snapshot, array);
            }
			Dictionary<int, byte[]> dictionary = new Dictionary<int, byte[]>();
			HashSet<int> hashSet = new HashSet<int>();
			string diffuseExportName = null;
			bool flag = false;
			Dictionary<string, string> dictionary2 = new Dictionary<string, string>();
			List<string> list5 = new List<string>();
			List<string> patchedExports = new List<string>();
			bool namedArtworkPatched = false;
			bool requiresNamedArtwork = skinSpecificUpk && entry.Fields.Keys.Any(IsGenericArtworkField);
			int num3 = 0;
			int count = entry.Fields.Count;
			foreach (var (text6, pngBytes) in entry.Fields)
			{
				num3++;
				string text7 = entry.FieldLabels[text6];
				int pct = 20 + (int)((double)num3 * 50.0 / (double)Math.Max(count, 1));
				Prog(pct, "Patching " + text7 + "...");
				string text8 = EffectiveFieldKeyForMatching(text6, count);
				bool namedArtwork = skinSpecificUpk && IsGenericArtworkField(text6);
				TextureExport textureExport2 = resolvedFields[text6];
				if (textureExport2 == null)
				{
					Prog(pct, "WARNING: no matching texture export for '" + text7 + "', skipped");
					continue;
				}
				if (dictionary2.TryGetValue(textureExport2.ExportName, out var value2))
				{
					Prog(pct, $"WARNING: '{text7}' resolved to export '{textureExport2.ExportName}', already patched by '{value2}', skipped");
					continue;
				}
				dictionary2[textureExport2.ExportName] = text7;
				if (string.IsNullOrEmpty(textureExport2.TfcName))
				{
					Prog(pct, $"WARNING: '{text7}' matched export '{textureExport2.ExportName}' but its TFC name could not be resolved, skipped");
					continue;
				}
				string text9 = Path.Combine(gameDir, textureExport2.TfcName + ".tfc");
				if (!File.Exists(text9))
				{
					Prog(pct, $"WARNING: '{text7}' needs {textureExport2.TfcName}.tfc, which was not found, skipped");
					continue;
				}
				bool flag2 = textureExport2.ExportName.EndsWith("_BaseColor", StringComparison.OrdinalIgnoreCase);
				bool forceOpaqueAlpha = namedArtwork ? entry.OpaqueArtwork :
                    text8.Contains("diffuse") && !text8.Contains("mask") && !flag2;
				HashSet<int> hashSet2 = PatchTextureMips(pngBytes, textureExport2, text9, backupDir, dictionary, text7, null, forceOpaqueAlpha, entry.BodyTextureMode);
                if (entry.BodyTextureMode && hashSet2.Count != textureExport2.Mips.Count)
                    throw new InvalidDataException("Not all texture levels could be written for " + text7 + ".");
				if (hashSet2.Count > 0)
				{
					flag = true;
					list5.Add(text7);
					patchedExports.Add(textureExport2.ExportName);
					if (namedArtwork) namedArtworkPatched = true;
				}
				else
				{
					Prog(pct, $"WARNING: '{text7}' matched export '{textureExport2.ExportName}' but 0 of its {textureExport2.Mips.Count} mip(s) could be patched, skipped");
				}
				if (text8.Contains("diffuse"))
				{
					hashSet.UnionWith(hashSet2);
					if (hashSet2.Count > 0)
					{
						diffuseExportName = textureExport2.ExportName;
					}
				}
			}
			if (!flag || (requiresNamedArtwork && !namedArtworkPatched))
			{
				return new Dictionary<string, object>
				{
					["ok"] = false,
					["error"] = requiresNamedArtwork && !namedArtworkPatched
						? "The selected decal's artwork texture was not patched. Choose another target decal."
						: "No PNG field was patched successfully (see log)"
				};
			}
			Prog(75, "Patching BlankSkin (if applicable)...");
			bool flag3 = diffuseExportName != null && diffuseExportName.ToLowerInvariant().EndsWith("_basecolor");
			bool flag4 = diffuseExportName != null && !flag3 && !diffuseExportName.ToLowerInvariant().StartsWith("skin_") && !diffuseExportName.ToLowerInvariant().Contains("_skin_");
			if (entry.BodyTextureMode && !skinSpecificUpk && diffuseExportName != null) {
                var neutral = neutralMask!;
                string cache = Path.Combine(gameDir, neutral.TfcName + ".tfc");
                if (!File.Exists(cache)) throw new InvalidDataException("The car's default paint cache is missing.");
                var neutralMips = PatchTextureMips(BodyDecalPolicy.NeutralSkin(), neutral, cache, backupDir, dictionary, "Body.NoDecalMask", null, true, true);
                if (neutralMips.Count != neutral.Mips.Count) throw new InvalidDataException("Not all default paint levels could be neutralized.");
                patchedExports.Add(neutral.ExportName);
            }
			else if (!skinSpecificUpk && ((list3.Count > 0) & flag4) && diffuseExportName != null)
			{
				List<int> diffuseMipSides = list2.FirstOrDefault((TextureExport t) => t.ExportName == diffuseExportName)?.Mips.Select(MipSide).ToList();
				List<TextureExport> list6 = ((diffuseMipSides != null) ? list3.Where((TextureExport t) => MipSides(t).SequenceEqual(diffuseMipSides)).ToList() : new List<TextureExport>());
				TextureExport textureExport3 = ((list6.Count > 0) ? list6[0] : list3.FirstOrDefault());
				if (textureExport3 != null && hashSet.Count > 0)
				{
					PatchBlankSkin(textureExport3, hashSet, gameDir, backupDir);
				}
			}
			Prog(90, "Finalizing UPK...");
			RecompressUpkSurgical(text2, array, backupDir, array3, dictionary);
			Prog(100, "Done!");
			return new Dictionary<string, object>
			{
				["ok"] = true,
				["upk"] = text,
				["body_id"] = entry.BodyId,
				["skin_id"] = ((object)entry.SkinId) ?? ((object)0),
				["patched_fields"] = list5,
				["patched_exports"] = patchedExports
			};
		}
		catch (Exception ex2)
		{
			return new Dictionary<string, object>
			{
				["ok"] = false,
				["error"] = ex2.Message
			};
		}
		static int MipSide(TextureMip m)
		{
			string format = m.Format;
			if (format == "DXT1")
			{
				return (int)Math.Sqrt(m.DiskSize * 2);
			}
			if (format == "A8R8G8B8")
			{
				return (int)Math.Sqrt(m.DiskSize / 4);
			}
			return (int)Math.Sqrt(m.DiskSize);
		}
		static List<int> MipSides(TextureExport t)
		{
			return t.Mips.Select(MipSide).ToList();
		}
		void Prog(int arg, string msg)
		{
			try
			{
				progressCb?.Invoke(arg, msg);
			}
			catch
			{
			}
		}
	}

	public static Dictionary<string, object> RestoreDecal(string gameDir, string backupDir, Action<int, string>? progressCb = null)
	{
		try
		{
			if (!Directory.Exists(backupDir))
			{
				return new Dictionary<string, object>
				{
					["ok"] = true,
					["restored"] = 0
				};
			}
			// Verification can put the original bytes back before RocketSwap sees
			// them. Never copy an old backup over a cache from a newer game build.
			var rangeStates = new Dictionary<string, bool?>(); // patched, original, changed/missing
			foreach (string original in Directory.GetFiles(backupDir, "*.bin"))
			{
				Match range = RegionBakRe.Match(Path.GetFileName(original));
				if (!range.Success) continue;
				string patched = Path.Combine(backupDir,
					$"{range.Groups[1].Value}_{range.Groups[2].Value}_{range.Groups[3].Value}.patched.bin");
				string live = Path.Combine(gameDir, range.Groups[1].Value + "." + range.Groups[3].Value);
				if (!File.Exists(live)) { rangeStates[original] = null; continue; }
				byte[] saved = File.ReadAllBytes(original);
				using FileStream input = File.OpenRead(live);
				long offset = long.Parse(range.Groups[2].Value);
				if (offset < 0 || input.Length - offset < saved.Length)
				{ rangeStates[original] = null; continue; }
				input.Position = offset;
				byte[] actual = new byte[saved.Length];
				input.ReadExactly(actual);
				if (actual.AsSpan().SequenceEqual(saved)) rangeStates[original] = false;
				else if (File.Exists(patched) && actual.AsSpan().SequenceEqual(File.ReadAllBytes(patched)))
					rangeStates[original] = true;
				else rangeStates[original] = null;
			}
            int alreadyRestored = 0;
            int superseded = 0;
            bool restoredPackage = false;
            bool packagesVerified = true;
            bool havePackageBackup = false;
            void Retire(string path, bool preserve) {
                if (!File.Exists(path)) return;
                if (!preserve) { File.Delete(path); return; }
                string folder = Path.Combine(backupDir, "Superseded");
                Directory.CreateDirectory(folder);
                string destination = Path.Combine(folder, Path.GetFileName(path));
                if (File.Exists(destination)) destination += "." + Guid.NewGuid().ToString("N");
                File.Move(path, destination);
            }
            // A package backup is usable only while the live package is still
            // ours. New patches record a digest so verification is detectable.
            foreach (string whole in Directory.GetFiles(backupDir, "*.full-package")) {
                havePackageBackup = true;
                string name = Path.GetFileName(whole)[..^".full-package".Length];
                string live = Path.Combine(gameDir, name);
                string digest = whole + ".patched.sha256";
                bool sameOriginal = File.Exists(live) && new FileInfo(live).Length == new FileInfo(whole).Length;
                if (sameOriginal) {
                    using var current = File.OpenRead(live);
                    using var saved = File.OpenRead(whole);
                    sameOriginal = SHA256.HashData(current).AsSpan().SequenceEqual(SHA256.HashData(saved));
                }
                bool stillPatched = false;
                if (!sameOriginal && File.Exists(live) && File.Exists(digest)) {
                    using var current = File.OpenRead(live);
                    stillPatched = Convert.ToHexString(SHA256.HashData(current)).Equals(
                        File.ReadAllText(digest).Trim(), StringComparison.OrdinalIgnoreCase);
                }
                packagesVerified &= sameOriginal || stillPatched;
                if (stillPatched) { File.Copy(whole, live, true); restoredPackage = true; }
                else if (sameOriginal) alreadyRestored++;
                else superseded++;
                Retire(whole, !sameOriginal && !stillPatched);
                Retire(digest, !sameOriginal && !stillPatched);
            }
			int num = 0;
			List<string> list = (from f in Directory.GetFiles(backupDir, "*.bin")
				orderby f
				select f).ToList();
			for (int num2 = 0; num2 < list.Count; num2++)
			{
				string path = list[num2];
				Prog((int)((double)num2 * 70.0 / (double)Math.Max(list.Count, 1)), "Restoring " + Path.GetFileName(path) + "...");
				Match match = RegionBakRe.Match(Path.GetFileName(path));
				if (!match.Success)
				{
					continue;
				}
				string value = match.Groups[1].Value;
				long num3 = long.Parse(match.Groups[2].Value);
				string value2 = match.Groups[3].Value;
				string path2 = Path.Combine(gameDir, value + "." + value2);
				bool? state = rangeStates.GetValueOrDefault(path);
				if (state == true && File.Exists(path2))
				{
					byte[] array = File.ReadAllBytes(path);
					using (FileStream fileStream = new FileStream(path2, FileMode.Open, FileAccess.Write))
					{
						fileStream.Seek(num3, SeekOrigin.Begin);
						fileStream.Write(array);
					}
					num++;
				}
				else if (state == false) alreadyRestored++;
				else superseded++;
				Retire(path, state == null);
				Retire(Path.Combine(backupDir, $"{value}_{num3}_{value2}.patched.bin"), state == null);
			}
			Prog(80, "Truncating grown TFC files...");
			string[] files = Directory.GetFiles(backupDir, "*_APPENDLEN.txt");
			foreach (string path3 in files)
			{
				Match match2 = AppendLenRe.Match(Path.GetFileName(path3));
				if (!match2.Success)
				{
					continue;
				}
				string value3 = match2.Groups[1].Value;
				long num5;
				try
				{
					num5 = long.Parse(File.ReadAllText(path3).Trim());
				}
				catch
				{
					try
					{
						File.Delete(path3);
					}
					catch
					{
					}
					continue;
				}
				string text = Path.Combine(gameDir, value3 + ".tfc");
				if (File.Exists(text))
				{
					long length = new FileInfo(text).Length;
					string path4 = Path.Combine(backupDir, value3 + "_APPENDFRONTIER.txt");
					string path5 = Path.Combine(backupDir, value3 + "_APPENDSTART.txt");
					long result = num5;
					if (File.Exists(path4))
					{
						long.TryParse(File.ReadAllText(path4).Trim(), out result);
					}
					long result2 = num5;
					if (File.Exists(path5))
					{
						long.TryParse(File.ReadAllText(path5).Trim(), out result2);
					}
					bool hasPatchedRange = rangeStates.Any(pair => pair.Value == true &&
						RegionBakRe.Match(Path.GetFileName(pair.Key)) is Match m && m.Success &&
						m.Groups[1].Value.Equals(value3, StringComparison.OrdinalIgnoreCase) &&
						m.Groups[3].Value.Equals("tfc", StringComparison.OrdinalIgnoreCase));
					bool hasChangedRange = rangeStates.Any(pair => pair.Value == null &&
						RegionBakRe.Match(Path.GetFileName(pair.Key)) is Match m && m.Success &&
						m.Groups[1].Value.Equals(value3, StringComparison.OrdinalIgnoreCase) &&
						m.Groups[3].Value.Equals("tfc", StringComparison.OrdinalIgnoreCase));
                    string journal = Path.Combine(backupDir, value3 + "_ISOLATED_APPEND.json");
                    bool isolated = File.Exists(journal);
                    bool isolatedVerified = false;
                    if (isolated && packagesVerified && havePackageBackup) {
                        try {
                            var chunks = JsonNode.Parse(File.ReadAllText(journal)) as JsonArray;
                            if (chunks == null || chunks.Count == 0) throw new InvalidDataException();
                            using var input = File.OpenRead(text);
                            long cursor = result2;
                            foreach (var chunk in chunks) {
                                long offset = chunk!["offset"]!.GetValue<long>();
                                int size = chunk["size"]!.GetValue<int>();
                                if (offset != cursor || size <= 0 || size > 256 * 1024 * 1024 || offset > input.Length - size) throw new InvalidDataException();
                                input.Position = offset;
                                var payload = new byte[size]; input.ReadExactly(payload);
                                if (!Convert.ToHexString(SHA256.HashData(payload)).Equals(chunk["sha256"]!.GetValue<string>(), StringComparison.OrdinalIgnoreCase)) throw new InvalidDataException();
                                cursor += size;
                            }
                            isolatedVerified = cursor == result && cursor == input.Length;
                        } catch { isolatedVerified = false; }
                    }
                    bool mayTruncate = isolated ? isolatedVerified : hasPatchedRange || restoredPackage;
					if (!hasChangedRange && mayTruncate &&
						length > result2 && length <= result)
					{
						using FileStream fileStream2 = new FileStream(text, FileMode.Open, FileAccess.Write);
						fileStream2.SetLength(result2);
						num++;
					}
                    if (isolated) {
                        if (!isolatedVerified) superseded++;
                        Retire(journal, !isolatedVerified);
                    }
					try
					{
						File.Delete(path4);
					}
					catch
					{
					}
					try
					{
						File.Delete(path5);
					}
					catch
					{
					}
				}
				try
				{
					File.Delete(path3);
				}
				catch
				{
				}
			}
			Prog(100, "Done!");
			return new Dictionary<string, object>
			{
				["ok"] = true,
				["restored"] = num,
				["alreadyRestored"] = alreadyRestored,
				["superseded"] = superseded,
				["message"] = superseded > 0
					? "RocketSwap cleared outdated decal backups and kept the current game files."
					: alreadyRestored > 0 && num == 0
						? "Game verification already restored the decal. RocketSwap cleared its old backup."
						: "Original decal textures restored."
			};
		}
		catch (Exception ex)
		{
			return new Dictionary<string, object>
			{
				["ok"] = false,
				["error"] = ex.Message
			};
		}
		void Prog(int pct, string msg)
		{
			try
			{
				progressCb?.Invoke(pct, msg);
			}
			catch
			{
			}
		}
	}
}
