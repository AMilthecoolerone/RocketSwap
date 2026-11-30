using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;
using System.Text.RegularExpressions;

namespace RocketSwap.Textures;

[Obfuscation(Exclude = false)]
internal static class ColorScannerService
{
	public sealed class ColorSlot
	{
		public int Offset;

		public int ValueOffset;

		public int Length;

		public string Mechanism = "";

		public int ExportIndex;

		public string? ExportName;

		public string? ExportClass;

		public string FieldName = "";

		public string ParamName = "";

		public float[] Values = Array.Empty<float>();

		public string Confidence = "LOW_CONFIDENCE";

		public string? Reason;

		public List<string> ReferencedBy = new List<string>();
	}

	public sealed class ScanResult
	{
		public List<ColorSlot> Slots = new List<ColorSlot>();

		public string Status = "NOT_COLORABLE";

		public int ConfidentCount => Slots.Count((ColorSlot s) => s.Confidence == "CONFIDENT");
	}

	public sealed class ApplyColorResult
	{
		public bool Ok;

		public string? Error;

		public int SlotsPatched;

		public string Status = "NOT_COLORABLE";
	}

	private sealed class ExportEntry
	{
		public int ClassIndex;

		public int SuperIndex;

		public int PackageIndex;

		public int ObjectNameIdx;

		public int SerialSize;

		public long SerialOffset;

		public int RowStart;

		public int SerialSizePos;

		public int SerialOffsetPos;

		public int NetCount;
	}

	private sealed class ImportEntry
	{
		public int ClassNameIdx;

		public int OuterIndex;

		public int ObjectNameIdx;
	}

	private sealed class ChunkInfo
	{
		public long UncOff;

		public int UncSize;

		public long CompOff;

		public int CompSize;

		public int PhysicalSize;

		public int BlkSize;

		public int TableEntryOffset;
	}

	private sealed class Package
	{
		public byte[] Data = Array.Empty<byte>();

		public List<string> Names = new List<string>();

		public List<ExportEntry> Exports = new List<ExportEntry>();

		public List<ImportEntry> Imports = new List<ImportEntry>();

		public int[] SortedExportIdxByOffset = Array.Empty<int>();

		public int[] SortedStarts = Array.Empty<int>();

		public byte[] RawFile = Array.Empty<byte>();

		public byte[] Key = Array.Empty<byte>();

		public bool UseI64Offsets;

		public int No;

		public int EncSize;

		public byte[] DecryptedHeader = Array.Empty<byte>();

		public List<ChunkInfo> Chunks = new List<ChunkInfo>();

		public HashSet<int> ModifiedChunkIndexes = new HashSet<int>();
	}

	private sealed class R
	{
		public byte[] D;

		public int P;

		public R(byte[] d, int pos = 0)
		{
			D = d;
			P = pos;
		}

		public int I32()
		{
			int result = BitConverter.ToInt32(D, P);
			P += 4;
			return result;
		}

		public uint U32()
		{
			uint result = BitConverter.ToUInt32(D, P);
			P += 4;
			return result;
		}

		public ushort U16()
		{
			ushort result = BitConverter.ToUInt16(D, P);
			P += 2;
			return result;
		}

		public long I64()
		{
			long result = BitConverter.ToInt64(D, P);
			P += 8;
			return result;
		}

		public ulong U64()
		{
			ulong result = BitConverter.ToUInt64(D, P);
			P += 8;
			return result;
		}

		public byte[] Raw(int n)
		{
			byte[] subArray = D[P..(P + n)];
			P += n;
			return subArray;
		}

		public (int Idx, int Num) FName()
		{
			int item = I32();
			int item2 = I32();
			return (Idx: item, Num: item2);
		}

		public string FString()
		{
			int num = I32();
			if (num == 0)
			{
				return "";
			}
			if (num < 0)
			{
				byte[] array = Raw(-num * 2);
				return Encoding.Unicode.GetString(array, 0, array.Length - 2);
			}
			string result = Encoding.Latin1.GetString(D, P, num - 1);
			P += num - 1;
			Raw(1);
			return result;
		}
	}

	private sealed class Header
	{
		public int FileVersion;

		public int LicenseeVersion;

		public int Ths;

		public int NameCount;

		public int NameOffset;

		public int ExportCount;

		public int ExportOffset;

		public int ImportCount;

		public int ImportOffset;

		public int DependsOffset;
	}

	private sealed class TaggedHit
	{
		public int Offset;

		public int FieldNameIdx;

		public int ValOff;

		public float[] Floats = Array.Empty<float>();
	}

	public sealed class OffsetIdentity
	{
		public int ExportIndex;

		public string ObjectName = "";

		public string ClassName = "";

		public string SuperName = "";

		public string OuterName = "";

		public int OuterIndexRaw;

		public long SerialOffset;

		public int SerialSize;

		public List<string> OuterChain = new List<string>();
	}

	public sealed class ProductAttribute
	{
		public string ObjectName = "";

		public string EmbeddedValue = "";

		public int SerialSize;
	}

	private const uint PackageFileTag = 2653586369u;

	private const string MechAConfidentClass = "MaterialInstanceConstant";

	private const string MechCConfidentClass = "DistributionVectorParticleParameter";

	private const string PaintRegistrationOnlyClass = "ProductAttribute_PaintSettings_TA";

	public static readonly IReadOnlyDictionary<string, (string StartupUpk, string ExportName, string ParamName)> BodyStartupSpecialCase = new Dictionary<string, (string, string, string)>(StringComparer.OrdinalIgnoreCase) { ["Body_Octane_SF.upk"] = ("Startup.upk", "MIC_Body_Octane", "TrimColor") };

	private static readonly Regex ColorNameRe = new Regex("color|colour|glow|emissive|tint", RegexOptions.IgnoreCase | RegexOptions.Compiled);

	private static readonly HashSet<string> NoiseFieldNames = new HashSet<string> { "DefaultValue", "Value" };

	private static readonly HashSet<string> NoiseClassesExact = new HashSet<string> { "MaterialExpressionVectorParameter" };

	private static readonly string[] NoiseClassPrefixes = new string[1] { "ProductAsset_" };

	private static readonly HashSet<string> ChassisLightingOnlyParamNames = new HashSet<string>(StringComparer.OrdinalIgnoreCase) { "HeadlightColor", "TailLightColor", "BoostGlowColor" };

	private const string BodyPaintParamName = "TrimColor";

	private static readonly HashSet<string> PaintParamNames = new HashSet<string>(StringComparer.OrdinalIgnoreCase) { "CustomColor", "AccentColor", "RimColor", "SecondColor", "TeamColor", "PaintColor", "TrimColor" };

	private static readonly uint[] Crc32Table = BuildCrc32Table();

	private static Header ParseHeader(byte[] data)
	{
		R r = new R(data);
		uint num = r.U32();
		if (num != 2653586369u)
		{
			throw new InvalidDataException($"bad UPK tag {num:X}");
		}
		Header obj = new Header
		{
			FileVersion = r.U16(),
			LicenseeVersion = r.U16(),
			Ths = r.I32()
		};
		r.FString();
		r.U32();
		obj.NameCount = r.I32();
		obj.NameOffset = r.I32();
		obj.ExportCount = r.I32();
		obj.ExportOffset = r.I32();
		obj.ImportCount = r.I32();
		obj.ImportOffset = r.I32();
		obj.DependsOffset = r.I32();
		return obj;
	}

