using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Reflection;
using System.Text;
using System.Text.Json.Nodes;
using BCnEncoder.Encoder;
using BCnEncoder.Shared;

namespace RocketSwap.Textures;

[Obfuscation(Exclude = false)]
internal static class BoostPatcher
{
	private const string GfxUpk = "GFX_Hud_SF.upk";

	private static readonly (string Name, int W, int H)[] TextureSlots = new(string, int, int)[4]
	{
		("Background", 256, 256),
		("Fill", 256, 256),
		("FillTintablePortion", 256, 256),
		("Glow", 64, 64)
	};

	private static readonly Dictionary<string, string> JsonKeyMap = new Dictionary<string, string>
	{
		["Background"] = "Background",
		["Fill"] = "Fill",
		["Tint"] = "FillTintablePortion",
		["Glow"] = "Glow"
	};

	private static readonly Dictionary<string, string> SlotExportNames = new Dictionary<string, string>
	{
		["Background"] = "BoostMeter_Background",
		["Fill"] = "BoostMeter_Fill",
		["FillTintablePortion"] = "BoostMeter_FillTintablePortion",
		["Glow"] = "BoostMeter_Glow"
	};

	private unsafe static void GetRgbaPixels(Bitmap bmp, out byte[] r, out byte[] g, out byte[] b, out byte[] a)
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

	private unsafe static byte[] ResizeChannel(byte[] src, int srcW, int srcH, int dstW, int dstH)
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

