using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;

namespace RocketSwap.Textures;

[Obfuscation(Exclude = false)]
internal static class UpkPatcher
{
	private record UpkInfo(int Ths, int Nc, int No, int Gs, int Ccio, int Lbs, int GsPos, int CcioPos);

	private record NtEntry(int Index, int Off, int Len, string Name);

	internal readonly record struct RawHeaderInfo(int Ths, int Nc, int No, int Gs, int Ccio, int Lbs);

	private static readonly byte[] DefaultKey = new byte[32]
	{
		199, 223, 107, 19, 37, 42, 204, 113, 71, 187,
		81, 201, 138, 215, 227, 75, 127, 229, 0, 183,
		127, 165, 250, 178, 147, 226, 242, 78, 107, 23,
		231, 121
	};

	private static readonly Dictionary<string, byte[]> KeyCache = new Dictionary<string, byte[]>();

	private static List<byte[]>? _cachedKeys;

	private const string TargetSkinPkg = "skin_grain_flames_SF";

	private const string TargetSkinPkgShort = "skin_grain_flames";

	private const string TargetWheelPkg = "WHEEL_Vortex_SF";

	private const string TargetWheelPkgShort = "WHEEL_Vortex";

	private const string TargetBoostPkg = "Boost_Standard_SF";

	private const string TargetBoostPkgShort = "Boost_Standard";

	private const string TargetExplosionPkg = "Explosion_Fireworks_SF";

	private const string TargetExplosionPkgShort = "Explosion_Fireworks";

	private const string TargetBodyPkg = "Body_Octane_SF";

	private const string TargetBodyPkgShort = "Body_Octane";