	private static List<string> ParseNameTable(byte[] data, Header h)
	{
		R r = new R(data, h.NameOffset);
		List<string> list = new List<string>(h.NameCount);
		for (int i = 0; i < h.NameCount; i++)
		{
			list.Add(r.FString());
			r.Raw(8);
		}
		return list;
	}

	private static List<ImportEntry> ParseImportTable(byte[] data, Header h)
	{
		R r = new R(data, h.ImportOffset);
		List<ImportEntry> list = new List<ImportEntry>(h.ImportCount);
		for (int i = 0; i < h.ImportCount; i++)
		{
			r.FName();
			(int, int) tuple = r.FName();
			int outerIndex = r.I32();
			(int, int) tuple2 = r.FName();
			ImportEntry obj = new ImportEntry
			{
				ClassNameIdx = tuple.Item1,
				OuterIndex = outerIndex
			};
			(obj.ObjectNameIdx, _) = tuple2;
			list.Add(obj);
		}
		return list;
	}

	private static List<ExportEntry> ParseExportTable(byte[] data, Header h, bool useI64Offsets)
	{
		R r = new R(data, h.ExportOffset);
		List<ExportEntry> list = new List<ExportEntry>(h.ExportCount);
		for (int i = 0; i < h.ExportCount; i++)
		{
			int p = r.P;
			int classIndex = r.I32();
			int superIndex = r.I32();
			int packageIndex = r.I32();
			(int, int) tuple = r.FName();
			r.I32();
			r.U64();
			int p2 = r.P;
			int serialSize = r.I32();
			int p3 = r.P;
			long serialOffset = (useI64Offsets ? r.I64() : r.I32());
			r.I32();
			int num = r.I32();
			r.Raw(num * 4);
			r.Raw(16);
			r.I32();
			list.Add(new ExportEntry
			{
				ClassIndex = classIndex,
				SuperIndex = superIndex,
				PackageIndex = packageIndex,
				ObjectNameIdx = tuple.Item1,
				SerialSize = serialSize,
				SerialOffset = serialOffset,
				RowStart = p,
				SerialSizePos = p2,
				SerialOffsetPos = p3,
				NetCount = num
			});
		}
		return list;
	}

	private static string ResolveIndexName(Package pkg, int idx)
	{
		if (idx == 0)
		{
			return "None";
		}
		if (idx > 0)
		{
			if (idx - 1 >= pkg.Exports.Count)
			{
				return "<bad export idx>";
			}
			return NameOf(pkg, pkg.Exports[idx - 1].ObjectNameIdx);
		}
		int num = -idx - 1;
		if (num < 0 || num >= pkg.Imports.Count)
		{
			return "<bad import idx>";
		}
		return NameOf(pkg, pkg.Imports[num].ObjectNameIdx);
	}

	private static string NameOf(Package pkg, int idx)
	{
		if (idx < 0 || idx >= pkg.Names.Count)
		{
			return $"<bad name idx {idx}>";
		}
		return pkg.Names[idx];
	}

	private static string? ExportClassName(Package pkg, ExportEntry? e)
	{
		if (e != null)
		{
			return ResolveIndexName(pkg, e.ClassIndex);
		}
		return null;
	}

	private static (int Idx, ExportEntry? Export) FindOwningExport(Package pkg, int offset)
	{
		int[] sortedStarts = pkg.SortedStarts;
		int num = 0;
		int num2 = sortedStarts.Length;
		while (num < num2)
		{
			int num3 = (num + num2) / 2;
			if (sortedStarts[num3] <= offset)
			{
				num = num3 + 1;
			}
			else
			{
				num2 = num3;
			}
		}
		for (int num4 = num - 1; num4 >= 0; num4--)
		{
			int num5 = pkg.SortedExportIdxByOffset[num4];
			ExportEntry exportEntry = pkg.Exports[num5];
			if (exportEntry.SerialOffset <= offset && offset < exportEntry.SerialOffset + exportEntry.SerialSize)
			{
				return (Idx: num5, Export: exportEntry);
			}
		}
		return (Idx: -1, Export: null);
	}

	private static Package LoadPackage(string path)
	{
		byte[] array = File.ReadAllBytes(path);
		UpkPatcher.RawHeaderInfo rawHeaderInfo = UpkPatcher.ReadRawHeaderInfo(array);
		int no = rawHeaderInfo.No;
		int ths = rawHeaderInfo.Ths;
		int gs = rawHeaderInfo.Gs;
		int ccio = rawHeaderInfo.Ccio;
		int num = (ths - gs - no + 15) & -16;
		if (no + num > array.Length)
		{
			throw new InvalidDataException($"File too small for header region (no={no}, encSize={num}, size={array.Length})");
		}
		byte[] key = UpkPatcher.FindKeyForRawFile(array, path);
		byte[] array2 = UpkPatcher.AesDecrypt(array[no..(no + num)], key);
		bool flag = ParseHeader(array).LicenseeVersion >= 22;
		List<ChunkInfo> list = new List<ChunkInfo>();
		int num2 = (flag ? 8 : 4);
		int num3 = num2 + 4 + num2 + 4;
		R r = new R(array2, ccio);
		int num4 = r.I32();
		int num5 = num3;
		if (num4 >= 2)
		{
			int p = r.P;
			long num6 = (flag ? BitConverter.ToInt64(array2, p) : BitConverter.ToInt32(array2, p));
			int num7 = BitConverter.ToInt32(array2, p + num2);
			long num8 = num6 + num7;
			int num9 = num3 + 12;
			if (p + num9 + num2 <= array2.Length && (flag ? BitConverter.ToInt64(array2, p + num9) : BitConverter.ToInt32(array2, p + num9)) == num8)
			{
				num5 = num9;
			}
		}
		for (int i = 0; i < num4; i++)
		{
			int p2 = r.P;
			long uncOff = (flag ? r.I64() : r.I32());
			int uncSize = r.I32();
			long compOff = (flag ? r.I64() : r.I32());
			int compSize = r.I32();
			list.Add(new ChunkInfo
			{
				UncOff = uncOff,
				UncSize = uncSize,
				CompOff = compOff,
				CompSize = compSize,
				TableEntryOffset = p2
			});
			r.P = p2 + num5;
		}
		long num10 = array.LongLength;
		byte[][] array3 = new byte[list.Count][];
		for (int j = 0; j < list.Count; j++)
		{
			ChunkInfo chunkInfo = list[j];
			var (array4, physicalSize, blkSize) = DecompressChunk(array, chunkInfo.CompOff);
			array3[j] = array4;
			chunkInfo.PhysicalSize = physicalSize;
			chunkInfo.BlkSize = blkSize;
			num10 = Math.Max(num10, chunkInfo.UncOff + array4.Length);
		}
		byte[] array5 = new byte[num10];
		Buffer.BlockCopy(array, 0, array5, 0, array.Length);
		Buffer.BlockCopy(array2, 0, array5, no, array2.Length);
		for (int k = 0; k < list.Count; k++)
		{
			ChunkInfo chunkInfo2 = list[k];
			Buffer.BlockCopy(array3[k], 0, array5, (int)chunkInfo2.UncOff, array3[k].Length);
		}
		Package package = ParsePackageFromBuffer(array5);
		package.RawFile = array;
		package.Key = key;
		package.UseI64Offsets = flag;
		package.No = no;
		package.EncSize = num;
		package.DecryptedHeader = array2;
		package.Chunks = list;
		return package;
	}