	private static byte[] PngToDxt5Rgba(byte[] pngBytes, int width, int height)
	{
		using MemoryStream stream = new MemoryStream(pngBytes);
		Bitmap bitmap;
		try
		{
			bitmap = new Bitmap(stream);
		}
		catch
		{
			bitmap = new Bitmap(width, height, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
		}
		using Bitmap bitmap2 = new Bitmap(bitmap.Width, bitmap.Height, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
		using (Graphics graphics = Graphics.FromImage(bitmap2))
		{
			graphics.CompositingMode = CompositingMode.SourceCopy;
			graphics.DrawImage(bitmap, 0, 0, bitmap.Width, bitmap.Height);
		}
		bitmap.Dispose();
		int width2 = bitmap2.Width;
		int height2 = bitmap2.Height;
		GetRgbaPixels(bitmap2, out byte[] r, out byte[] g, out byte[] b, out byte[] a);
		byte[] array;
		byte[] array2;
		byte[] array3;
		byte[] array4;
		if (width2 == width && height2 == height)
		{
			array = r;
			array2 = g;
			array3 = b;
			array4 = a;
		}
		else
		{
			array = ResizeChannel(r, width2, height2, width, height);
			array2 = ResizeChannel(g, width2, height2, width, height);
			array3 = ResizeChannel(b, width2, height2, width, height);
			array4 = ResizeChannel(a, width2, height2, width, height);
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
		bcEncoder.OutputOptions.Format = CompressionFormat.Bc3;
		byte[] array6 = bcEncoder.EncodeToRawBytes(array5, width, height, BCnEncoder.Encoder.PixelFormat.Rgba32, 0, out var _, out var _);
		ForceAlpha8ValueMode(array6, array4, width, height);
		ForceColorOpaqueMode(array6, width, height);
		return array6;
	}

	private static void ForceColorOpaqueMode(byte[] dxt, int width, int height)
	{
		int num = width / 4;
		int num2 = height / 4;
		for (int i = 0; i < num2; i++)
		{
			for (int j = 0; j < num; j++)
			{
				int num3 = (i * num + j) * 16 + 8;
				ushort num4 = (ushort)(dxt[num3] | (dxt[num3 + 1] << 8));
				ushort num5 = (ushort)(dxt[num3 + 2] | (dxt[num3 + 3] << 8));
				if (num4 <= num5 && num4 != num5)
				{
					dxt[num3] = (byte)(num5 & 0xFF);
					dxt[num3 + 1] = (byte)(num5 >> 8);
					dxt[num3 + 2] = (byte)(num4 & 0xFF);
					dxt[num3 + 3] = (byte)(num4 >> 8);
					uint num6 = (uint)(dxt[num3 + 4] | (dxt[num3 + 5] << 8) | (dxt[num3 + 6] << 16) | (dxt[num3 + 7] << 24));
					uint num7 = 0u;
					for (int k = 0; k < 16; k++)
					{
						int num8 = (int)((num6 >> k * 2) & 3);
						num7 |= (uint)(num8 switch
						{
							0 => 1, 
							1 => 0, 
							2 => 3, 
							3 => 2, 
							_ => num8, 
						} << k * 2);
					}
					dxt[num3 + 4] = (byte)(num7 & 0xFF);
					dxt[num3 + 5] = (byte)((num7 >> 8) & 0xFF);
					dxt[num3 + 6] = (byte)((num7 >> 16) & 0xFF);
					dxt[num3 + 7] = (byte)((num7 >> 24) & 0xFF);
				}
			}
		}
	}

	private static void ForceAlpha8ValueMode(byte[] dxt, byte[] alpha, int width, int height)
	{
		int num = width / 4;
		int num2 = height / 4;
		byte[] array = new byte[16];
		for (int i = 0; i < num2; i++)
		{
			for (int j = 0; j < num; j++)
			{
				for (int k = 0; k < 4; k++)
				{
					for (int l = 0; l < 4; l++)
					{
						int num3 = Math.Min(j * 4 + l, width - 1);
						int num4 = Math.Min(i * 4 + k, height - 1);
						array[k * 4 + l] = alpha[num4 * width + num3];
					}
				}
				byte b = array[0];
				byte b2 = array[0];
				for (int m = 1; m < 16; m++)
				{
					if (array[m] > b)
					{
						b = array[m];
					}
					if (array[m] < b2)
					{
						b2 = array[m];
					}
				}
				int num5 = (i * num + j) * 16;
				dxt[num5] = b;
				dxt[num5 + 1] = b2;
				if (b == b2)
				{
					for (int n = 2; n < 8; n++)
					{
						dxt[num5 + n] = 0;
					}
					continue;
				}
				int[] array2 = new int[8]
				{
					b,
					b2,
					(6 * b + b2 + 3) / 7,
					(5 * b + 2 * b2 + 3) / 7,
					(4 * b + 3 * b2 + 3) / 7,
					(3 * b + 4 * b2 + 3) / 7,
					(2 * b + 5 * b2 + 3) / 7,
					(b + 6 * b2 + 3) / 7
				};
				ulong num6 = 0uL;
				for (int num7 = 0; num7 < 16; num7++)
				{
					int num8 = array[num7];
					int num9 = 0;
					int num10 = int.MaxValue;
					for (int num11 = 0; num11 < 8; num11++)
					{
						int num12 = Math.Abs(num8 - array2[num11]);
						if (num12 < num10)
						{
							num10 = num12;
							num9 = num11;
						}
					}
					num6 |= (ulong)((long)num9 << num7 * 3);
				}
				for (int num13 = 0; num13 < 6; num13++)
				{
					dxt[num5 + 2 + num13] = (byte)((num6 >> num13 * 8) & 0xFF);
				}
			}
		}
	}

	private static byte[] PngToDxt5RgbaManual(byte[] pngBytes, int width, int height)
	{
		using MemoryStream stream = new MemoryStream(pngBytes);
		Bitmap bitmap;
		try
		{
			bitmap = new Bitmap(stream);
		}
		catch
		{
			bitmap = new Bitmap(width, height, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
		}
		using Bitmap bitmap2 = new Bitmap(bitmap.Width, bitmap.Height, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
		using (Graphics graphics = Graphics.FromImage(bitmap2))
		{
			graphics.CompositingMode = CompositingMode.SourceCopy;
			graphics.DrawImage(bitmap, 0, 0, bitmap.Width, bitmap.Height);
		}
		bitmap.Dispose();
		int width2 = bitmap2.Width;
		int height2 = bitmap2.Height;
		GetRgbaPixels(bitmap2, out byte[] r, out byte[] g, out byte[] b, out byte[] a);
		byte[] array = ResizeChannel(r, width2, height2, width, height);
		byte[] array2 = ResizeChannel(g, width2, height2, width, height);
		byte[] array3 = ResizeChannel(b, width2, height2, width, height);
		byte[] array4 = ResizeChannel(a, width2, height2, width, height);
		int num = Math.Max(1, width / 4);
		int num2 = Math.Max(1, height / 4);
		byte[] array5 = new byte[num * num2 * 16];
		int num3 = 0;
		byte[] array6 = new byte[16];
		byte[] array7 = new byte[16];
		byte[] array8 = new byte[16];
		byte[] array9 = new byte[16];
		for (int i = 0; i < height; i += 4)
		{
			for (int j = 0; j < width; j += 4)
			{
				for (int k = 0; k < 4; k++)
				{
					for (int l = 0; l < 4; l++)
					{
						int num4 = Math.Min(j + l, width - 1);
						int num5 = Math.Min(i + k, height - 1) * width + num4;
						int num6 = k * 4 + l;
						array6[num6] = array[num5];
						array7[num6] = array2[num5];
						array8[num6] = array3[num5];
						array9[num6] = array4[num5];
					}
				}
				byte b2 = array9[0];
				byte b3 = array9[0];
				for (int m = 1; m < 16; m++)
				{
					if (array9[m] > b2)
					{
						b2 = array9[m];
					}
					if (array9[m] < b3)
					{
						b3 = array9[m];
					}
				}
				ulong num7 = 0uL;
				if (b2 != b3)
				{
					int[] array10 = new int[8]
					{
						b2,
						b3,
						(6 * b2 + b3 + 3) / 7,
						(5 * b2 + 2 * b3 + 3) / 7,
						(4 * b2 + 3 * b3 + 3) / 7,
						(3 * b2 + 4 * b3 + 3) / 7,
						(2 * b2 + 5 * b3 + 3) / 7,
						(b2 + 6 * b3 + 3) / 7
					};
					for (int n = 0; n < 16; n++)
					{
						int num8 = array9[n];
						int num9 = 0;
						int num10 = int.MaxValue;
						for (int num11 = 0; num11 < 8; num11++)
						{
							int num12 = Math.Abs(num8 - array10[num11]);
							if (num12 < num10)
							{
								num10 = num12;
								num9 = num11;
							}
						}
						num7 |= (ulong)((long)num9 << n * 3);
					}
				}
				array5[num3] = b2;
				array5[num3 + 1] = b3;
				for (int num13 = 0; num13 < 6; num13++)
				{
					array5[num3 + 2 + num13] = (byte)((num7 >> num13 * 8) & 0xFF);
				}
				num3 += 8;
				bool[] array11 = new bool[16];
				int[] array12 = new int[3] { 255, 1, 0 };
				foreach (int num15 in array12)
				{
					bool flag = false;
					for (int num16 = 0; num16 < 16; num16++)
					{
						array11[num16] = num15 == 0 || array9[num16] >= num15;
						if (array11[num16])
						{
							flag = true;
						}
					}
					if (flag)
					{
						break;
					}
				}
				int num17 = -1;
				int num18 = -1;
				for (int num19 = 0; num19 < 16; num19++)
				{
					if (array11[num19])
					{
						int num20 = (array6[num19] >> 3 << 11) | (array7[num19] >> 2 << 5) | (array8[num19] >> 3);
						if (num17 < 0 || num20 > num17)
						{
							num17 = num20;
						}
						if (num18 < 0 || num20 < num18)
						{
							num18 = num20;
						}
					}
				}
				if (num17 < 0)
				{
					num17 = 0;
					num18 = 0;
				}
				if (num17 < num18)
				{
					int num21 = num17;
					num17 = num18;
					num18 = num21;
				}
				ushort num22 = (ushort)num17;
				ushort num23 = (ushort)num18;
				uint num24;
				if (num22 == num23)
				{
					num22 = (ushort)Math.Min(num22 + 1, 65535);
					num24 = 1431655765u;
				}
				else
				{
					int num25 = num22 >> 11 << 3;
					int num26 = ((num22 >> 5) & 0x3F) << 2;
					int num27 = (num22 & 0x1F) << 3;
					int num28 = num23 >> 11 << 3;
					int num29 = ((num23 >> 5) & 0x3F) << 2;
					int num30 = (num23 & 0x1F) << 3;
					int[] array13 = new int[4]
					{
						num25,
						num28,
						(2 * num25 + num28) / 3,
						(num25 + 2 * num28) / 3
					};
					int[] array14 = new int[4]
					{
						num26,
						num29,
						(2 * num26 + num29) / 3,
						(num26 + 2 * num29) / 3
					};
					int[] array15 = new int[4]
					{
						num27,
						num30,
						(2 * num27 + num30) / 3,
						(num27 + 2 * num30) / 3
					};
					num24 = 0u;
					for (int num31 = 0; num31 < 16; num31++)
					{
						int num32 = array6[num31];
						int num33 = array7[num31];
						int num34 = array8[num31];
						int num35 = 0;
						int num36 = int.MaxValue;
						for (int num37 = 0; num37 < 4; num37++)
						{
							int num38 = num32 - array13[num37];
							int num39 = num33 - array14[num37];
							int num40 = num34 - array15[num37];
							int num41 = num38 * num38 + num39 * num39 + num40 * num40;
							if (num41 < num36)
							{
								num36 = num41;
								num35 = num37;
							}
						}
						num24 |= (uint)(num35 << num31 * 2);
					}
				}
				BitConverter.GetBytes(num22).CopyTo(array5, num3);
				BitConverter.GetBytes(num23).CopyTo(array5, num3 + 2);
				BitConverter.GetBytes(num24).CopyTo(array5, num3 + 4);
				num3 += 8;
			}
		}
		return array5;
	}

	public static List<(string Name, string File)> ListVariants(byte[] zipBytes)
	{
		List<(string, string)> list = new List<(string, string)>();
		try
		{
			using MemoryStream stream = new MemoryStream(zipBytes);
			using ZipArchive zipArchive = new ZipArchive(stream, ZipArchiveMode.Read);
			foreach (ZipArchiveEntry item in zipArchive.Entries.Where((ZipArchiveEntry e) => e.FullName.EndsWith(".json", StringComparison.OrdinalIgnoreCase)).ToList())
			{
				JsonObject jsonObject;
				try
				{
					using Stream stream2 = item.Open();
					using StreamReader streamReader = new StreamReader(stream2, Encoding.UTF8);
					jsonObject = JsonNode.Parse(streamReader.ReadToEnd()) as JsonObject;
				}
				catch
				{
					continue;
				}
				if (jsonObject == null)
				{
					continue;
				}
				foreach (KeyValuePair<string, JsonNode> item2 in jsonObject)
				{
					if (item2.Value is JsonObject jsonObject2 && jsonObject2.ContainsKey("Background") && jsonObject2.ContainsKey("Fill"))
					{
						list.Add((item2.Key, item2.Key));
					}
				}
			}
		}
		catch
		{
		}
		return list;
	}

	public static Dictionary<string, byte[]>? LoadPackByName(byte[] zipBytes, string packName)
	{
		try
		{
			using MemoryStream stream = new MemoryStream(zipBytes);
			using ZipArchive zipArchive = new ZipArchive(stream, ZipArchiveMode.Read);
			List<string> names = zipArchive.Entries.Select((ZipArchiveEntry e) => e.FullName).ToList();
			foreach (ZipArchiveEntry item in zipArchive.Entries.Where((ZipArchiveEntry e) => e.FullName.EndsWith(".json", StringComparison.OrdinalIgnoreCase)).ToList())
			{
				JsonObject jsonObject;
				try
				{
					using Stream stream2 = item.Open();
					using StreamReader streamReader = new StreamReader(stream2, Encoding.UTF8);
					jsonObject = JsonNode.Parse(streamReader.ReadToEnd()) as JsonObject;
				}
				catch
				{
					continue;
				}
				if (jsonObject == null)
				{
					continue;
				}
				string dir = (item.FullName.Contains('/') ? item.FullName.Substring(0, item.FullName.LastIndexOf('/') + 1) : "");
				foreach (KeyValuePair<string, JsonNode> item2 in jsonObject)
				{
					if (!string.Equals(item2.Key, packName, StringComparison.OrdinalIgnoreCase) || !(item2.Value is JsonObject jsonObject2) || !jsonObject2.ContainsKey("Background") || !jsonObject2.ContainsKey("Fill"))
					{
						continue;
					}
					Dictionary<string, byte[]> dictionary = new Dictionary<string, byte[]>();
					foreach (var (propertyName, key) in JsonKeyMap)
					{
						string text3 = jsonObject2[propertyName]?.GetValue<string>();
						if (string.IsNullOrEmpty(text3))
						{
							continue;
						}
						ZipArchiveEntry zipArchiveEntry = FindInZip(zipArchive, names, dir, text3);
						if (zipArchiveEntry == null)
						{
							continue;
						}
						using Stream stream3 = zipArchiveEntry.Open();
						using MemoryStream memoryStream = new MemoryStream();
						stream3.CopyTo(memoryStream);
						dictionary[key] = memoryStream.ToArray();
					}
					if (dictionary.ContainsKey("Background") && dictionary.ContainsKey("Fill"))
					{
						return dictionary;
					}
				}
			}
		}
		catch
		{
		}
		return null;
	}

	public static Dictionary<string, byte[]>? LoadPackFromZip(byte[] zipBytes)
	{
		try
		{
			using MemoryStream stream = new MemoryStream(zipBytes);
			using ZipArchive zipArchive = new ZipArchive(stream, ZipArchiveMode.Read);
			List<string> names = zipArchive.Entries.Select((ZipArchiveEntry e) => e.FullName).ToList();
			List<ZipArchiveEntry> list = zipArchive.Entries.Where((ZipArchiveEntry e) => e.FullName.EndsWith(".json", StringComparison.OrdinalIgnoreCase)).ToList();
			if (list.Count == 0)
			{
				return null;
			}
			foreach (ZipArchiveEntry item in list)
			{
				JsonObject jsonObject;
				try
				{
					using Stream stream2 = item.Open();
					using StreamReader streamReader = new StreamReader(stream2, Encoding.UTF8);
					jsonObject = JsonNode.Parse(streamReader.ReadToEnd()) as JsonObject;
				}
				catch
				{
					continue;
				}
				if (jsonObject == null)
				{
					continue;
				}
				string dir = (item.FullName.Contains('/') ? item.FullName.Substring(0, item.FullName.LastIndexOf('/') + 1) : "");
				foreach (KeyValuePair<string, JsonNode> item2 in jsonObject)
				{
					if (!(item2.Value is JsonObject jsonObject2) || !jsonObject2.ContainsKey("Background") || !jsonObject2.ContainsKey("Fill"))
					{
						continue;
					}
					Dictionary<string, byte[]> dictionary = new Dictionary<string, byte[]>();
					foreach (var (propertyName, key) in JsonKeyMap)
					{
						string text3 = jsonObject2[propertyName]?.GetValue<string>();
						if (string.IsNullOrEmpty(text3))
						{
							continue;
						}
						ZipArchiveEntry zipArchiveEntry = FindInZip(zipArchive, names, dir, text3);
						if (zipArchiveEntry == null)
						{
							continue;
						}
						using Stream stream3 = zipArchiveEntry.Open();
						using MemoryStream memoryStream = new MemoryStream();
						stream3.CopyTo(memoryStream);
						dictionary[key] = memoryStream.ToArray();
					}
					if (dictionary.ContainsKey("Background") && dictionary.ContainsKey("Fill"))
					{
						return dictionary;
					}
				}
			}
		}
		catch
		{
		}
		return null;
	}

	public static List<(string Name, Dictionary<string, byte[]> PngData)> LoadAllPacksFromZip(byte[] zipBytes)
	{
		List<(string, Dictionary<string, byte[]>)> list = new List<(string, Dictionary<string, byte[]>)>();
		try
		{
			using MemoryStream stream = new MemoryStream(zipBytes);
			using ZipArchive zipArchive = new ZipArchive(stream, ZipArchiveMode.Read);
			List<string> names = zipArchive.Entries.Select((ZipArchiveEntry e) => e.FullName).ToList();
			foreach (ZipArchiveEntry item in zipArchive.Entries.Where((ZipArchiveEntry e) => e.FullName.EndsWith(".json", StringComparison.OrdinalIgnoreCase)).ToList())
			{
				JsonObject jsonObject;
				try
				{
					using Stream stream2 = item.Open();
					using StreamReader streamReader = new StreamReader(stream2, Encoding.UTF8);
					jsonObject = JsonNode.Parse(streamReader.ReadToEnd()) as JsonObject;
				}
				catch
				{
					continue;
				}
				if (jsonObject == null)
				{
					continue;
				}
				string dir = (item.FullName.Contains('/') ? item.FullName.Substring(0, item.FullName.LastIndexOf('/') + 1) : "");
				foreach (KeyValuePair<string, JsonNode> item2 in jsonObject)
				{
					if (!(item2.Value is JsonObject jsonObject2) || !jsonObject2.ContainsKey("Background") || !jsonObject2.ContainsKey("Fill"))
					{
						continue;
					}
					Dictionary<string, byte[]> dictionary = new Dictionary<string, byte[]>();
					foreach (var (propertyName, key) in JsonKeyMap)
					{
						string text3 = jsonObject2[propertyName]?.GetValue<string>();
						if (string.IsNullOrEmpty(text3))
						{
							continue;
						}
						ZipArchiveEntry zipArchiveEntry = FindInZip(zipArchive, names, dir, text3);
						if (zipArchiveEntry == null)
						{
							continue;
						}
						using Stream stream3 = zipArchiveEntry.Open();
						using MemoryStream memoryStream = new MemoryStream();
						stream3.CopyTo(memoryStream);
						dictionary[key] = memoryStream.ToArray();
					}
					if (dictionary.ContainsKey("Background") && dictionary.ContainsKey("Fill"))
					{
						list.Add((item2.Key, dictionary));
					}
				}
			}
		}
		catch
		{
		}
		return list;
	}

	public static byte[]? LoadPreviewPngFromZip(byte[] zipBytes)
	{
		Dictionary<string, byte[]> dictionary = LoadPackFromZip(zipBytes);
		if (dictionary != null)
		{
			return ComposePreviewPng(dictionary);
		}
		return null;
	}

	public static byte[]? ComposePreviewPng(Dictionary<string, byte[]> pngData, int size = 256)
	{
		List<Bitmap> list = new List<Bitmap>();
		try
		{
			string[] array = new string[4] { "Background", "Fill", "FillTintablePortion", "Glow" };
			foreach (string key in array)
			{
				if (!pngData.TryGetValue(key, out byte[] value))
				{
					continue;
				}
				using MemoryStream stream = new MemoryStream(value);
				Bitmap bitmap = new Bitmap(stream);
				Bitmap bitmap2 = new Bitmap(bitmap.Width, bitmap.Height, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
				using (Graphics graphics = Graphics.FromImage(bitmap2))
				{
					graphics.CompositingMode = CompositingMode.SourceCopy;
					graphics.InterpolationMode = InterpolationMode.NearestNeighbor;
					graphics.PixelOffsetMode = PixelOffsetMode.None;
					graphics.DrawImage(bitmap, 0, 0, bitmap.Width, bitmap.Height);
				}
				bitmap.Dispose();
				list.Add(bitmap2);
			}
			if (list.Count == 0)
			{
				return null;
			}
			int width = list.Max((Bitmap b) => b.Width);
			int height = list.Max((Bitmap b) => b.Height);
			using Bitmap image = new Bitmap(width, height, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
			using (Graphics graphics2 = Graphics.FromImage(image))
			{
				graphics2.Clear(Color.Transparent);
				graphics2.CompositingMode = CompositingMode.SourceOver;
				graphics2.CompositingQuality = CompositingQuality.HighQuality;
				graphics2.InterpolationMode = InterpolationMode.HighQualityBicubic;
				graphics2.SmoothingMode = SmoothingMode.AntiAlias;
				graphics2.PixelOffsetMode = PixelOffsetMode.HighQuality;
				foreach (Bitmap item in list)
				{
					graphics2.DrawImage(item, 0, 0, width, height);
				}
			}
			using Bitmap bitmap3 = new Bitmap(size, size, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
			using (Graphics graphics3 = Graphics.FromImage(bitmap3))
			{
				graphics3.Clear(Color.Transparent);
				graphics3.CompositingMode = CompositingMode.SourceOver;
				graphics3.CompositingQuality = CompositingQuality.HighQuality;
				graphics3.InterpolationMode = InterpolationMode.HighQualityBicubic;
				graphics3.SmoothingMode = SmoothingMode.AntiAlias;
				graphics3.PixelOffsetMode = PixelOffsetMode.HighQuality;
				graphics3.DrawImage(image, 0, 0, size, size);
			}
			using MemoryStream memoryStream = new MemoryStream();
			bitmap3.Save(memoryStream, ImageFormat.Png);
			return memoryStream.ToArray();
		}
		finally
		{
			foreach (Bitmap item2 in list)
			{
				item2.Dispose();
			}
		}
	}

	public static Dictionary<string, object> ApplyBoost(Dictionary<string, byte[]> pngData, string gameDir, string backupDir, Action<int, string>? progressCb = null)
	{
		try
		{
			Directory.CreateDirectory(backupDir);
			string text = Path.Combine(gameDir, "GFX_Hud_SF.upk");
			if (!File.Exists(text))
			{
				return Err("GFX_Hud_SF.upk not found in " + gameDir);
			}
			Prog(5, "Backing up GFX_Hud_SF.upk…");
			string text2 = Path.Combine(backupDir, "GFX_Hud_SF.upk");
			if (!File.Exists(text2))
			{
				File.Copy(text, text2, overwrite: false);
			}
			Dictionary<string, (byte[], int, int)> dictionary = new Dictionary<string, (byte[], int, int)>();
			int[] array = new int[4] { 25, 45, 65, 75 };
			for (int i = 0; i < TextureSlots.Length; i++)
			{
				var (text3, num, num2) = TextureSlots[i];
				if (pngData.TryGetValue(text3, out byte[] value))
				{
					Prog(array[i], "Encoding " + text3 + "…");
					byte[] item = PngToDxt5Rgba(value, num, num2);
					dictionary[SlotExportNames[text3]] = (item, num, num2);
				}
			}
			Prog(80, "Locating textures and recompressing chunk(s)…");
			Dictionary<string, object> dictionary2 = ColorScannerService.ApplyRawTextures(text2, text, dictionary);
			if (dictionary2.TryGetValue("ok", out var value2) && value2 is bool && (bool)value2)
			{
				Prog(95, "Writing GFX_Hud_SF.upk…");
				GamePaths.SaveEchoBytes(File.ReadAllBytes(text), text2);
				Prog(100, "Boost meter applied!");
				return new Dictionary<string, object> { ["ok"] = true };
			}
			object value3;
			return Err((!dictionary2.TryGetValue("error", out value3)) ? "Unknown error" : (value3?.ToString() ?? "Unknown error"));
		}
		catch (Exception ex)
		{
			return Err(ex.Message);
		}
		finally
		{
			try
			{
				GC.Collect(GC.MaxGeneration, GCCollectionMode.Optimized, blocking: false);
			}
			catch
			{
			}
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

	public static Dictionary<string, object> RestoreBoost(string gameDir, string backupDir, Action<int, string>? progressCb = null)
	{
		try
		{
			string text = Path.Combine(backupDir, "GFX_Hud_SF.upk");
			if (!File.Exists(text))
			{
				return Err("No backup found. Nothing to restore.");
			}
			Prog(30, "Restoring GFX_Hud_SF.upk…");
			string destFileName = Path.Combine(gameDir, "GFX_Hud_SF.upk");
			File.Copy(text, destFileName, overwrite: true);
			Prog(80, "Removing backup…");
			try
			{
				File.Delete(text);
			}
			catch
			{
			}
			try
			{
				File.Delete(text + ".patched");
			}
			catch
			{
			}
			Prog(100, "Done!");
			return new Dictionary<string, object> { ["ok"] = true };
		}
		catch (Exception ex)
		{
			return Err(ex.Message);
		}
		finally
		{
			try
			{
				GC.Collect(GC.MaxGeneration, GCCollectionMode.Optimized, blocking: false);
			}
			catch
			{
			}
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

	private static Dictionary<string, object> Err(string msg)
	{
		return new Dictionary<string, object>
		{
			["ok"] = false,
			["error"] = msg
		};
	}

	private static ZipArchiveEntry? FindInZip(ZipArchive zip, List<string> names, string dir, string pngName)
	{
		string text = dir + pngName;
		if (names.Contains(text))
		{
			return zip.GetEntry(text);
		}
		if (names.Contains(pngName))
		{
			return zip.GetEntry(pngName);
		}
		string text2;
		if (!pngName.Contains('/'))
		{
			text2 = pngName;
		}
		else
		{
			int num = pngName.LastIndexOf('/') + 1;
			text2 = pngName.Substring(num, pngName.Length - num);
		}
		string basename = text2;
		string text3 = names.FirstOrDefault((string n) => !n.EndsWith('/') && (n == basename || n.EndsWith("/" + basename)));
		if (text3 == null)
		{
			return null;
		}
		return zip.GetEntry(text3);
	}
}