	private static List<byte[]> GetKeys()
	{
		if (_cachedKeys != null)
		{
			return _cachedKeys;
		}
		_cachedKeys = new List<byte[]> { DefaultKey };
		try
		{
			string text = EmbeddedFiles.ReadAllText("assets/upk_keys.txt");
			if (text != null)
			{
				string[] array = text.Split('\n');
				for (int i = 0; i < array.Length; i++)
				{
					string text2 = array[i].Trim();
					if (string.IsNullOrEmpty(text2))
					{
						continue;
					}
					try
					{
						byte[] array2 = Convert.FromBase64String(text2);
						if (array2.Length == 32 && !Enumerable.SequenceEqual(array2, DefaultKey))
						{
							_cachedKeys.Add(array2);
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
		return _cachedKeys;
	}

	internal static byte[] AesDecrypt(byte[] data, byte[] key)
	{
		using Aes aes = Aes.Create();
		aes.Key = key;
		aes.Mode = CipherMode.ECB;
		aes.Padding = PaddingMode.None;
		using ICryptoTransform cryptoTransform = aes.CreateDecryptor();
		return cryptoTransform.TransformFinalBlock(data, 0, data.Length);
	}

	internal static byte[] AesEncrypt(byte[] data, byte[] key)
	{
		using Aes aes = Aes.Create();
		aes.Key = key;
		aes.Mode = CipherMode.ECB;
		aes.Padding = PaddingMode.None;
		using ICryptoTransform cryptoTransform = aes.CreateEncryptor();
		return cryptoTransform.TransformFinalBlock(data, 0, data.Length);
	}

	private static UpkInfo ReadInfo(byte[] data)
	{
		UpkHeaderCommon.Fields fields = UpkHeaderCommon.Read(data);
		return new UpkInfo(fields.Ths, fields.Nc, fields.No, fields.Gs, fields.Ccio, 0, fields.GsPos, fields.CcioPos);
	}

	private static byte[] FindKey(byte[] data, UpkInfo info, string cacheKey = "")
	{
		if (!string.IsNullOrEmpty(cacheKey) && KeyCache.TryGetValue(cacheKey, out byte[] value))
		{
			return value;
		}
		int no = info.No;
		int ths = info.Ths;
		int gs = info.Gs;
		int nc = info.Nc;
		int num = (ths - gs - no + 15) & -16;
		foreach (byte[] key in GetKeys())
		{
			try
			{
				byte[] array = new byte[num];
				Buffer.BlockCopy(data, no, array, 0, num);
				byte[] array2 = AesDecrypt(array, key);
				int num2 = 0;
				bool flag = true;
				for (int i = 0; i < Math.Min(nc, 5); i++)
				{
					int num3 = BitConverter.ToInt32(array2, num2);
					if (num3 <= 0 || num3 > 512 || num2 + 4 + num3 > array2.Length)
					{
						flag = false;
						break;
					}
					num2 += 4 + num3 + 8;
				}
				if (flag)
				{
					if (!string.IsNullOrEmpty(cacheKey))
					{
						KeyCache[cacheKey] = key;
					}
					return key;
				}
			}
			catch
			{
			}
		}
		return DefaultKey;
	}

	private static (byte[] Decrypted, int EncSize, byte[] Key) DecryptRegion(byte[] data, UpkInfo info, string sourcePath = "")
	{
		int no = info.No;
		int ths = info.Ths;
		int gs = info.Gs;
		int num = (ths - gs - no + 15) & -16;
		if (no + num > data.Length)
		{
			throw new InvalidDataException($"File too small for header region (no={no}, enc_size={num}, file_size={data.Length}). Possibly a stub / TFC file.");
		}
		byte[] array = FindKey(data, info, sourcePath);
		byte[] array2 = new byte[num];
		Buffer.BlockCopy(data, no, array2, 0, num);
		return (Decrypted: AesDecrypt(array2, array), EncSize: num, Key: array);
	}

	private static List<NtEntry> ScanNameTable(byte[] dec, int nc)
	{
		List<NtEntry> list = new List<NtEntry>(nc);
		int num = 0;
		for (int i = 0; i < nc; i++)
		{
			int off = num;
			int num2 = BitConverter.ToInt32(dec, num);
			if (num2 <= 0 || num2 > 512)
			{
				throw new InvalidDataException($"Name table entry [{i}]: invalid length={num2} at pos={num}");
			}
			string name = Encoding.Latin1.GetString(dec, num + 4, num2 - 1);
			num += 4 + num2 + 8;
			list.Add(new NtEntry(i, off, num2, name));
		}
		return list;
	}

	private static (byte[] NewDec, int Delta) ReplaceNameEntry(byte[] dec, List<NtEntry> entries, string oldName, string newName)
	{
		foreach (NtEntry entry in entries)
		{
			if (!(entry.Name.TrimEnd('\0') != oldName))
			{
				int off = entry.Off;
				int len = entry.Len;
				byte[] bytes = Encoding.Latin1.GetBytes(newName + "\0");
				int num = bytes.Length;
				if (num <= len)
				{
					byte[] array = new byte[len];
					Buffer.BlockCopy(bytes, 0, array, 0, bytes.Length);
					WriteInt32LE(dec, off, len);
					Buffer.BlockCopy(array, 0, dec, off + 4, len);
					return (NewDec: dec, Delta: 0);
				}
				int item = num - len;
				WriteInt32LE(dec, off, num);
				byte[] array2 = new byte[off + 4];
				Buffer.BlockCopy(dec, 0, array2, 0, array2.Length);
				byte[] array3 = new byte[dec.Length - (off + 4 + len)];
				Buffer.BlockCopy(dec, off + 4 + len, array3, 0, array3.Length);
				byte[] array4 = new byte[array2.Length + bytes.Length + array3.Length];
				Buffer.BlockCopy(array2, 0, array4, 0, array2.Length);
				Buffer.BlockCopy(bytes, 0, array4, array2.Length, bytes.Length);
				Buffer.BlockCopy(array3, 0, array4, array2.Length + bytes.Length, array3.Length);
				return (NewDec: array4, Delta: item);
			}
		}
		return (NewDec: dec, Delta: 0);
	}

	private static bool IsCompatible(string sourcePath)
	{
		try
		{
			byte[] data = File.ReadAllBytes(sourcePath);
			UpkInfo upkInfo = ReadInfo(data);
			List<NtEntry> source = ScanNameTable(DecryptRegion(data, upkInfo, sourcePath).Decrypted, upkInfo.Nc);
			string pkg = Path.GetFileNameWithoutExtension(sourcePath);
			return source.Any((NtEntry e) => e.Name.TrimEnd('\0') == pkg);
		}
		catch
		{
			return false;
		}
	}

	public static bool IsSkinCompatible(string sourcePath)
	{
		return IsCompatible(sourcePath);
	}

	public static bool IsWheelCompatible(string sourcePath)
	{
		return IsCompatible(sourcePath);
	}

	public static bool IsBoostCompatible(string sourcePath)
	{
		return IsCompatible(sourcePath);
	}

	public static bool IsExplosionCompatible(string sourcePath)
	{
		try
		{
			byte[] data = File.ReadAllBytes(sourcePath);
			UpkInfo upkInfo = ReadInfo(data);
			List<NtEntry> source = ScanNameTable(DecryptRegion(data, upkInfo, sourcePath).Decrypted, upkInfo.Nc);
			string pkg = Path.GetFileNameWithoutExtension(sourcePath);
			return source.Any((NtEntry e) => e.Name.TrimEnd('\0') == pkg);
		}
		catch
		{
			return false;
		}
	}

	public static bool IsBodyCompatible(string sourcePath)
	{
		return IsCompatible(sourcePath);
	}

	internal static RawHeaderInfo ReadRawHeaderInfo(byte[] data)
	{
		UpkInfo upkInfo = ReadInfo(data);
		return new RawHeaderInfo(upkInfo.Ths, upkInfo.Nc, upkInfo.No, upkInfo.Gs, upkInfo.Ccio, upkInfo.Lbs);
	}

	internal static byte[] FindKeyForRawFile(byte[] data, string cacheKey = "")
	{
		UpkInfo info = ReadInfo(data);
		return FindKey(data, info, cacheKey);
	}

	public static void PatchUpk(string sourcePath, string destPath, string targetPkg, string targetPkgShort, string? echoBackupPath = null)
	{
		string srcPkg = Path.GetFileNameWithoutExtension(sourcePath);
		string text;
		if (!srcPkg.EndsWith("_SF", StringComparison.Ordinal))
		{
			text = srcPkg;
		}
		else
		{
			string text2 = srcPkg;
			text = text2.Substring(0, text2.Length - 3);
		}
		string oldName = text;
		byte[] data = (byte[])File.ReadAllBytes(sourcePath).Clone();
		UpkInfo upkInfo = ReadInfo(data);
		(byte[] Decrypted, int EncSize, byte[] Key) tuple = DecryptRegion(data, upkInfo, sourcePath);
		byte[] item = tuple.Decrypted;
		byte[] key = tuple.Key;
		string[] array = new string[2]
		{
			destPath + ".bak",
			destPath
		};
		foreach (string text3 in array)
		{
			if (File.Exists(text3))
			{
				try
				{
					byte[] data2 = File.ReadAllBytes(text3);
					UpkInfo info = ReadInfo(data2);
					key = FindKey(data2, info, text3);
				}
				catch
				{
					continue;
				}
				break;
			}
		}
		if (!ScanNameTable(item, upkInfo.Nc).Any((NtEntry e) => e.Name.TrimEnd('\0') == srcPkg))
		{
			throw new InvalidOperationException($"Name \"{srcPkg}\" not found in name table of {sourcePath}. " + "The file may not be supported.");
		}
		int num = 0;
		(byte[] NewDec, int Delta) tuple2 = ReplaceNameEntry(item, ScanNameTable(item, upkInfo.Nc), srcPkg, targetPkg);
		item = tuple2.NewDec;
		int item2 = tuple2.Delta;
		num += item2;
		(byte[] NewDec, int Delta) tuple3 = ReplaceNameEntry(item, ScanNameTable(item, upkInfo.Nc), oldName, targetPkgShort);
		item = tuple3.NewDec;
		int item3 = tuple3.Delta;
		num += item3;
		data = ApplyDeltas(data, item, upkInfo, num);
		(byte[] ReEnc, int NewEncSize, int OldEncSize) tuple4 = ReEncrypt(item, upkInfo, num, key);
		byte[] item4 = tuple4.ReEnc;
		int item5 = tuple4.NewEncSize;
		int item6 = tuple4.OldEncSize;
		data = SpliceEncrypted(data, item4, upkInfo.No, item6, item5);
		WriteOutput(destPath, data, echoBackupPath);
	}

	public static void PatchUpkPairs(string sourcePath, string destPath, IList<(string Old, string New)> namePairs, string? echoBackupPath = null)
	{
		if (namePairs.Count == 0)
		{
			throw new ArgumentException("namePairs list is empty — nothing to patch");
		}
		byte[] data = (byte[])File.ReadAllBytes(sourcePath).Clone();
		UpkInfo upkInfo = ReadInfo(data);
		(byte[] Decrypted, int EncSize, byte[] Key) tuple = DecryptRegion(data, upkInfo, sourcePath);
		byte[] item = tuple.Decrypted;
		byte[] key = tuple.Key;
		string[] array = new string[2]
		{
			destPath + ".bak",
			destPath
		};
		foreach (string text in array)
		{
			if (File.Exists(text))
			{
				try
				{
					byte[] data2 = File.ReadAllBytes(text);
					UpkInfo info = ReadInfo(data2);
					key = FindKey(data2, info, text);
				}
				catch
				{
					continue;
				}
				break;
			}
		}
		HashSet<string> oldNames = new HashSet<string>(namePairs.Select<(string, string), string>(((string Old, string New) p) => p.Old));
		if (!ScanNameTable(item, upkInfo.Nc).Any((NtEntry e) => oldNames.Contains(e.Name.TrimEnd('\0'))))
		{
			throw new InvalidOperationException($"None of the source names found in name table of {sourcePath}. Expected one of: {string.Join(", ", oldNames.Take(5))}");
		}
		int num = 0;
		foreach (var namePair in namePairs)
		{
			string item2 = namePair.Old;
			string item3 = namePair.New;
			(byte[] NewDec, int Delta) tuple2 = ReplaceNameEntry(item, ScanNameTable(item, upkInfo.Nc), item2, item3);
			item = tuple2.NewDec;
			int item4 = tuple2.Delta;
			num += item4;
		}
		data = ApplyDeltas(data, item, upkInfo, num);
		(byte[] ReEnc, int NewEncSize, int OldEncSize) tuple3 = ReEncrypt(item, upkInfo, num, key);
		byte[] item5 = tuple3.ReEnc;
		int item6 = tuple3.NewEncSize;
		int item7 = tuple3.OldEncSize;
		data = SpliceEncrypted(data, item5, upkInfo.No, item7, item6);
		WriteOutput(destPath, data, echoBackupPath);
	}

	private static byte[] ApplyDeltas(byte[] data, byte[] dec, UpkInfo info, int totalDelta)
	{
		if (totalDelta == 0)
		{
			return data;
		}
		int no = info.No;
		int num = info.Ths - info.Gs - no;
		int num2 = (num + 15) & -16;
		int num3 = ((num + totalDelta + 15) & -16) - num2;
		int ccio = info.Ccio;
		WriteInt32LE(data, info.CcioPos, ccio + totalDelta);
		int[] array = new int[4] { 37, 45, 49, 53 };
		foreach (int num4 in array)
		{
			int num5 = BitConverter.ToInt32(data, num4);
			if (num5 > no)
			{
				WriteInt32LE(data, num4, num5 + totalDelta);
			}
		}
		int value = info.Gs + num3 - totalDelta;
		WriteInt32LE(data, info.GsPos, value);
		if (num3 != 0)
		{
			int num6 = ccio + totalDelta;
			int num7 = BitConverter.ToInt32(dec, num6);
			int num8 = UpkHeaderCommon.DetectChunkStride(dec, num6, num7);
			int num9 = num6 + 4;
			for (int j = 0; j < num7; j++)
			{
				long num10 = BitConverter.ToInt64(dec, num9 + 12);
				WriteInt64LE(dec, num9 + 12, num10 + num3);
				num9 += num8;
			}
			int value2 = info.Ths + num3;
			WriteInt32LE(data, 8, value2);
		}
		return data;
	}

	private static (byte[] ReEnc, int NewEncSize, int OldEncSize) ReEncrypt(byte[] dec, UpkInfo info, int totalDelta, byte[] key)
	{
		int no = info.No;
		int ths = info.Ths;
		int gs = info.Gs;
		int num = ths - gs - no;
		int item = (num + 15) & -16;
		int num2 = (num + totalDelta + 15) & -16;
		byte[] array = new byte[Math.Max(dec.Length, num2)];
		Buffer.BlockCopy(dec, 0, array, 0, dec.Length);
		byte[] array2 = new byte[num2];
		Buffer.BlockCopy(array, 0, array2, 0, num2);
		return (ReEnc: AesEncrypt(array2, key), NewEncSize: num2, OldEncSize: item);
	}

	private static byte[] SpliceEncrypted(byte[] data, byte[] reEnc, int no, int oldEncSize, int newEncSize)
	{
		if (newEncSize != oldEncSize)
		{
			byte[] array = new byte[data.Length - oldEncSize + newEncSize];
			Buffer.BlockCopy(data, 0, array, 0, no);
			Buffer.BlockCopy(reEnc, 0, array, no, reEnc.Length);
			Buffer.BlockCopy(data, no + oldEncSize, array, no + newEncSize, data.Length - no - oldEncSize);
			return array;
		}
		byte[] array2 = (byte[])data.Clone();
		Buffer.BlockCopy(reEnc, 0, array2, no, reEnc.Length);
		return array2;
	}

	private static void WriteOutput(string destPath, byte[] data, string? echoBackupPath = null)
	{
		string directoryName = Path.GetDirectoryName(destPath);
		if (!string.IsNullOrEmpty(directoryName))
		{
			Directory.CreateDirectory(directoryName);
		}
		File.WriteAllBytes(destPath, data);
		if (echoBackupPath != null)
		{
			GamePaths.SaveEchoBytes(data, echoBackupPath);
		}
	}

	public static List<(string Old, string New)> InferExplosionNamePairs(string donorUpk, string donorAssetPath, string targetUpk, string targetAssetPath)
	{
		string[] array = donorAssetPath.Split('.');
		string[] array2 = targetAssetPath.Split('.');
		HashSet<string> hashSet = array2.Select((string p) => p.ToLowerInvariant()).ToHashSet();
		List<(string, string)> list = new List<(string, string)>();
		HashSet<string> hashSet2 = new HashSet<string>();
		int num = array.Length;
		for (int num2 = 0; num2 < Math.Min(array.Length, array2.Length); num2++)
		{
			string text = array[num2];
			string text2 = array2[num2];
			if (!string.IsNullOrEmpty(text) && !string.IsNullOrEmpty(text2) && !(text == text2) && !hashSet2.Contains(text))
			{
				bool num3 = num2 == 0 || num2 == num - 1;
				bool flag = hashSet.Contains(text.ToLowerInvariant());
				if (num3 | flag)
				{
					hashSet2.Add(text);
					list.Add((text, text2));
				}
			}
		}
		string fileNameWithoutExtension = Path.GetFileNameWithoutExtension(donorUpk);
		string fileNameWithoutExtension2 = Path.GetFileNameWithoutExtension(targetUpk);
		if (fileNameWithoutExtension != fileNameWithoutExtension2 && !hashSet2.Contains(fileNameWithoutExtension))
		{
			hashSet2.Add(fileNameWithoutExtension);
			list.Add((fileNameWithoutExtension, fileNameWithoutExtension2));
		}
		return list;
	}

	public static void PatchSkinUpk(string sourcePath, string destPath, string? targetPkg = null, string? targetPkgShort = null, string? echoBackupPath = null)
	{
		PatchUpk(sourcePath, destPath, targetPkg ?? "skin_grain_flames_SF", targetPkgShort ?? "skin_grain_flames", echoBackupPath);
	}

	public static void PatchWheelUpk(string sourcePath, string destPath, string? echoBackupPath = null)
	{
		PatchUpk(sourcePath, destPath, "WHEEL_Vortex_SF", "WHEEL_Vortex", echoBackupPath);
	}

	public static void PatchBoostUpk(string sourcePath, string destPath, string? echoBackupPath = null)
	{
		PatchUpk(sourcePath, destPath, "Boost_Standard_SF", "Boost_Standard", echoBackupPath);
	}

	public static void PatchBoostBnk(string sourcePath, string destPath, uint destBankId, string? echoBackupPath = null)
	{
		byte[] array = File.ReadAllBytes(sourcePath);
		if (array.Length >= 16 && array[0] == 66 && array[1] == 75 && array[2] == 72 && array[3] == 68)
		{
			BitConverter.GetBytes(destBankId).CopyTo(array, 12);
		}
		string directoryName = Path.GetDirectoryName(destPath);
		if (!string.IsNullOrEmpty(directoryName))
		{
			Directory.CreateDirectory(directoryName);
		}
		File.WriteAllBytes(destPath, array);
		if (echoBackupPath != null)
		{
			GamePaths.SaveEchoBytes(array, echoBackupPath);
		}
	}

	public static void PatchExplosionUpk(string sourcePath, string destPath, string donorAssetPath, string targetAssetPath, string? echoBackupPath = null)
	{
		string fileName = Path.GetFileName(sourcePath);
		string fileName2 = Path.GetFileName(destPath);
		List<(string, string)> list = InferExplosionNamePairs(fileName, donorAssetPath, fileName2, targetAssetPath);
		if (list.Count == 0)
		{
			throw new InvalidOperationException($"No rename pairs found for {fileName} -> {fileName2}. " + "Donor and target may be identical.");
		}
		PatchUpkPairs(sourcePath, destPath, list, echoBackupPath);
	}

	public static void PatchBodyUpk(string sourcePath, string destPath, string? targetPkg = null, string? targetPkgShort = null, string? echoBackupPath = null)
	{
		PatchUpk(sourcePath, destPath, targetPkg ?? "Body_Octane_SF", targetPkgShort ?? "Body_Octane", echoBackupPath);
	}

	private static void WriteInt32LE(byte[] buf, int offset, int value)
	{
		BitConverter.GetBytes(value).CopyTo(buf, offset);
	}

	private static void WriteInt64LE(byte[] buf, int offset, long value)
	{
		BitConverter.GetBytes(value).CopyTo(buf, offset);
	}
}