	private static Package ParsePackageFromBuffer(byte[] plain)
	{
		Header header = ParseHeader(plain);
		bool useI64Offsets = header.LicenseeVersion >= 22;
		List<string> names = ParseNameTable(plain, header);
		List<ImportEntry> imports = ParseImportTable(plain, header);
		List<ExportEntry> exports = ParseExportTable(plain, header, useI64Offsets);
		int[] array = (from i in Enumerable.Range(0, exports.Count)
			orderby exports[i].SerialOffset
			select i).ToArray();
		int[] sortedStarts = array.Select((int i) => (int)exports[i].SerialOffset).ToArray();
		return new Package
		{
			Data = plain,
			Names = names,
			Exports = exports,
			Imports = imports,
			SortedExportIdxByOffset = array,
			SortedStarts = sortedStarts
		};
	}

	private static (byte[] Dec, int PhysicalSize, int BlkSize) DecompressChunk(byte[] raw, long compOff)
	{
		int num = (int)compOff;
		uint num2 = BitConverter.ToUInt32(raw, num + 4);
		uint num3 = BitConverter.ToUInt32(raw, num + 12);
		int num4 = (int)((num3 + num2 - 1) / num2);
		int num5 = num + 16 + num4 * 8;
		byte[] array = new byte[num3];
		int num6 = 0;
		int num7 = num5;
		int num8 = 0;
		for (int i = 0; i < num4; i++)
		{
			int num9 = BitConverter.ToInt32(raw, num + 16 + i * 8);
			byte[] array2 = BallPatcher.ZlibDecompress(raw, num7, num9);
			Buffer.BlockCopy(array2, 0, array, num6, array2.Length);
			num6 += array2.Length;
			num7 += num9;
			num8 += num9;
		}
		int item = 16 + num4 * 8 + num8;
		return (Dec: array, PhysicalSize: item, BlkSize: (int)num2);
	}

	private static List<TaggedHit> ScanStructTagged(Package pkg, string structName, int size, int nFloats)
	{
		List<TaggedHit> list = new List<TaggedHit>();
		int num = pkg.Names.IndexOf("StructProperty");
		int num2 = pkg.Names.IndexOf(structName);
		if (num < 0 || num2 < 0)
		{
			return list;
		}
		byte[] array = new byte[12];
		BitConverter.GetBytes(num).CopyTo(array, 0);
		BitConverter.GetBytes(0).CopyTo(array, 4);
		BitConverter.GetBytes(size).CopyTo(array, 8);
		byte[] data = pkg.Data;
		int start = 0;
		while (true)
		{
			int num3 = IndexOf(data, array, start);
			if (num3 < 0)
			{
				break;
			}
			start = num3 + 1;
			if (num3 - 8 < 0)
			{
				continue;
			}
			int num4 = BitConverter.ToInt32(data, num3 - 8);
			if (num4 < 0 || num4 >= pkg.Names.Count)
			{
				continue;
			}
			int num5 = num3 + array.Length + 4;
			if (num5 + 8 > data.Length || BitConverter.ToInt32(data, num5) != num2)
			{
				continue;
			}
			int num6 = num5 + 8;
			if (num6 + size <= data.Length)
			{
				float[] array2 = new float[nFloats];
				for (int i = 0; i < nFloats; i++)
				{
					array2[i] = BitConverter.ToSingle(data, num6 + i * 4);
				}
				list.Add(new TaggedHit
				{
					Offset = num3,
					FieldNameIdx = num4,
					ValOff = num6,
					Floats = array2
				});
			}
		}
		return list;
	}

	private static string? ResolveSiblingParamName(Package pkg, int off)
	{
		int num = pkg.Names.IndexOf("ParameterName");
		int num2 = pkg.Names.IndexOf("NameProperty");
		if (num < 0 || num2 < 0)
		{
			return null;
		}
		if (off - 40 < 0)
		{
			return null;
		}
		byte[] data = pkg.Data;
		int num3 = BitConverter.ToInt32(data, off - 40);
		int num4 = BitConverter.ToInt32(data, off - 32);
		int num5 = BitConverter.ToInt32(data, off - 24);
		if (num3 == num && num4 == num2 && num5 == 8)
		{
			int idx = BitConverter.ToInt32(data, off - 16);
			return NameOf(pkg, idx);
		}
		return null;
	}

	private static bool IsNoise(string fieldName, string? exportClass)
	{
		if (NoiseFieldNames.Contains(fieldName))
		{
			return true;
		}
		string ec = exportClass ?? "";
		if (NoiseClassesExact.Contains(ec))
		{
			return true;
		}
		if (NoiseClassPrefixes.Any((string p) => ec.StartsWith(p, StringComparison.Ordinal)))
		{
			return true;
		}
		return false;
	}

	private static bool IsPaintParamName(string? paramName)
	{
		if (paramName != null)
		{
			return PaintParamNames.Contains(paramName);
		}
		return false;
	}

	private static bool IsBodiesCategory(string? paintCategory)
	{
		return string.Equals(paintCategory, "bodies", StringComparison.OrdinalIgnoreCase);
	}

	private static List<ColorSlot> DetectSlots(Package pkg, string? paintCategory = null)
	{
		List<ColorSlot> list = new List<ColorSlot>();
		foreach (TaggedHit item5 in ScanStructTagged(pkg, "LinearColor", 16, 4))
		{
			float num = item5.Floats[0];
			float num2 = item5.Floats[1];
			float num3 = item5.Floats[2];
			_ = item5.Floats[3];
			float b = num3;
			float g = num2;
			float r = num;
			string text = NameOf(pkg, item5.FieldNameIdx);
			string text2 = ResolveSiblingParamName(pkg, item5.Offset) ?? text;
			(int Idx, ExportEntry? Export) tuple = FindOwningExport(pkg, item5.Offset);
			int item = tuple.Idx;
			ExportEntry item2 = tuple.Export;
			string exportName = ((item2 != null) ? NameOf(pkg, item2.ObjectNameIdx) : null);
			string text3 = ExportClassName(pkg, item2);
			if (item < 0 || IsNoise(text, text3) || !RgbPlausible(r, g, b, text3, text2))
			{
				continue;
			}
			string confidence;
			string reason;
			if (text3 == "MaterialInstanceConstant" && text2 != null && ChassisLightingOnlyParamNames.Contains(text2))
			{
				confidence = "LOW_CONFIDENCE";
				reason = "'" + text2 + "' is a chassis secondary-lighting field (headlight/taillight/boost-glow), never the primary body-shell paint the player sees - empirically confirmed NOT the paint field on Fennec (recolors headlights instead) and Dominus (reference tool reports no editable color at all) - not written";
			}
			else if (text3 == "MaterialInstanceConstant")
			{
				if (IsBodiesCategory(paintCategory) && !string.Equals(text2, "TrimColor", StringComparison.OrdinalIgnoreCase))
				{
					confidence = "LOW_CONFIDENCE";
					reason = "'" + text2 + "' is not TrimColor on a MaterialInstanceConstant — body shell paint requires TrimColor (CustomColor/TeamColor/PaintColor do not control the visible body paint)";
				}
				else
				{
					confidence = "CONFIDENT";
					reason = null;
				}
			}
			else
			{
				if (!ColorNameRe.IsMatch(text2 ?? "") && !ColorNameRe.IsMatch(text ?? ""))
				{
					continue;
				}
				confidence = "LOW_CONFIDENCE";
				reason = "color-like name on export class '" + text3 + "' (not the confirmed MaterialInstanceConstant mechanism) - empirically NOT written in ground-truth A/B tests";
			}
			list.Add(new ColorSlot
			{
				Offset = item5.Offset,
				ValueOffset = item5.ValOff,
				Length = 16,
				Mechanism = "A",
				ExportIndex = item,
				ExportName = exportName,
				ExportClass = text3,
				FieldName = text,
				ParamName = (text2 ?? text),
				Values = item5.Floats,
				Confidence = confidence,
				Reason = reason
			});
		}
		if (!IsBodiesCategory(paintCategory))
		{
			foreach (TaggedHit item6 in ScanStructTagged(pkg, "Vector", 12, 3))
			{
				float num4 = item6.Floats[0];
				float num5 = item6.Floats[1];
				float v = item6.Floats[2];
				float v2 = num5;
				float v3 = num4;
				string text4 = NameOf(pkg, item6.FieldNameIdx);
				(int Idx, ExportEntry? Export) tuple2 = FindOwningExport(pkg, item6.Offset);
				int item3 = tuple2.Idx;
				ExportEntry item4 = tuple2.Export;
				string exportName2 = ((item4 != null) ? NameOf(pkg, item4.ObjectNameIdx) : null);
				string text5 = ExportClassName(pkg, item4);
				if (item3 < 0 || IsNoise(text4, text5))
				{
					continue;
				}
				string confidence2;
				string reason2;
				if (text5 == "DistributionVectorParticleParameter" && text4 == "Constant")
				{
					confidence2 = "CONFIDENT";
					reason2 = null;
				}
				else
				{
					if (!ColorNameRe.IsMatch(text4 ?? "") || !InRange(v3) || !InRange(v2) || !InRange(v))
					{
						continue;
					}
					confidence2 = "LOW_CONFIDENCE";
					reason2 = $"color-like name ('{text4}') on export class '{text5}' - not the confirmed DistributionVectorParticleParameter.Constant mechanism";
				}
				list.Add(new ColorSlot
				{
					Offset = item6.Offset,
					ValueOffset = item6.ValOff,
					Length = 12,
					Mechanism = "C",
					ExportIndex = item3,
					ExportName = exportName2,
					ExportClass = text5,
					FieldName = text4,
					ParamName = text4,
					Values = item6.Floats,
					Confidence = confidence2,
					Reason = reason2
				});
			}
		}
		list.Sort((ColorSlot a, ColorSlot colorSlot) => a.Offset.CompareTo(colorSlot.Offset));
		return list;
	}

	private static bool InRange(float v)
	{
		if (v >= -0.1f)
		{
			return v <= 1.1f;
		}
		return false;
	}

	private static bool InRangeHdrRgb(float v)
	{
		if (v >= -0.1f)
		{
			return v <= 16f;
		}
		return false;
	}

	private static bool RgbPlausible(float r, float g, float b, string? exportClass, string? paramName)
	{
		if (exportClass == "MaterialInstanceConstant" && IsPaintParamName(paramName))
		{
			if (InRangeHdrRgb(r) && InRangeHdrRgb(g))
			{
				return InRangeHdrRgb(b);
			}
			return false;
		}
		if (InRange(r) && InRange(g))
		{
			return InRange(b);
		}
		return false;
	}

	private static List<(string Name, string? Class)> FindReferencers(Package pkg, int targetExportIdx)
	{
		byte[] bytes = BitConverter.GetBytes(targetExportIdx + 1);
		List<(string, string)> list = new List<(string, string)>();
		for (int i = 0; i < pkg.Exports.Count; i++)
		{
			if (i != targetExportIdx)
			{
				ExportEntry exportEntry = pkg.Exports[i];
				long serialOffset = exportEntry.SerialOffset;
				long num = exportEntry.SerialOffset + exportEntry.SerialSize;
				if (serialOffset >= 0 && num <= pkg.Data.Length && serialOffset < num && IndexOf(pkg.Data, bytes, (int)serialOffset, (int)num) != -1)
				{
					list.Add((NameOf(pkg, exportEntry.ObjectNameIdx), ExportClassName(pkg, exportEntry)));
				}
			}
		}
		return list;
	}

	private static void CheckReachability(Package pkg, List<ColorSlot> slots)
	{
		Dictionary<int, List<(string, string)>> dictionary = new Dictionary<int, List<(string, string)>>();
		foreach (ColorSlot slot in slots)
		{
			if (!(slot.Confidence != "CONFIDENT"))
			{
				int exportIndex = slot.ExportIndex;
				if (!dictionary.TryGetValue(exportIndex, out var value))
				{
					value = (dictionary[exportIndex] = FindReferencers(pkg, exportIndex));
				}
				slot.ReferencedBy = value.Select<(string, string), string>(((string Name, string Class) r) => r.Name + " (" + r.Class + ")").ToList();
				if (value.Count == 0)
				{
					slot.Confidence = "LOW_CONFIDENCE";
					slot.Reason = "owning export has ZERO incoming references from any other export in this file (orphaned - Mechanism-D-style risk)";
				}
				else if (value.Where<(string, string)>(((string Name, string Class) r) => r.Class != "ProductAttribute_PaintSettings_TA").ToList().Count == 0)
				{
					slot.Confidence = "LOW_CONFIDENCE";
					slot.Reason = "owning export is referenced ONLY by ProductAttribute_PaintSettings_TA (paint-swap registration, not a live render/particle graph reference)";
				}
			}
		}
	}

	private static ScanResult ScanItem(Package pkg, string? paintCategory = null)
	{
		List<ColorSlot> list = DetectSlots(pkg, paintCategory);
		CheckReachability(pkg, list);
		string status = (list.Any((ColorSlot s) => s.Confidence == "CONFIDENT") ? "CONFIDENT_COLORABLE" : ((list.Count > 0) ? "LOW_CONFIDENCE" : "NOT_COLORABLE"));
		return new ScanResult
		{
			Slots = list,
			Status = status
		};
	}

	private static int IndexOf(byte[] haystack, byte[] needle, int start, int end = -1)
	{
		if (end < 0)
		{
			end = haystack.Length;
		}
		if (start >= end)
		{
			return -1;
		}
		int num = haystack.AsSpan(start, end - start).IndexOf(needle);
		if (num >= 0)
		{
			return num + start;
		}
		return -1;
	}

	public static ScanResult ScanFile(string path, string? paintCategory = null)
	{
		return ScanItem(LoadPackage(path), paintCategory);
	}

	internal static byte[] LoadPlainForDiagnostics(string path)
	{
		return LoadPackage(path).Data;
	}

	public static List<string> RoundTripRecompressAllChunksTest(string path, string outPath)
	{
		List<string> list = new List<string>();
		Package package = LoadPackage(path);
		byte[] array = (byte[])package.Data.Clone();
		for (int i = 0; i < package.Chunks.Count; i++)
		{
			package.ModifiedChunkIndexes.Add(i);
		}
		list.Add($"forcing recompression of all {package.Chunks.Count} chunks (no content changes)...");
		byte[] array2 = WriteBack(package);
		File.WriteAllBytes(outPath, array2);
		list.Add($"wrote {array2.Length} bytes to {outPath} (original was {package.RawFile.Length} bytes)");
		Package package2 = LoadPackage(outPath);
		list.Add($"reloaded: {package2.Data.Length} decompressed bytes (original: {array.Length})");
		if (package2.Data.Length != array.Length)
		{
			list.Add("[FAIL] decompressed length mismatch");
			return list;
		}
		int num = -1;
		int num2 = 0;
		for (int j = 0; j < array.Length; j++)
		{
			if (package2.Data[j] != array[j])
			{
				if (num < 0)
				{
					num = j;
				}
				num2++;
			}
		}
		if (num2 == 0)
		{
			list.Add("[OK] round-trip byte-identical across all chunks");
		}
		else
		{
			list.Add($"[FAIL] {num2} differing bytes, first at offset {num}");
		}
		return list;
	}

	private static uint[] BuildCrc32Table()
	{
		uint[] array = new uint[256];
		for (uint num = 0u; num < 256; num++)
		{
			uint num2 = num;
			for (int i = 0; i < 8; i++)
			{
				num2 = (((num2 & 1) != 0) ? (0xEDB88320u ^ (num2 >> 1)) : (num2 >> 1));
			}
			array[num] = num2;
		}
		return array;
	}

	public static uint Crc32(ReadOnlySpan<byte> data)
	{
		uint num = uint.MaxValue;
		ReadOnlySpan<byte> readOnlySpan = data;
		for (int i = 0; i < readOnlySpan.Length; i++)
		{
			byte b = readOnlySpan[i];
			num = Crc32Table[(num ^ b) & 0xFF] ^ (num >> 8);
		}
		return num ^ 0xFFFFFFFFu;
	}

	public static List<string> FindPixelChecksumReferences(string path, string exportName, int width, int height)
	{
		List<string> lines = new List<string>();
		Package package = LoadPackage(path);
		int num = -1;
		for (int i = 0; i < package.Exports.Count; i++)
		{
			if (string.Equals(NameOf(package, package.Exports[i].ObjectNameIdx), exportName, StringComparison.OrdinalIgnoreCase))
			{
				num = i;
				break;
			}
		}
		if (num < 0)
		{
			lines.Add("export not found: " + exportName);
			return lines;
		}
		ExportEntry exportEntry = package.Exports[num];
		int num2 = width * height;
		int num3 = exportEntry.SerialSize - num2;
		int num4 = (int)exportEntry.SerialOffset + num3;
		uint value = Crc32(package.Data.AsSpan(num4, num2));
		lines.Add($"{exportName}: pixelStart={num4} rawSize={num2} headerSize={num3} CRC32={value:X8}");
		byte[] crcLE = BitConverter.GetBytes(value);
		byte[] crcBE = (byte[])crcLE.Clone();
		Array.Reverse(crcBE);
		byte[] haystack = package.Data.AsSpan((int)exportEntry.SerialOffset, num3).ToArray();
		Scan("377-byte export header (immediately before pixel data)", haystack);
		Scan("entire decompressed package (15MB)", package.Data);
		Scan("entire raw on-disk file", package.RawFile);
		return lines;
		void Scan(string label, byte[] haystack2)
		{
			int num5 = 0;
			int num6 = 0;
			List<int> list = new List<int>();
			List<int> list2 = new List<int>();
			int start = 0;
			while ((start = IndexOf(haystack2, crcLE, start)) >= 0)
			{
				list.Add(start);
				start++;
				num5++;
				if (num5 > 20)
				{
					break;
				}
			}
			start = 0;
			while ((start = IndexOf(haystack2, crcBE, start)) >= 0)
			{
				list2.Add(start);
				start++;
				num6++;
				if (num6 > 20)
				{
					break;
				}
			}
			lines.Add($"  in {label}: LE hits={num5} at [{string.Join(",", list)}]  BE hits={num6} at [{string.Join(",", list2)}]");
		}
	}

	public static List<(int TableIndex, long UncOff, int UncSize, long CompOff, int CompSize, int PhysicalSize)> DumpChunkTable(string path)
	{
		Package package = LoadPackage(path);
		List<(int, long, int, long, int, int)> list = new List<(int, long, int, long, int, int)>();
		for (int i = 0; i < package.Chunks.Count; i++)
		{
			ChunkInfo chunkInfo = package.Chunks[i];
			list.Add((i, chunkInfo.UncOff, chunkInfo.UncSize, chunkInfo.CompOff, chunkInfo.CompSize, chunkInfo.PhysicalSize));
		}
		return list;
	}

	public static List<ProductAttribute> ListProductAttributes(string path)
	{
		Package package = LoadPackage(path);
		List<ProductAttribute> list = new List<ProductAttribute>();
		int num = package.Names.IndexOf("Product_TA");
		if (num < 0)
		{
			return list;
		}
		for (int i = 0; i < package.Exports.Count; i++)
		{
			ExportEntry exportEntry = package.Exports[i];
			if ((exportEntry.ClassIndex - 1 != num && (exportEntry.ClassIndex <= 0 || exportEntry.ClassIndex - 1 >= package.Exports.Count || package.Exports[exportEntry.ClassIndex - 1].ObjectNameIdx != num)) || ResolveIndexName(package, exportEntry.ClassIndex) != "Product_TA" || exportEntry.SerialSize <= 0 || exportEntry.SerialOffset + exportEntry.SerialSize > package.Data.LongLength)
			{
				continue;
			}
			string text = NameOf(package, exportEntry.ObjectNameIdx);
			string text2 = null;
			int num2 = (int)exportEntry.SerialOffset;
			int num3 = num2 + exportEntry.SerialSize;
			int num4 = num2;
			while (num4 < num3)
			{
				if (package.Data[num4] >= 32 && package.Data[num4] <= 126)
				{
					int j;
					for (j = num4; j < num3 && package.Data[j] >= 32 && package.Data[j] <= 126; j++)
					{
					}
					if (j - num4 >= 4)
					{
						string text3 = Encoding.ASCII.GetString(package.Data, num4, j - num4);
						if (text3.Contains('.') && text3 != text)
						{
							text2 = text3;
						}
					}
					num4 = j;
				}
				else
				{
					num4++;
				}
			}
			list.Add(new ProductAttribute
			{
				ObjectName = text,
				EmbeddedValue = (text2 ?? ""),
				SerialSize = exportEntry.SerialSize
			});
		}
		return list;
	}

	public static List<string> ValidateExportTableStride(byte[] plain)
	{
		List<string> list = new List<string>();
		Header header = ParseHeader(plain);
		bool flag = header.LicenseeVersion >= 22;
		List<ExportEntry> list2 = ParseExportTable(plain, header, flag);
		int value = list2.Count((ExportEntry e) => e.NetCount != 0);
		list.Add($"[info] {list2.Count} exports, useI64Offsets={flag}, exports with NetObjectCount!=0: {value}");
		int num = 0;
		for (int num2 = 0; num2 < list2.Count; num2++)
		{
			ExportEntry exportEntry = list2[num2];
			bool num3 = exportEntry.SerialSizePos % 72 == 60;
			bool flag2 = exportEntry.SerialOffsetPos % 72 == 48 || exportEntry.SerialOffsetPos % 72 == 64;
			if (!num3 || !flag2)
			{
				num++;
				if (num <= 20)
				{
					list.Add($"  export[{num2}] name='{((exportEntry.ObjectNameIdx < header.NameCount) ? "?" : "?")}' rowStart={exportEntry.RowStart} netCount={exportEntry.NetCount} serialSizePos={exportEntry.SerialSizePos}(%72={exportEntry.SerialSizePos % 72}, expect {60}) serialOffsetPos={exportEntry.SerialOffsetPos}(%72={exportEntry.SerialOffsetPos % 72}, expect {48}/{64})");
				}
			}
		}
		list.Add($"[result] {num} export(s) whose real field position disagrees with the stride-72 heuristic");
		return list;
	}

	public static List<(int RowStart, int SerialSizePos, int SerialOffsetPos, int SerialSizeValue, long SerialOffsetValue)> GetExportSerialFieldPositions(byte[] plain)
	{
		Header header = ParseHeader(plain);
		bool useI64Offsets = header.LicenseeVersion >= 22;
		return (from e in ParseExportTable(plain, header, useI64Offsets)
			select (RowStart: e.RowStart, SerialSizePos: e.SerialSizePos, SerialOffsetPos: e.SerialOffsetPos, SerialSize: e.SerialSize, SerialOffset: e.SerialOffset)).ToList();
	}

	public static List<string> FindExportsByName(string path, string nameContains)
	{
		Package package = LoadPackage(path);
		List<string> list = new List<string>();
		for (int i = 0; i < package.Exports.Count; i++)
		{
			ExportEntry exportEntry = package.Exports[i];
			string text = NameOf(package, exportEntry.ObjectNameIdx);
			if (text.IndexOf(nameContains, StringComparison.OrdinalIgnoreCase) >= 0)
			{
				string value = ResolveIndexName(package, exportEntry.ClassIndex);
				list.Add($"export[{i}] name='{text}' class='{value}' serialOffset={exportEntry.SerialOffset} serialSize={exportEntry.SerialSize}");
			}
		}
		list.Add($"[info] total exports: {package.Exports.Count}, decompressed data length: {package.Data.Length:N0}");
		return list;
	}

	public static OffsetIdentity? DescribeOffset(string path, int offset)
	{
		return DescribeOffsetInPackage(LoadPackage(path), offset);
	}

	public static OffsetIdentity? DescribeOffsetInBuffer(byte[] plain, int offset)
	{
		return DescribeOffsetInPackage(ParsePackageFromBuffer(plain), offset);
	}

	private static OffsetIdentity? DescribeOffsetInPackage(Package pkg, int offset)
	{
		var (exportIndex, exportEntry) = FindOwningExport(pkg, offset);
		if (exportEntry == null)
		{
			return null;
		}
		List<string> list = new List<string>();
		int num = exportEntry.PackageIndex;
		for (int i = 0; i < 32; i++)
		{
			if (num == 0)
			{
				break;
			}
			string text = ResolveIndexName(pkg, num);
			string text2 = ((num > 0 && num - 1 < pkg.Exports.Count) ? ExportClassName(pkg, pkg.Exports[num - 1]) : "<import>");
			list.Add(text + " (" + text2 + ")");
			num = ((num > 0 && num - 1 < pkg.Exports.Count) ? pkg.Exports[num - 1].PackageIndex : 0);
		}
		return new OffsetIdentity
		{
			ExportIndex = exportIndex,
			ObjectName = NameOf(pkg, exportEntry.ObjectNameIdx),
			ClassName = ResolveIndexName(pkg, exportEntry.ClassIndex),
			SuperName = ResolveIndexName(pkg, exportEntry.SuperIndex),
			OuterName = ResolveIndexName(pkg, exportEntry.PackageIndex),
			OuterIndexRaw = exportEntry.PackageIndex,
			SerialOffset = exportEntry.SerialOffset,
			SerialSize = exportEntry.SerialSize,
			OuterChain = list
		};
	}

	public static List<string> DumpAllRawLinearColorHits(string path)
	{
		Package pkg = LoadPackage(path);
		List<string> list = new List<string>();
		foreach (TaggedHit item3 in ScanStructTagged(pkg, "LinearColor", 16, 4))
		{
			string text = NameOf(pkg, item3.FieldNameIdx);
			string value = ResolveSiblingParamName(pkg, item3.Offset) ?? text;
			(int Idx, ExportEntry? Export) tuple = FindOwningExport(pkg, item3.Offset);
			int item = tuple.Idx;
			ExportEntry item2 = tuple.Export;
			string value2 = ((item2 != null) ? NameOf(pkg, item2.ObjectNameIdx) : null);
			string text2 = ExportClassName(pkg, item2);
			float num = item3.Floats[0];
			float num2 = item3.Floats[1];
			float num3 = item3.Floats[2];
			float num4 = item3.Floats[3];
			float num5 = num3;
			float num6 = num2;
			float num7 = num;
			bool value3 = InRange(num7) && InRange(num6) && InRange(num5) && InRange(num4);
			bool value4 = IsNoise(text, text2);
			list.Add($"off=0x{item3.Offset:X} export[{item}]='{value2}' class='{text2}' field='{text}' param='{value}' R={num7:F6} G={num6:F6} B={num5:F6} A={num4:F6} inRange={value3} noise={value4}");
		}
		return list;
	}

	public static ApplyColorResult ApplyColor(string sourcePath, string destPath, byte r, byte g, byte b, string? paintCategory = null)
	{
		Package package;
		try
		{
			package = LoadPackage(sourcePath);
		}
		catch (Exception ex)
		{
			return new ApplyColorResult
			{
				Ok = false,
				Error = "Failed to read/decrypt UPK: " + ex.Message
			};
		}
		List<ColorSlot> list = DetectSlots(package, paintCategory);
		CheckReachability(package, list);
		List<ColorSlot> list2 = list.Where((ColorSlot s) => s.Confidence == "CONFIDENT").ToList();
		string status = ((list2.Count > 0) ? "CONFIDENT_COLORABLE" : ((list.Count > 0) ? "LOW_CONFIDENCE" : "NOT_COLORABLE"));
		if (list2.Count == 0)
		{
			return new ApplyColorResult
			{
				Ok = false,
				Error = "This item doesn't support custom colors",
				Status = status
			};
		}
		float value = (float)(int)r / 255f;
		float value2 = (float)(int)g / 255f;
		float value3 = (float)(int)b / 255f;
		foreach (ColorSlot item in list2)
		{
			WriteFloatLE(package.Data, item.ValueOffset, value);
			WriteFloatLE(package.Data, item.ValueOffset + 4, value2);
			WriteFloatLE(package.Data, item.ValueOffset + 8, value3);
			MarkChunkModified(package, item.ValueOffset);
		}
		try
		{
			byte[] bytes = WriteBack(package);
			string directoryName = Path.GetDirectoryName(destPath);
			if (!string.IsNullOrEmpty(directoryName))
			{
				Directory.CreateDirectory(directoryName);
			}
			File.WriteAllBytes(destPath, bytes);
			return new ApplyColorResult
			{
				Ok = true,
				SlotsPatched = list2.Count,
				Status = status
			};
		}
		catch (Exception ex2)
		{
			return new ApplyColorResult
			{
				Ok = false,
				Error = "Write-back failed: " + ex2.Message,
				Status = status
			};
		}
	}

	public static ApplyColorResult ApplyColorToNamedExport(string sourcePath, string destPath, string exportName, string paramName, byte r, byte g, byte b)
	{
		Package package;
		try
		{
			package = LoadPackage(sourcePath);
		}
		catch (Exception ex)
		{
			return new ApplyColorResult
			{
				Ok = false,
				Error = "Failed to read/decrypt UPK: " + ex.Message
			};
		}
		List<ColorSlot> list = (from s in DetectSlots(package)
			where string.Equals(s.ExportName, exportName, StringComparison.OrdinalIgnoreCase) && string.Equals(s.ParamName, paramName, StringComparison.OrdinalIgnoreCase)
			select s).ToList();
		if (list.Count == 0)
		{
			return new ApplyColorResult
			{
				Ok = false,
				Error = $"Expected color slot '{exportName}.{paramName}' not found in {Path.GetFileName(sourcePath)}"
			};
		}
		float value = (float)(int)r / 255f;
		float value2 = (float)(int)g / 255f;
		float value3 = (float)(int)b / 255f;
		foreach (ColorSlot item in list)
		{
			WriteFloatLE(package.Data, item.ValueOffset, value);
			WriteFloatLE(package.Data, item.ValueOffset + 4, value2);
			WriteFloatLE(package.Data, item.ValueOffset + 8, value3);
			MarkChunkModified(package, item.ValueOffset);
		}
		try
		{
			byte[] bytes = WriteBack(package);
			string directoryName = Path.GetDirectoryName(destPath);
			if (!string.IsNullOrEmpty(directoryName))
			{
				Directory.CreateDirectory(directoryName);
			}
			File.WriteAllBytes(destPath, bytes);
			return new ApplyColorResult
			{
				Ok = true,
				SlotsPatched = list.Count,
				Status = "CONFIDENT_COLORABLE"
			};
		}
		catch (Exception ex2)
		{
			return new ApplyColorResult
			{
				Ok = false,
				Error = "Write-back failed: " + ex2.Message
			};
		}
	}

	public static List<(string Name, string Type, int Size, string ValuePreview, int Offset)> DumpExportProperties(string path, string exportName)
	{
		Package package = LoadPackage(path);
		int num = -1;
		for (int i = 0; i < package.Exports.Count; i++)
		{
			if (string.Equals(NameOf(package, package.Exports[i].ObjectNameIdx), exportName, StringComparison.OrdinalIgnoreCase))
			{
				num = i;
				break;
			}
		}
		if (num < 0)
		{
			throw new InvalidOperationException("export not found: " + exportName);
		}
		ExportEntry exportEntry = package.Exports[num];
		R r = new R(package.Data, (int)exportEntry.SerialOffset);
		List<(string, string, int, string, int)> list = new List<(string, string, int, string, int)>();
		while (r.P < exportEntry.SerialOffset + exportEntry.SerialSize)
		{
			int p = r.P;
			string text = NameOf(package, r.FName().Idx);
			if (text == "None")
			{
				list.Add(("None", "", 0, "", p));
				break;
			}
			string text2 = NameOf(package, r.FName().Idx);
			int num2 = r.I32();
			int num3 = r.I32();
			string text3 = "";
			if (text2 == "StructProperty")
			{
				text3 = NameOf(package, r.FName().Idx);
			}
			if (text2 == "ByteProperty")
			{
				text3 = NameOf(package, r.FName().Idx);
			}
			if (text2 == "BoolProperty")
			{
				list.Add((text, text2, num2, (r.Raw(1)[0] != 0).ToString(), p));
				continue;
			}
			int p2 = r.P;
			string item;
			try
			{
				item = text2 switch
				{
					"IntProperty" => r.I32().ToString(), 
					"FloatProperty" => BitConverter.ToSingle(package.Data, r.P).ToString("0.###"), 
					"NameProperty" => NameOf(package, r.FName().Idx), 
					"ObjectProperty" => ResolveIndexName(package, r.I32()), 
					"ByteProperty" => (num2 != 1) ? NameOf(package, r.FName().Idx) : r.Raw(1)[0].ToString(), 
					"StrProperty" => r.FString(), 
					"StructProperty" => $"<struct {text3}, {num2} bytes>", 
					"ArrayProperty" => $"<array, {num2} bytes>", 
					_ => $"<{num2} bytes>", 
				};
			}
			catch
			{
				item = "<parse error>";
			}
			r.P = p2 + num2;
			list.Add((text, (text2 == "ByteProperty" && text3 != "") ? (text2 + "<" + text3 + ">") : text2, num2, item, p));
			if (num3 != 0)
			{
				list[list.Count - 1] = (list[list.Count - 1].Item1 + $"[{num3}]", list[list.Count - 1].Item2, list[list.Count - 1].Item3, list[list.Count - 1].Item4, list[list.Count - 1].Item5);
			}
		}
		return list;
	}

	public static Dictionary<string, object> ApplyRawTextures(string sourcePath, string destPath, Dictionary<string, (byte[] Bytes, int Width, int Height)> textures)
	{
		try
		{
			Package package = LoadPackage(sourcePath);
			int num = 0;
			foreach (KeyValuePair<string, (byte[], int, int)> texture in textures)
			{
				texture.Deconstruct(out var key, out var value);
				(byte[], int, int) tuple = value;
				string text = key;
				byte[] item = tuple.Item1;
				int item2 = tuple.Item2;
				int item3 = tuple.Item3;
				int num2 = -1;
				for (int i = 0; i < package.Exports.Count; i++)
				{
					if (string.Equals(NameOf(package, package.Exports[i].ObjectNameIdx), text, StringComparison.OrdinalIgnoreCase))
					{
						num2 = i;
						break;
					}
				}
				if (num2 < 0)
				{
					return new Dictionary<string, object>
					{
						["ok"] = false,
						["error"] = "Texture export not found: " + text
					};
				}
				ExportEntry exportEntry = package.Exports[num2];
				int num3 = item2 * item3;
				int num4 = exportEntry.SerialSize - num3 - 60;
				if (num4 < 0 || num4 > 4096)
				{
					return new Dictionary<string, object>
					{
						["ok"] = false,
						["error"] = $"{text}: unexpected serialSize={exportEntry.SerialSize} for {item2}x{item3} (derived header size {num4} looks wrong)"
					};
				}
				if (item.Length != num3)
				{
					return new Dictionary<string, object>
					{
						["ok"] = false,
						["error"] = $"{text}: encoded texture is {item.Length} bytes, expected {num3} for {item2}x{item3}"
					};
				}
				int num5 = (int)exportEntry.SerialOffset + num4;
				if (num5 + num3 + 60 > package.Data.Length)
				{
					return new Dictionary<string, object>
					{
						["ok"] = false,
						["error"] = text + ": pixel data range out of bounds"
					};
				}
				Buffer.BlockCopy(item, 0, package.Data, num5, num3);
				MarkRangeModified(package, num5, num3);
				num++;
			}
			byte[] bytes = WriteBackInPlace(package) ?? WriteBack(package);
			string directoryName = Path.GetDirectoryName(destPath);
			if (!string.IsNullOrEmpty(directoryName))
			{
				Directory.CreateDirectory(directoryName);
			}
			File.WriteAllBytes(destPath, bytes);
			return new Dictionary<string, object>
			{
				["ok"] = true,
				["patched"] = num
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
	}

	public static Dictionary<string, object> ApplyRawBytesAtOffsets(string sourcePath, string destPath, List<(int Offset, byte[] Bytes)> patches)
	{
		try
		{
			Package package = LoadPackage(sourcePath);
			foreach (var (num, array) in patches)
			{
				if (num < 0 || num + array.Length > package.Data.Length)
				{
					return new Dictionary<string, object>
					{
						["ok"] = false,
						["error"] = $"offset {num} out of bounds"
					};
				}
				Buffer.BlockCopy(array, 0, package.Data, num, array.Length);
				MarkRangeModified(package, num, array.Length);
			}
			byte[] bytes = WriteBackInPlace(package) ?? WriteBack(package);
			string directoryName = Path.GetDirectoryName(destPath);
			if (!string.IsNullOrEmpty(directoryName))
			{
				Directory.CreateDirectory(directoryName);
			}
			File.WriteAllBytes(destPath, bytes);
			return new Dictionary<string, object> { ["ok"] = true };
		}
		catch (Exception ex)
		{
			return new Dictionary<string, object>
			{
				["ok"] = false,
				["error"] = ex.Message
			};
		}
	}

	private static void WriteFloatLE(byte[] data, int offset, float value)
	{
		BitConverter.GetBytes(value).CopyTo(data, offset);
	}

    private static void MarkRangeModified(Package package, int offset, int length)
    {
        long end = (long)offset + length;
        for (int i = 0; i < package.Chunks.Count; ++i) {
            var chunk = package.Chunks[i];
            if (offset < chunk.UncOff + chunk.UncSize && end > chunk.UncOff)
                package.ModifiedChunkIndexes.Add(i);
        }
    }

	private static void MarkChunkModified(Package pkg, int absoluteOffset)
	{
		for (int i = 0; i < pkg.Chunks.Count; i++)
		{
			ChunkInfo chunkInfo = pkg.Chunks[i];
			if (absoluteOffset >= chunkInfo.UncOff && absoluteOffset < chunkInfo.UncOff + chunkInfo.UncSize)
			{
				pkg.ModifiedChunkIndexes.Add(i);
				break;
			}
		}
	}

	private static byte[]? WriteBackInPlace(Package pkg)
	{
		if (pkg.ModifiedChunkIndexes.Count == 0)
		{
			return pkg.RawFile;
		}
		byte[] array = (byte[])pkg.RawFile.Clone();
		foreach (int modifiedChunkIndex in pkg.ModifiedChunkIndexes)
		{
			ChunkInfo chunkInfo = pkg.Chunks[modifiedChunkIndex];
			byte[] array2 = CompressIntoChunk(pkg.Data[(int)chunkInfo.UncOff..((int)chunkInfo.UncOff + chunkInfo.UncSize)], chunkInfo.BlkSize);
			if (array2.Length > chunkInfo.PhysicalSize)
			{
				return null;
			}
			Buffer.BlockCopy(array2, 0, array, (int)chunkInfo.CompOff, array2.Length);
			int index = (int)chunkInfo.CompOff + array2.Length;
			int num = chunkInfo.PhysicalSize - array2.Length;
			if (num > 0)
			{
				Array.Clear(array, index, num);
			}
		}
		return array;
	}

	private static byte[] WriteBack(Package pkg)
	{
		if (pkg.ModifiedChunkIndexes.Count == 0)
		{
			return pkg.RawFile;
		}
		List<(ChunkInfo, int)> list = (from t in pkg.Chunks.Select((ChunkInfo c, int i) => (Chunk: c, Index: i))
			orderby t.Chunk.CompOff
			select t).ToList();
		using MemoryStream memoryStream = new MemoryStream(pkg.RawFile.Length + 4096);
		long num = 0L;
		long[] array = new long[pkg.Chunks.Count];
		int[] array2 = new int[pkg.Chunks.Count];
		foreach (var (chunkInfo, num2) in list)
		{
			if (chunkInfo.CompOff < num)
			{
				throw new InvalidDataException("Overlapping/out-of-order compressed chunks — refusing to write back.");
			}
			memoryStream.Write(pkg.RawFile, (int)num, (int)(chunkInfo.CompOff - num));
			long position = memoryStream.Position;
			if (pkg.ModifiedChunkIndexes.Contains(num2))
			{
				int num3 = (int)Math.Max((num2 + 1 < pkg.Chunks.Count) ? (pkg.Chunks[num2 + 1].UncOff - chunkInfo.UncOff) : chunkInfo.UncSize, chunkInfo.UncSize);
				byte[] array3 = CompressIntoChunk(pkg.Data[(int)chunkInfo.UncOff..((int)chunkInfo.UncOff + num3)], chunkInfo.BlkSize);
				memoryStream.Write(array3, 0, array3.Length);
				array2[num2] = array3.Length;
			}
			else
			{
				memoryStream.Write(pkg.RawFile, (int)chunkInfo.CompOff, chunkInfo.PhysicalSize);
				array2[num2] = chunkInfo.PhysicalSize;
			}
			array[num2] = position;
			num = chunkInfo.CompOff + chunkInfo.PhysicalSize;
		}
		memoryStream.Write(pkg.RawFile, (int)num, pkg.RawFile.Length - (int)num);
		byte[] array4 = memoryStream.ToArray();
		byte[] array5 = (byte[])pkg.DecryptedHeader.Clone();
		for (int num4 = 0; num4 < pkg.Chunks.Count; num4++)
		{
			int num5 = pkg.Chunks[num4].TableEntryOffset + (pkg.UseI64Offsets ? 8 : 4) + 4;
			if (pkg.UseI64Offsets)
			{
				BitConverter.GetBytes(array[num4]).CopyTo(array5, num5);
				BitConverter.GetBytes(array2[num4]).CopyTo(array5, num5 + 8);
			}
			else
			{
				BitConverter.GetBytes((int)array[num4]).CopyTo(array5, num5);
				BitConverter.GetBytes(array2[num4]).CopyTo(array5, num5 + 4);
			}
		}
		byte[] array6 = UpkPatcher.AesEncrypt(array5, pkg.Key);
		if (array6.Length != pkg.EncSize)
		{
			throw new InvalidDataException("Re-encrypted header size mismatch — refusing to write back.");
		}
		if (pkg.No + pkg.EncSize > array4.Length)
		{
			throw new InvalidDataException("Header region no longer fits in the rewritten file.");
		}
		Buffer.BlockCopy(array6, 0, array4, pkg.No, array6.Length);
		return array4;
	}

	private static byte[] CompressIntoChunk(byte[] payload, int blkSize)
	{
		if (blkSize <= 0)
		{
			blkSize = 131072;
		}
		List<byte[]> list = new List<byte[]>();
		for (int i = 0; i < payload.Length; i += blkSize)
		{
			int num = Math.Min(i + blkSize, payload.Length);
			list.Add(BallPatcher.ZlibCompress(payload[i..num]));
		}
		if (list.Count == 0)
		{
			list.Add(BallPatcher.ZlibCompress(Array.Empty<byte>()));
		}
		int count = list.Count;
		int num2 = list.Sum((byte[] b) => b.Length);
		int num3 = payload.Length;
		byte[] array = new byte[16 + count * 8];
		BitConverter.GetBytes(2653586369u).CopyTo(array, 0);
		BitConverter.GetBytes((uint)blkSize).CopyTo(array, 4);
		BitConverter.GetBytes((uint)num2).CopyTo(array, 8);
		BitConverter.GetBytes((uint)num3).CopyTo(array, 12);
		for (int num4 = 0; num4 < count; num4++)
		{
			BitConverter.GetBytes(list[num4].Length).CopyTo(array, 16 + num4 * 8);
			BitConverter.GetBytes(Math.Min(blkSize, num3 - num4 * blkSize)).CopyTo(array, 16 + num4 * 8 + 4);
		}
		byte[] array2 = new byte[array.Length + num2];
		array.CopyTo(array2, 0);
		int num5 = array.Length;
		foreach (byte[] item in list)
		{
			item.CopyTo(array2, num5);
			num5 += item.Length;
		}
		return array2;
	}
}
