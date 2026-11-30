using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Reflection;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace RocketSwap.Textures;

[Obfuscation(Exclude = false)]
internal static class BallPatcher
{
	private const uint UpkMagic = 2653586369u;

	private static readonly HashSet<uint> ValidBlkSz = new HashSet<uint> { 32768u, 65536u, 131072u, 262144u, 524288u, 1048576u };

	private static readonly byte[] VanillaThumbSig = new byte[8] { 0, 0, 76, 107, 0, 0, 0, 128 };

	private const int ThumbDxtSize = 2744;

	private const int ThumbTotalSize = 2860;

	private const int TfcChunkSize = 131072;

	private static readonly byte[] VanPreTrail = Convert.FromHexString("25a70200f81611330000000000040000000400000300010000000200ecb800001617c9030000000000020000000200000300010000800000a434000072e2c80300000000000100000001000003000100002000003f0f000033d3c803000000008000000080000000000001000008000000080000");

	private static readonly byte[] PatchedPreTrail = Convert.FromHexString("78b70200bfe6a4bc000000000004000000040000030001000000020002c50000379ea7bc0000000000020000000200000300010000800000063700003963a8bc0000000000010000000100000300010000200000241000003f9aa8bc000000008000000080000000000001000008000000080000");

	private static readonly (int W, int Esod)[] Ph4dSpecs = new(int, int)[5]
	{
		(64, 2048),
		(32, 512),
		(16, 128),
		(8, 32),
		(4, 8)
	};

	private static readonly byte[] Ph4dInlineB = new byte[4] { 0, 0, 1, 0 };

	private const int MbBlock6Pos = 5491748;

	private const int MbBlkSz = 262144;

	private const long MbTfc4VanSize = 3330012825L;

	private const int Mb2048SodOff = 644565;

	private const int Mb2048VanSod = 339187;

	private const int Mb2048OifOff = 644569;

	private const long Mb2048VanOif = 2792441005L;

	private const int Mb1024SodOff = 644593;

	private const int Mb1024VanSod = 112868;

	private const int Mb1024OifOff = 644597;

	private const long Mb1024VanOif = 2792328137L;

	private const int Mb512SodOff = 644621;

	private const int Mb512VanSod = 38630;

	private const int Mb512OifOff = 644625;

	private const long Mb512VanOif = 2792289507L;

	private static readonly (int W, int H, int Ds, int De)[] MbMips = new(int, int, int, int)[5]
	{
		(64, 64, 644709, 646757),
		(32, 32, 646777, 647289),
		(16, 16, 647309, 647437),
		(8, 8, 647457, 647489),
		(4, 4, 647509, 647517)
	};

	private const int MbB7PfOff = 484734;

	private static readonly byte[] MbB7PfBc7Bytes = new byte[4] { 167, 4, 0, 0 };

	private static readonly byte[] MbB7PfDxt5Bytes = new byte[4] { 121, 2, 0, 0 };

	private static readonly int[] MbD2kOifOffs = new int[5] { 484906, 484934, 484962, 484990, 485018 };

	private static readonly long[] MbD2kVanOifs = new long[5] { 2897554837L, 2897104997L, 2896974400L, 2896936831L, 2896925592L };

	private static readonly long[] MbD2kNewOifs = new long[5] { 2899130559L, 2897554837L, 2897104997L, 2896974400L, 2896936831L };

	private static readonly (long Oif, int SlotSize, int W, int H)[] MbD2kTfcWrites = new(long, int, int, int)[4]
	{
		(2897554837L, 1575722, 1024, 1024),
		(2897104997L, 449840, 512, 512),
		(2896974400L, 130597, 256, 256),
		(2896936831L, 37569, 128, 128)
	};

	private static readonly (int W, int H, int Ds, int De)[] MbD2kMips = new(int, int, int, int)[7]
	{
		(64, 64, 485046, 489142),
		(32, 32, 489162, 490186),
		(16, 16, 490206, 490462),
		(8, 8, 490482, 490546),
		(4, 4, 490566, 490582),
		(2, 2, 490602, 490618),
		(1, 1, 490638, 490654)
	};

	private static readonly (long Oif, int SlotSize, int W, int H)[] MbN2kTfcWrites = new(long, int, int, int)[5]
	{
		(2894783573L, 2142019, 2048, 2048),
		(2894120085L, 663488, 1024, 1024),
		(2893924370L, 195715, 512, 512),
		(2893869976L, 54394, 256, 256),
		(2893855016L, 14960, 128, 128)
	};

	private static readonly (int W, int H, int Ds, int De)[] MbN2kMips = new(int, int, int, int)[7]
	{
		(64, 64, 491323, 495419),
		(32, 32, 495439, 496463),
		(16, 16, 496483, 496739),
		(8, 8, 496759, 496823),
		(4, 4, 496843, 496859),
		(2, 2, 496879, 496895),
		(1, 1, 496915, 496931)
	};

	private static readonly (int DecOff, int VanIdx, int WrkIdx)[] MbGeoFixes = new(int, int, int)[3]
	{
		(230250, 1654, 880),
		(230366, 1655, 881),
		(484457, 1652, 846)
	};

	private static readonly (string Tfc, long Offset, int SlotSize, string Fmt, int W)[] VanillaTfcEntries = new(string, long, int, string, int)[10]
	{
		("Textures2.tfc", 856931869L, 686345, "DXT1", 2048),
		("Textures2.tfc", 856758008L, 173861, "DXT1", 1024),
		("Textures2.tfc", 63510294L, 47340, "DXT1", 512),
		("Textures2.tfc", 63496818L, 13476, "DXT1", 256),
		("Textures2.tfc", 63492915L, 3903, "DXT1", 128),
		("Textures4.tfc", 2792441005L, 339187, "DXT1", 2048),
		("Textures4.tfc", 2792328137L, 112868, "DXT1", 1024),
		("Textures4.tfc", 2792289507L, 38630, "DXT1", 512),
		("Textures4.tfc", 2792275360L, 14147, "DXT1", 256),
		("Textures4.tfc", 2792270623L, 4737, "DXT1", 128)
	};

	private static readonly (string Tfc, long Offset, int SlotSize, string Fmt, int W)[] AppendTfcEntries = new(string, long, int, string, int)[4]
	{
		("Textures2.tfc", 3164923583L, 178040, "DXT1", 1024),
		("Textures2.tfc", 3165101623L, 50434, "DXT1", 512),
		("Textures2.tfc", 3165152057L, 14086, "DXT1", 256),
		("Textures2.tfc", 3165166143L, 4132, "DXT1", 128)
	};

	private static readonly long MbTfc4ReservedSize = WorstCaseTfcEntrySize(2048, 2048) + WorstCaseTfcEntrySize(1024, 1024) + WorstCaseTfcEntrySize(512, 512);

	public static readonly IReadOnlyDictionary<string, (long Start, long End)> ReservedTfcAppendWindows = new Dictionary<string, (long, long)>(StringComparer.OrdinalIgnoreCase) { ["Textures4.tfc"] = (3330012825L, 3330012825u + MbTfc4ReservedSize) }.Concat(from g in AppendTfcEntries.GroupBy<(string, long, int, string, int), string>(((string Tfc, long Offset, int SlotSize, string Fmt, int W) e) => e.Tfc, StringComparer.OrdinalIgnoreCase)
		select new KeyValuePair<string, (long, long)>(g.Key, (g.Min(((string Tfc, long Offset, int SlotSize, string Fmt, int W) e) => e.Offset), g.Max(((string Tfc, long Offset, int SlotSize, string Fmt, int W) e) => e.Offset + e.SlotSize)))).ToDictionary<KeyValuePair<string, (long, long)>, string, (long, long)>((KeyValuePair<string, (long Start, long End)> kv) => kv.Key, (KeyValuePair<string, (long Start, long End)> kv) => kv.Value, StringComparer.OrdinalIgnoreCase);

	private static readonly HashSet<string> BallUpks = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
	{
		"beach_night_grs_p.upk", "bg_beachnight_grs.upk", "bg_eurostadium_dusk.upk", "bg_ff_dusk.upk", "bg_fni_stadium.upk", "bg_mall_day_p.upk", "bg_neotokyo_arcade.upk", "bg_neotokyo_hax.upk", "bg_outlaw_oasis.upk", "bg_paname_dusk.upk",
		"bg_park_snowy.upk", "bg_utopiasnow.upk", "bg_stadium.upk", "bg_stadium_10a_p.upk", "bg_uf_day_p.upk", "bg_uf_night_p.upk", "bg_underwater_grs.upk", "bg_woods_day_p.upk", "bg_woods_night_p.upk", "explosion_hug_sf.upk",
		"gameinfo_basketball_sf.upk", "gameinfo_breakout_sf.upk", "gameinfo_football_sf.upk", "gameinfo_fte_sf.upk", "gameinfo_godball_sf.upk", "gameinfo_heatseekerterritory_sf.upk", "gameinfo_hockey_sf.upk", "gameinfo_hops_sf.upk", "gameinfo_items_sf.upk", "gameinfo_magnusfutball_sf.upk",
		"gameinfo_keepup_sf.upk", "gameinfo_knockout_sf.upk", "gameinfo_ltm_aprilfool_sf.upk", "gameinfo_ltm_beachball_sf.upk", "gameinfo_ltm_boomerball_sf.upk", "gameinfo_ltm_demolition_sf.upk", "gameinfo_ltm_dropshotrumble_sf.upk", "gameinfo_ltm_eggstra_sf.upk", "gameinfo_ltm_gforce_sf.upk", "gameinfo_ltm_moonball_sf.upk",
		"gameinfo_ltm_pinball_sf.upk", "gameinfo_ltm_speeddemon_sf.upk", "gameinfo_ltm_spikerush_sf.upk", "gameinfo_ltm_supercube_sf.upk", "gameinfo_possession_sf.upk", "gameinfo_season_sf.upk", "gameinfo_snowdayterritory_sf.upk", "gameinfo_soccar_sf.upk", "gameinfo_spikedrop_sf.upk", "gameinfo_territory_sf.upk",
		"gameinfo_trainingeditor_sf.upk", "gameinfo_tutorial_sf.upk", "labs_octagon_b2b_02_p.upk", "menu_main_p.upk", "neotokyo_arcade_p.upk", "neotokyo_buildings.upk", "neotokyo_buildings_s.upk", "neotokyo_hax_p.upk", "neotokyo_hax_signs_p.upk", "neotokyo_p.upk",
		"neotokyo_standard_p.upk", "neotokyo_toon_p.upk", "nue_cine_master.upk", "paname_dusk_p.upk", "tutorialadvanced.upk", "tutorialbeginner.upk", "utopiastadium_dusk_p.upk", "utopiastadium_lux_p.upk", "utopiastadium_p.upk", "utopiastadium_snow_p.upk"
	};

	private static readonly byte[] PtHdr2 = Convert.FromHexString("0800000008000000000001000800000008000000");

	private static readonly byte[] PtHdr3 = Convert.FromHexString("0400000004000000000001000800000008000000");

	private static readonly byte[] PtHdr4 = Convert.FromHexString("0400000004000000000001000800000008000000");

	private static readonly byte[] AlphaBlock255 = new byte[8] { 255, 0, 0, 0, 0, 0, 0, 0 };

	private static readonly byte[] N2kBc7Block = new byte[16]
	{
		2, 211, 63, 253, 211, 63, 253, 255, 255, 255,
		43, 73, 146, 36, 73, 146
	};

	private static readonly byte[] FlatNormalDxt5Block = new byte[16]
	{
		255, 0, 0, 0, 0, 0, 0, 0, 31, 132,
		0, 0, 0, 0, 0, 0
	};

	private static readonly string[] NonDiffuseTokens = new string[21]
	{
		"_n.", "_n_", "normal", "_s.", "_bump", "bump", "_mask", "mask.", "_m.", "_ao",
		"ambient", "roughness", "_rough", "_metal", "_spec", "specular", "_em", "emissive", "_d.", "detail",
		"_r."
	};

	private static IEnumerable<(int Offset, long NewOif)> _MB_D2K_OIF_OFFS_AND_NEW_OIFS => MbD2kOifOffs.Zip(MbD2kNewOifs, (int off, long oif) => (off: off, oif: oif));

	private static long WorstCaseTfcEntrySize(int w, int h)
	{
		long num = (long)w * (long)h / 2;
		long num2 = (num + 131072 - 1) / 131072;
		return 16 + num2 * 8 + num + num2 * 64;
	}

	internal static ushort RgbToRgb565(int r, int g, int b)
	{
		return (ushort)((r >> 3 << 11) | (g >> 2 << 5) | (b >> 3));
	}

	internal static (int R, int G, int B) Rgb565ToRgb(ushort v)
	{
		return (R: v >> 11 << 3, G: ((v >> 5) & 0x3F) << 2, B: (v & 0x1F) << 3);
	}

	internal static byte[] Dxt1Block(int[] r, int[] g, int[] b)
	{
		int num = 255;
		int num2 = 255;
		int num3 = 255;
		int num4 = 0;
		int num5 = 0;
		int num6 = 0;
		for (int i = 0; i < 16; i++)
		{
			if (r[i] < num)
			{
				num = r[i];
			}
			if (g[i] < num2)
			{
				num2 = g[i];
			}
			if (b[i] < num3)
			{
				num3 = b[i];
			}
			if (r[i] > num4)
			{
				num4 = r[i];
			}
			if (g[i] > num5)
			{
				num5 = g[i];
			}
			if (b[i] > num6)
			{
				num6 = b[i];
			}
		}
		ushort num7 = RgbToRgb565(num4, num5, num6);
		ushort num8 = RgbToRgb565(num, num2, num3);
		if (num7 <= num8)
		{
			if (num7 < ushort.MaxValue)
			{
				num7++;
			}
			else
			{
				num8 = (ushort)(num7 - 1);
			}
		}
		(int R, int G, int B) tuple = Rgb565ToRgb(num7);
		int item = tuple.R;
		int item2 = tuple.G;
		int item3 = tuple.B;
		(int R, int G, int B) tuple2 = Rgb565ToRgb(num8);
		int item4 = tuple2.R;
		int item5 = tuple2.G;
		int item6 = tuple2.B;
		int[][] array = new int[4][]
		{
			new int[3] { item, item2, item3 },
			new int[3] { item4, item5, item6 },
			new int[3]
			{
				(2 * item + item4) / 3,
				(2 * item2 + item5) / 3,
				(2 * item3 + item6) / 3
			},
			new int[3]
			{
				(item + 2 * item4) / 3,
				(item2 + 2 * item5) / 3,
				(item3 + 2 * item6) / 3
			}
		};
		uint num9 = 0u;
		for (int j = 0; j < 16; j++)
		{
			int num10 = 0;
			int num11 = int.MaxValue;
			for (int k = 0; k < 4; k++)
			{
				int num12 = r[j] - array[k][0];
				int num13 = g[j] - array[k][1];
				int num14 = b[j] - array[k][2];
				int num15 = num12 * num12 + num13 * num13 + num14 * num14;
				if (num15 < num11)
				{
					num11 = num15;
					num10 = k;
				}
			}
			num9 |= (uint)(num10 << j * 2);
		}
		byte[] array2 = new byte[8];
		BitConverter.GetBytes(num7).CopyTo(array2, 0);
		BitConverter.GetBytes(num8).CopyTo(array2, 2);
		BitConverter.GetBytes(num9).CopyTo(array2, 4);
		return array2;
	}

	internal static Bitmap LoadPngCompositeResize(byte[] pngBytes, int w, int h)
	{
		using MemoryStream stream = new MemoryStream(pngBytes);
		using Bitmap bitmap = new Bitmap(stream);
		using Bitmap bitmap2 = new Bitmap(bitmap.Width, bitmap.Height, PixelFormat.Format32bppArgb);
		using (Graphics graphics = Graphics.FromImage(bitmap2))
		{
			graphics.Clear(Color.White);
			graphics.DrawImage(bitmap, 0, 0, bitmap.Width, bitmap.Height);
		}
		Bitmap bitmap3 = new Bitmap(w, h, PixelFormat.Format32bppArgb);
		using Graphics graphics2 = Graphics.FromImage(bitmap3);
		graphics2.InterpolationMode = InterpolationMode.HighQualityBicubic;
		graphics2.PixelOffsetMode = PixelOffsetMode.HighQuality;
		graphics2.SmoothingMode = SmoothingMode.HighQuality;
		graphics2.DrawImage(bitmap2, new Rectangle(0, 0, w, h), 0, 0, bitmap2.Width, bitmap2.Height, GraphicsUnit.Pixel);
		return bitmap3;
	}

	internal static Bitmap ResizeBitmap(Bitmap src, int w, int h)
	{
		Bitmap bitmap = new Bitmap(w, h, PixelFormat.Format32bppArgb);
		using Graphics graphics = Graphics.FromImage(bitmap);
		graphics.InterpolationMode = InterpolationMode.HighQualityBicubic;
		graphics.PixelOffsetMode = PixelOffsetMode.HighQuality;
		graphics.DrawImage(src, new Rectangle(0, 0, w, h), 0, 0, src.Width, src.Height, GraphicsUnit.Pixel);
		return bitmap;
	}

	internal unsafe static void GetRgbPixels(Bitmap bmp, int[] r, int[] g, int[] b)
	{
		int width = bmp.Width;
		int height = bmp.Height;
		BitmapData bitmapData = bmp.LockBits(new Rectangle(0, 0, width, height), ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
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
				}
			}
		}
		finally
		{
			bmp.UnlockBits(bitmapData);
		}
	}

	internal static byte[] PngToDxt1FromBitmap(Bitmap img, int width, int height)
	{
		int num = width * height;
		int[] array = new int[num];
		int[] array2 = new int[num];
		int[] array3 = new int[num];
		GetRgbPixels(img, array, array2, array3);
		byte[] array4 = new byte[Math.Max(1, width / 4) * Math.Max(1, height / 4) * 8];
		int num2 = 0;
		int[] array5 = new int[16];
		int[] array6 = new int[16];
		int[] array7 = new int[16];
		for (int i = 0; i < height; i += 4)
		{
			for (int j = 0; j < width; j += 4)
			{
				for (int k = 0; k < 4; k++)
				{
					for (int l = 0; l < 4; l++)
					{
						int num3 = Math.Min(j + l, width - 1);
						int num4 = Math.Min(i + k, height - 1) * width + num3;
						int num5 = k * 4 + l;
						array5[num5] = array[num4];
						array6[num5] = array2[num4];
						array7[num5] = array3[num4];
					}
				}
				Dxt1Block(array5, array6, array7).CopyTo(array4, num2);
				num2 += 8;
			}
		}
		return array4;
	}

	private unsafe static byte[] PngToDxt1(byte[] pngBytes, int width, int height, Bitmap? srcImg = null, (int R, int G, int B)? fillDarkRgb = null)
	{
		Bitmap bitmap = ((srcImg == null) ? LoadPngCompositeResize(pngBytes, width, height) : ResizeBitmap(srcImg, width, height));
		try
		{
			if (fillDarkRgb.HasValue)
			{
				(int R, int G, int B) value = fillDarkRgb.Value;
				int item = value.R;
				int item2 = value.G;
				int item3 = value.B;
				BitmapData bitmapData = bitmap.LockBits(new Rectangle(0, 0, width, height), ImageLockMode.ReadWrite, PixelFormat.Format32bppArgb);
				try
				{
					byte* scan = (byte*)bitmapData.Scan0;
					for (int i = 0; i < height; i++)
					{
						byte* ptr = scan + i * bitmapData.Stride;
						for (int j = 0; j < width; j++)
						{
							byte val = ptr[j * 4];
							byte val2 = ptr[j * 4 + 1];
							if (Math.Max(ptr[j * 4 + 2], Math.Max(val2, val)) < 15)
							{
								ptr[j * 4] = (byte)item3;
								ptr[j * 4 + 1] = (byte)item2;
								ptr[j * 4 + 2] = (byte)item;
							}
						}
					}
				}
				finally
				{
					bitmap.UnlockBits(bitmapData);
				}
			}
			return PngToDxt1FromBitmap(bitmap, width, height);
		}
		finally
		{
			bitmap.Dispose();
		}
	}

	private unsafe static Bitmap DecodeDxt1(byte[] dxtBytes, int width, int height)
	{
		Bitmap bitmap = new Bitmap(width, height, PixelFormat.Format32bppArgb);
		BitmapData bitmapData = bitmap.LockBits(new Rectangle(0, 0, width, height), ImageLockMode.WriteOnly, PixelFormat.Format32bppArgb);
		try
		{
			byte* scan = (byte*)bitmapData.Scan0;
			int num = 0;
			for (int i = 0; i < height; i += 4)
			{
				for (int j = 0; j < width; j += 4)
				{
					int num2 = num * 8;
					num++;
					ushort num3 = BitConverter.ToUInt16(dxtBytes, num2);
					ushort num4 = BitConverter.ToUInt16(dxtBytes, num2 + 2);
					(int R, int G, int B) tuple = Rgb565ToRgb(num3);
					int item = tuple.R;
					int item2 = tuple.G;
					int item3 = tuple.B;
					(int R, int G, int B) tuple2 = Rgb565ToRgb(num4);
					int item4 = tuple2.R;
					int item5 = tuple2.G;
					int item6 = tuple2.B;
					uint num5 = BitConverter.ToUInt32(dxtBytes, num2 + 4);
					int[][] array = ((num3 <= num4) ? new int[4][]
					{
						new int[3] { item, item2, item3 },
						new int[3] { item4, item5, item6 },
						new int[3]
						{
							(item + item4) / 2,
							(item2 + item5) / 2,
							(item3 + item6) / 2
						},
						new int[3]
					} : new int[4][]
					{
						new int[3] { item, item2, item3 },
						new int[3] { item4, item5, item6 },
						new int[3]
						{
							(2 * item + item4) / 3,
							(2 * item2 + item5) / 3,
							(2 * item3 + item6) / 3
						},
						new int[3]
						{
							(item + 2 * item4) / 3,
							(item2 + 2 * item5) / 3,
							(item3 + 2 * item6) / 3
						}
					});
					for (int k = 0; k < 4; k++)
					{
						for (int l = 0; l < 4; l++)
						{
							int num6 = j + l;
							int num7 = i + k;
							if (num6 < width && num7 < height)
							{
								int num8 = (int)((num5 >> (k * 4 + l) * 2) & 3);
								byte* num9 = scan + num7 * bitmapData.Stride + num6 * 4;
								*num9 = (byte)array[num8][2];
								num9[1] = (byte)array[num8][1];
								num9[2] = (byte)array[num8][0];
								num9[3] = byte.MaxValue;
							}
						}
					}
				}
			}
		}
		finally
		{
			bitmap.UnlockBits(bitmapData);
		}
		return bitmap;
	}

	private static byte[] GeneratePostTrail(byte[] pngBytes, Bitmap? cascadeSrc, (int R, int G, int B)? fillDarkRgb)
	{
		byte[] array = PngToDxt1(pngBytes, 8, 8, cascadeSrc, fillDarkRgb);
		using Bitmap srcImg = DecodeDxt1(array, 8, 8);
		byte[] array2 = PngToDxt1(pngBytes, 4, 4, srcImg, fillDarkRgb);
		List<byte> list = new List<byte>(116);
		list.AddRange(BitConverter.GetBytes(32u));
		list.AddRange(array);
		list.AddRange(PtHdr2);
		list.AddRange(array2);
		list.AddRange(PtHdr3);
		list.AddRange(array2);
		list.AddRange(PtHdr4);
		list.AddRange(array2[..4]);
		return list.ToArray();
	}

	private static byte[] PngToDxt5(byte[] pngBytes, int width, int height)
	{
		using Bitmap bmp = LoadPngCompositeResize(pngBytes, width, height);
		int num = width * height;
		int[] array = new int[num];
		int[] array2 = new int[num];
		int[] array3 = new int[num];
		GetRgbPixels(bmp, array, array2, array3);
		byte[] array4 = new byte[Math.Max(1, width / 4) * Math.Max(1, height / 4) * 16];
		int num2 = 0;
		int[] array5 = new int[16];
		int[] array6 = new int[16];
		int[] array7 = new int[16];
		for (int i = 0; i < height; i += 4)
		{
			for (int j = 0; j < width; j += 4)
			{
				for (int k = 0; k < 4; k++)
				{
					for (int l = 0; l < 4; l++)
					{
						int num3 = Math.Min(j + l, width - 1);
						int num4 = Math.Min(i + k, height - 1) * width + num3;
						int num5 = k * 4 + l;
						array5[num5] = array[num4];
						array6[num5] = array2[num4];
						array7[num5] = array3[num4];
					}
				}
				AlphaBlock255.CopyTo(array4, num2);
				num2 += 8;
				Dxt1Block(array5, array6, array7).CopyTo(array4, num2);
				num2 += 8;
			}
		}
		return array4;
	}

	private static byte[] FlatNormalBc7(int w, int h)
	{
		int num = Math.Max(1, w / 4) * Math.Max(1, h / 4);
		byte[] array = new byte[num * 16];
		for (int i = 0; i < num; i++)
		{
			N2kBc7Block.CopyTo(array, i * 16);
		}
		return array;
	}

	private static byte[] FlatNormalDxt5(int w, int h)
	{
		int num = Math.Max(1, w / 4) * Math.Max(1, h / 4);
		byte[] array = new byte[num * 16];
		for (int i = 0; i < num; i++)
		{
			FlatNormalDxt5Block.CopyTo(array, i * 16);
		}
		return array;
	}

	private static (int ChunkPos, int ChunkEnd, int LocalIdx, byte[] Dec, int BlkSz)? FindSig(byte[] fileBytes, byte[] search)
	{
		if (fileBytes.Length < 12)
		{
			return null;
		}
		uint num = BitConverter.ToUInt32(fileBytes, 8);
		int num2 = (int)((num > 16) ? num : 4);
		while (num2 + 16 <= fileBytes.Length)
		{
			if (BitConverter.ToUInt32(fileBytes, num2) != 2653586369u)
			{
				num2++;
				continue;
			}
			uint num3 = BitConverter.ToUInt32(fileBytes, num2 + 4);
			uint num4 = BitConverter.ToUInt32(fileBytes, num2 + 12);
			if (!ValidBlkSz.Contains(num3) || num4 <= 1 || num4 >= 50000000)
			{
				num2++;
				continue;
			}
			int num5 = (int)((num4 + num3 - 1) / num3);
			int num6 = num2 + 16 + num5 * 8;
			if (num6 > fileBytes.Length)
			{
				num2++;
				continue;
			}
			uint[] array = new uint[num5];
			for (int i = 0; i < num5; i++)
			{
				array[i] = BitConverter.ToUInt32(fileBytes, num2 + 16 + i * 8);
			}
			long num7 = array.Aggregate(0L, (long s, uint c) => s + c);
			if (num6 + num7 > fileBytes.Length)
			{
				num2++;
				continue;
			}
			try
			{
				List<byte> list = new List<byte>((int)num4);
				int num8 = num6;
				for (int num9 = 0; num9 < num5; num9++)
				{
					list.AddRange(ZlibDecompress(fileBytes, num8, (int)array[num9]));
					num8 += (int)array[num9];
				}
				byte[] array2 = list.ToArray();
				int num10 = IndexOf(array2, search, 0);
				if (num10 >= 0)
				{
					return (num2, (int)(num6 + num7), num10, array2, (int)num3);
				}
				num2 = (int)(num6 + num7);
			}
			catch
			{
				num2++;
			}
		}
		return null;
	}

	private static (byte[] Dec, int BlkSz, int ChunkEnd)? DecompChunkAt(byte[] fileBytes, int chunkPos)
	{
		if (chunkPos + 16 > fileBytes.Length)
		{
			return null;
		}
		uint num = BitConverter.ToUInt32(fileBytes, chunkPos + 4);
		uint num2 = BitConverter.ToUInt32(fileBytes, chunkPos + 12);
		if (!ValidBlkSz.Contains(num) || num2 <= 1 || num2 >= 50000000)
		{
			return null;
		}
		int num3 = (int)((num2 + num - 1) / num);
		int num4 = chunkPos + 16 + num3 * 8;
		if (num4 > fileBytes.Length)
		{
			return null;
		}
		uint[] array = new uint[num3];
		for (int i = 0; i < num3; i++)
		{
			array[i] = BitConverter.ToUInt32(fileBytes, chunkPos + 16 + i * 8);
		}
		try
		{
			List<byte> list = new List<byte>((int)num2);
			int num5 = num4;
			for (int j = 0; j < num3; j++)
			{
				list.AddRange(ZlibDecompress(fileBytes, num5, (int)array[j]));
				num5 += (int)array[j];
			}
			return (list.ToArray(), (int)num, num5);
		}
		catch
		{
			return null;
		}
	}

	private static byte[] RecompChunk(byte[] decBytes, int blkSz)
	{
		int num = (decBytes.Length + blkSz - 1) / blkSz;
		byte[][] array = new byte[num][];
		byte[][] array2 = new byte[num][];
		for (int i = 0; i < num; i++)
		{
			int num2 = i * blkSz;
			int num3 = Math.Min(blkSz, decBytes.Length - num2);
			array[i] = decBytes[num2..(num2 + num3)];
			array2[i] = ZlibCompress(array[i]);
		}
		int val = array2.Sum((byte[] c) => c.Length);
		byte[] array3 = new byte[16 + num * 8];
		WriteU32(array3, 0, 2653586369u);
		WriteU32(array3, 4, (uint)blkSz);
		WriteU32(array3, 8, (uint)val);
		WriteU32(array3, 12, (uint)decBytes.Length);
		for (int num4 = 0; num4 < num; num4++)
		{
			WriteU32(array3, 16 + num4 * 8, (uint)array2[num4].Length);
			WriteU32(array3, 16 + num4 * 8 + 4, (uint)array[num4].Length);
		}
		return Concat(array3, Concat(array2));
	}

	private static byte[] CompressSub(byte[] data, int target)
	{
		byte[] array = ZlibCompress(data);
		if (array.Length <= target)
		{
			return array;
		}
		int[] array2 = new int[3] { 6, 3, 1 };
		foreach (int level in array2)
		{
			byte[] array3 = ZlibCompress(data, level);
			if (array3.Length < array.Length)
			{
				array = array3;
			}
			if (array.Length <= target)
			{
				return array;
			}
		}
		return array;
	}

	private static (byte[]? NewChunk, int OrigSize, bool Ok) RecompChunkInplace(byte[] vanBytes, int chunkPos, byte[] decNew, int blkSz, (int ModS, int ModE) modifiedRange)
	{
		int num = BitConverter.ToInt32(vanBytes, chunkPos + 12);
		int num2 = (num + blkSz - 1) / blkSz;
		int num3 = chunkPos + 16 + num2 * 8;
		uint[] array = new uint[num2];
		for (int i = 0; i < num2; i++)
		{
			array[i] = BitConverter.ToUInt32(vanBytes, chunkPos + 16 + i * 8);
		}
		int[] array2 = Array.ConvertAll(array, (uint c) => (int)c);
		int num4 = array2.Sum();
		int num5 = num3 - chunkPos + num4;
		(int ModS, int ModE) tuple = modifiedRange;
		int item = tuple.ModS;
		int item2 = tuple.ModE;
		int[] array3 = (int[])array2.Clone();
		byte[][] array4 = new byte[num2][];
		int num6 = num3;
		for (int num7 = 0; num7 < num2; num7++)
		{
			int num8 = num7 * blkSz;
			int num9 = Math.Min(num8 + blkSz, num);
			if (num9 > item && num8 < item2)
			{
				byte[] array5 = CompressSub(decNew[num8..num9], array2[num7]);
				array3[num7] = array5.Length;
				array4[num7] = array5;
			}
			else
			{
				array4[num7] = vanBytes[num6..(num6 + array2[num7])];
			}
			num6 += array2[num7];
		}
		byte[] array6 = new byte[16 + num2 * 8];
		WriteU32(array6, 0, 2653586369u);
		WriteU32(array6, 4, (uint)blkSz);
		WriteU32(array6, 8, (uint)array3.Sum());
		WriteU32(array6, 12, (uint)num);
		for (int num10 = 0; num10 < num2; num10++)
		{
			WriteU32(array6, 16 + num10 * 8, (uint)array3[num10]);
			WriteU32(array6, 16 + num10 * 8 + 4, (uint)Math.Min(blkSz, num - num10 * blkSz));
		}
		byte[] array7 = Concat(array6, Concat(array4));
		if (array7.Length > num5)
		{
			return (NewChunk: null, OrigSize: num5, Ok: false);
		}
		byte[] subArray = vanBytes[(chunkPos + array7.Length)..(chunkPos + num5)];
		return (NewChunk: Concat(array7, subArray), OrigSize: num5, Ok: true);
	}

	private static bool UpdateChunkTable(byte[] raw, int block6Pos, int oldSz, int newSz)
	{
		int num = newSz - oldSz;
		if (num == 0)
		{
			return true;
		}
		byte[] bytes = BitConverter.GetBytes((uint)block6Pos);
		int num2 = Math.Min(raw.Length, 262144);
		int num3 = -1;
		int num4 = 0;
		while (num4 < num2)
		{
			int num5 = IndexOf(raw, bytes, num4, num2);
			if (num5 < 0)
			{
				break;
			}
			if (num5 >= 8)
			{
				uint num6 = BitConverter.ToUInt32(raw, num5 - 4);
				uint num7 = BitConverter.ToUInt32(raw, num5 + 4);
				if (num6 != 0 && num6 < 50000000 && num7 != 0 && num7 < raw.Length)
				{
					num3 = num5;
					break;
				}
			}
			num4 = num5 + 1;
		}
		if (num3 < 0)
		{
			return false;
		}
		WriteU32(raw, num3 + 4, (uint)newSz);
		for (int i = num3 + 16; i + 4 <= num2; i += 16)
		{
			uint num8 = BitConverter.ToUInt32(raw, i);
			if (num8 < (uint)block6Pos || num8 > (uint)raw.Length)
			{
				break;
			}
			WriteU32(raw, i, (uint)(num8 + num));
		}
		return true;
	}

	private static IEnumerable<(int Pos, int BlkSz, int UncTot, byte[] Dec, int End)> IterChunks(byte[] raw)
	{
		int num = 0;
		while (num + 16 <= raw.Length)
		{
			if (BitConverter.ToUInt32(raw, num) != 2653586369u)
			{
				num++;
				continue;
			}
			uint num2 = BitConverter.ToUInt32(raw, num + 4);
			uint num3 = BitConverter.ToUInt32(raw, num + 12);
			if (!ValidBlkSz.Contains(num2) || num3 <= 4096 || num3 >= 50000000)
			{
				num++;
				continue;
			}
			int num4 = (int)((num3 + num2 - 1) / num2);
			int num5 = num + 16 + num4 * 8;
			if (num5 > raw.Length)
			{
				num++;
				continue;
			}
			uint[] array = new uint[num4];
			for (int i = 0; i < num4; i++)
			{
				array[i] = BitConverter.ToUInt32(raw, num + 16 + i * 8);
			}
			long num6 = num5 + array.Aggregate(0L, (long s, uint c) => s + c);
			if (num6 > raw.Length)
			{
				num++;
				continue;
			}
			int cEnd = (int)num6;
			byte[] item;
			try
			{
				List<byte> list = new List<byte>((int)num3);
				int num7 = num5;
				for (int num8 = 0; num8 < num4; num8++)
				{
					list.AddRange(ZlibDecompress(raw, num7, (int)array[num8]));
					num7 += (int)array[num8];
				}
				item = list.ToArray();
			}
			catch
			{
				num++;
				continue;
			}
			yield return (Pos: num, BlkSz: (int)num2, UncTot: (int)num3, Dec: item, End: cEnd);
			num = cEnd;
		}
	}

	private static List<List<(int W, int Ds, int De)>> FindInlineChains(byte[] dec)
	{
		List<List<(int, int, int)>> list = new List<List<(int, int, int)>>();
		int start = 0;
		while (true)
		{
			int num = IndexOf(dec, Ph4dInlineB, start);
			if (num < 0 || num + 20 > dec.Length)
			{
				break;
			}
			start = num + 1;
			int num2 = BitConverter.ToInt32(dec, num + 4);
			int num3 = BitConverter.ToInt32(dec, num + 8);
			if (num2 != 2048 || num3 != 2048)
			{
				continue;
			}
			int num4 = num + 12;
			int num5 = num4 + 2048;
			if (num5 + 8 > dec.Length)
			{
				continue;
			}
			int num6 = BitConverter.ToInt32(dec, num5);
			int num7 = BitConverter.ToInt32(dec, num5 + 4);
			if (num6 != 64 || num7 != 64)
			{
				continue;
			}
			List<(int, int, int)> list2 = new List<(int, int, int)> { (64, num4, num5) };
			int num8 = num5 + 8;
			(int, int)[] subArray = Ph4dSpecs[1..];
			for (int i = 0; i < subArray.Length; i++)
			{
				var (item, num9) = subArray[i];
				if (num8 + 12 > dec.Length)
				{
					break;
				}
				int num10 = BitConverter.ToInt32(dec, num8);
				int num11 = BitConverter.ToInt32(dec, num8 + 4);
				int num12 = BitConverter.ToInt32(dec, num8 + 8);
				if (num10 != 65536 || num11 != num9 || num12 != num9)
				{
					break;
				}
				int num13 = num8 + 12;
				int num14 = num13 + num9;
				if (num14 + 8 <= dec.Length)
				{
					list2.Add((item, num13, num14));
					num8 = num14 + 8;
				}
			}
			if (list2.Count >= 3)
			{
				list.Add(list2);
			}
		}
		return list;
	}

	private static string BackupUpk(string gamePath, string backupDir)
	{
		Directory.CreateDirectory(backupDir);
		string text = Path.Combine(backupDir, Path.GetFileName(gamePath));
		if (!File.Exists(text))
		{
			File.Copy(gamePath, text, overwrite: false);
		}
		return text;
	}

	private static string BackupTfcRegion(string tfcPath, long offset, int size, string backupDir)
	{
		string text = Path.Combine(backupDir, "tfc_regions");
		Directory.CreateDirectory(text);
		string path = $"{Path.GetFileNameWithoutExtension(tfcPath)}_{offset}_{size}.bin";
		string text2 = Path.Combine(text, path);
		if (!File.Exists(text2))
		{
			using FileStream fileStream = File.OpenRead(tfcPath);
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
			File.WriteAllBytes(text2, array[..i]);
		}
		return text2;
	}

	private static void PurgeStaleRegionBackups(string tfcPath, long offset, int keepSize, string backupDir)
	{
		try
		{
			string path = Path.Combine(backupDir, "tfc_regions");
			if (!Directory.Exists(path))
			{
				return;
			}
			string fileNameWithoutExtension = Path.GetFileNameWithoutExtension(tfcPath);
			Regex regex = new Regex($"^{Regex.Escape(fileNameWithoutExtension)}_{offset}_(\\d+)(\\.bin|\\.patched\\.bin)$");
			string[] files = Directory.GetFiles(path, $"{fileNameWithoutExtension}_{offset}_*.bin");
			foreach (string path2 in files)
			{
				Match match = regex.Match(Path.GetFileName(path2));
				if (!match.Success || !(match.Groups[1].Value == keepSize.ToString()))
				{
					try
					{
						File.Delete(path2);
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
	}

	private static void WriteTfcRegionEcho(string tfcPath, long offset, int size, byte[] payload, string backupDir)
	{
		try
		{
			byte[] array = new byte[size];
			Array.Copy(payload, 0, array, 0, Math.Min(payload.Length, size));
			string text = Path.Combine(backupDir, "tfc_regions");
			Directory.CreateDirectory(text);
			string path = $"{Path.GetFileNameWithoutExtension(tfcPath)}_{offset}_{size}.patched.bin";
			File.WriteAllBytes(Path.Combine(text, path), array);
		}
		catch
		{
		}
	}

	private static void RecordTfcSize(string tfcPath, string backupDir, long vanillaSize)
	{
		Directory.CreateDirectory(backupDir);
		string path = Path.Combine(backupDir, "tfc_original_sizes.json");
		Dictionary<string, long> dictionary = new Dictionary<string, long>();
		if (File.Exists(path))
		{
			try
			{
				if (JsonNode.Parse(File.ReadAllText(path)) is JsonObject jsonObject)
				{
					foreach (KeyValuePair<string, JsonNode> item in jsonObject)
					{
						dictionary[item.Key] = item.Value?.GetValue<long>() ?? 0;
					}
				}
			}
			catch
			{
			}
		}
		string fileName = Path.GetFileName(tfcPath);
		if (dictionary.ContainsKey(fileName))
		{
			return;
		}
		dictionary[fileName] = vanillaSize;
		JsonObject jsonObject2 = new JsonObject();
		foreach (var (propertyName, value) in dictionary)
		{
			jsonObject2[propertyName] = JsonValue.Create(value);
		}
		File.WriteAllText(path, jsonObject2.ToJsonString(new JsonSerializerOptions
		{
			WriteIndented = true
		}));
	}

	private static string PatchUpk(string gamePath, string backupDir, byte[] pngDxt64, byte[] postTrail, Dictionary<int, byte[]> ph4dDxt)
	{
		string bakPath = BackupUpk(gamePath, backupDir);
		byte[] array = File.ReadAllBytes(bakPath);
		(int, int, int, byte[], int)? tuple = FindSig(array, VanillaThumbSig);
		int num;
		int num2;
		int num3;
		byte[] array2;
		int blkSz;
		if (tuple.HasValue)
		{
			(num, num2, num3, array2, blkSz) = tuple.Value;
		}
		else
		{
			(int, int, int, byte[], int)? tuple3 = FindSig(array, VanPreTrail);
			if (!tuple3.HasValue)
			{
				return Bail("skip");
			}
			(int, int, int, byte[], int) value = tuple3.Value;
			num = value.Item1;
			num2 = value.Item2;
			int item = value.Item3;
			array2 = value.Item4;
			blkSz = value.Item5;
			num3 = item + 116;
		}
		if (num3 < 116)
		{
			return Bail("error:sig_too_close");
		}
		byte[] array3 = (byte[])array2.Clone();
		if (!Enumerable.SequenceEqual(array2[(num3 - 116)..num3], VanPreTrail))
		{
			return Bail("error:pre_trail_mismatch");
		}
		byte[] subArray = array2[(num3 + 2048)..(num3 + 2744)];
		byte[] array4 = Concat(pngDxt64, subArray);
		PatchedPreTrail.CopyTo(array3, num3 - 116);
		array4.CopyTo(array3, num3);
		postTrail.CopyTo(array3, num3 + 2744);
		(int, int) modifiedRange = (num3 - 116, num3 + 2860);
		(byte[]? NewChunk, int OrigSize, bool Ok) tuple4 = RecompChunkInplace(array, num, array3, blkSz, modifiedRange);
		byte[] array5;
		int num4;
		(array5, num4, _) = tuple4;
		if (!tuple4.Ok || array5 == null)
		{
			byte[] array6 = RecompChunk(array3, blkSz);
			num4 = num2 - num;
			if (array6.Length > num4)
			{
				return Bail("error:oversize");
			}
			byte[] subArray2 = array[(num + array6.Length)..num2];
			array5 = Concat(array6, subArray2);
		}
		byte[] array7 = new byte[num + array5.Length + (array.Length - num2)];
		array[..num].CopyTo(array7, 0);
		array5.CopyTo(array7, num);
		array[num2..].CopyTo(array7, num + array5.Length);
		List<(int, int, int, byte[], int)> list = IterChunks(array).ToList();
		List<(int, int, int, byte[], int)> list2 = IterChunks(array7).ToList();
		if (list2.Count >= list.Count)
		{
			for (int i = 0; i < list.Count && i < list2.Count; i++)
			{
				byte[] vDec = list[i].Item4;
				(int, int, int, byte[], int) tuple6 = list2[i];
				int item2 = tuple6.Item1;
				int item3 = tuple6.Item2;
				byte[] gDec = tuple6.Item4;
				int item4 = tuple6.Item5;
				List<List<(int, int, int)>> list3 = FindInlineChains(vDec);
				if (list3.Count == 0)
				{
					continue;
				}
				List<(int, int, int)> list4 = new List<(int, int, int)>();
				foreach (List<(int, int, int)> item7 in list3)
				{
					(int, int, int) tuple7 = item7[0];
					int item5 = tuple7.Item2;
					int item6 = tuple7.Item3;
					if (item6 <= gDec.Length && item6 <= vDec.Length && !Enumerable.SequenceEqual(gDec[item5..item6], vDec[item5..item6]) && item7.Skip(1).Any<(int, int, int)>(((int W, int Ds, int De) m) => m.De <= vDec.Length && m.De <= gDec.Length && Enumerable.SequenceEqual(gDec[m.Ds..m.De], vDec[m.Ds..m.De])))
					{
						list4.AddRange(item7);
					}
				}
				if (list4.Count == 0)
				{
					continue;
				}
				byte[] array8 = (byte[])gDec.Clone();
				foreach (var (key, index, _) in list4)
				{
					if (ph4dDxt.TryGetValue(key, out byte[] value2))
					{
						value2.CopyTo(array8, index);
					}
				}
				(int, int) modifiedRange2 = (list4.Min<(int, int, int)>(((int W, int Ds, int De) m) => m.Ds), list4.Max<(int, int, int)>(((int W, int Ds, int De) m) => m.De));
				var (array9, _, flag) = RecompChunkInplace(array7, item2, array8, item3, modifiedRange2);
				if (!flag || array9 == null)
				{
					byte[] array10 = RecompChunk(array8, item3);
					if (array10.Length <= item4 - item2)
					{
						byte[] subArray3 = array7[(item2 + array10.Length)..item4];
						array9 = Concat(array10, subArray3);
						flag = true;
					}
				}
				if (flag && array9 != null)
				{
					array9.CopyTo(array7, item2);
					list2 = IterChunks(array7).ToList();
				}
			}
		}
		File.WriteAllBytes(gamePath, array7);
		GamePaths.SaveEchoBytes(array7, bakPath);
		return "ok";
		string Bail(string reason)
		{
			try
			{
				File.Delete(bakPath);
			}
			catch
			{
			}
			return reason;
		}
	}

	private static byte[] MakeTfcEntry(byte[] dxtRaw)
	{
		int num = Math.Max(1, (dxtRaw.Length + 131072 - 1) / 131072);
		byte[][] array = new byte[num][];
		byte[][] array2 = new byte[num][];
		for (int i = 0; i < num; i++)
		{
			int num2 = i * 131072;
			int num3 = Math.Min(131072, dxtRaw.Length - num2);
			array[i] = dxtRaw[num2..(num2 + num3)];
			array2[i] = ZlibCompress(array[i]);
		}
		int val = array2.Sum((byte[] c) => c.Length);
		byte[] array3 = new byte[16 + num * 8];
		WriteU32(array3, 0, 2653586369u);
		WriteU32(array3, 4, 131072u);
		WriteU32(array3, 8, (uint)val);
		WriteU32(array3, 12, (uint)dxtRaw.Length);
		for (int num4 = 0; num4 < num; num4++)
		{
			WriteU32(array3, 16 + num4 * 8, (uint)array2[num4].Length);
			WriteU32(array3, 16 + num4 * 8 + 4, (uint)array[num4].Length);
		}
		return Concat(array3, Concat(array2));
	}

	private static byte[]? TfcCompress(byte[] dxtRaw, int slotSize, string? tailPath = null, long tailOffset = 0L)
	{
		int num = dxtRaw.Length;
		int num2 = Math.Max(1, (num + 131072 - 1) / 131072);
		byte[][] array = new byte[num2][];
		for (int i = 0; i < num2; i++)
		{
			int num3 = i * 131072;
			int num4 = Math.Min(131072, num - num3);
			array[i] = dxtRaw[num3..(num3 + num4)];
		}
		int num5 = 16 + num2 * 8;
		int num6 = slotSize - num5;
		byte[][] array2 = array.Select((byte[] r) => ZlibCompress(r)).ToArray();
		if (array2.Sum((byte[] c) => c.Length) <= num6)
		{
			int[] array3 = new int[8] { 8, 7, 6, 5, 4, 3, 2, 1 };
			foreach (int level in array3)
			{
				byte[][] array4 = array.Select((byte[] r) => ZlibCompress(r, level)).ToArray();
				if (array4.Sum((byte[] c) => c.Length) > num6)
				{
					break;
				}
				array2 = array4;
			}
		}
		int val = array2.Sum((byte[] c) => c.Length);
		byte[] array5 = new byte[num5];
		WriteU32(array5, 0, 2653586369u);
		WriteU32(array5, 4, 131072u);
		WriteU32(array5, 8, (uint)val);
		WriteU32(array5, 12, (uint)num);
		for (int num8 = 0; num8 < num2; num8++)
		{
			WriteU32(array5, 16 + num8 * 8, (uint)array2[num8].Length);
			WriteU32(array5, 16 + num8 * 8 + 4, (uint)array[num8].Length);
		}
		byte[] array6 = Concat(array5, Concat(array2));
		if (array6.Length > slotSize)
		{
			return null;
		}
		int num9 = slotSize - array6.Length;
		if (num9 == 0)
		{
			return array6;
		}
		byte[] array7;
		if (tailPath != null && File.Exists(tailPath))
		{
			long num10 = tailOffset + array6.Length;
			long num11 = Math.Max(0L, new FileInfo(tailPath).Length - num10);
			array7 = new byte[num9];
			if (num11 > 0)
			{
				using FileStream fileStream = File.OpenRead(tailPath);
				fileStream.Seek(num10, SeekOrigin.Begin);
				int num12 = (int)Math.Min(num9, num11);
				int num14;
				for (int num13 = 0; num13 < num12; num13 += num14)
				{
					num14 = fileStream.Read(array7, num13, num12 - num13);
					if (num14 == 0)
					{
						break;
					}
				}
			}
		}
		else
		{
			array7 = new byte[num9];
		}
		return Concat(array6, array7);
	}

	private unsafe static byte[] QuantizeDxt1(byte[] pngBytes, int w, int nColors)
	{
		using Bitmap bitmap = LoadPngCompositeResize(pngBytes, w, w);
		int num = Math.Max(2, (int)Math.Ceiling(Math.Pow(nColors, 1.0 / 3.0)));
		double num2 = 255.0 / (double)(num - 1);
		BitmapData bitmapData = bitmap.LockBits(new Rectangle(0, 0, w, w), ImageLockMode.ReadWrite, PixelFormat.Format32bppArgb);
		try
		{
			byte* scan = (byte*)bitmapData.Scan0;
			for (int i = 0; i < w; i++)
			{
				byte* ptr = scan + i * bitmapData.Stride;
				for (int j = 0; j < w; j++)
				{
					ptr[j * 4] = (byte)Math.Min(255.0, (double)(int)Math.Round((double)(int)ptr[j * 4] / num2) * num2);
					ptr[j * 4 + 1] = (byte)Math.Min(255.0, (double)(int)Math.Round((double)(int)ptr[j * 4 + 1] / num2) * num2);
					ptr[j * 4 + 2] = (byte)Math.Min(255.0, (double)(int)Math.Round((double)(int)ptr[j * 4 + 2] / num2) * num2);
				}
			}
		}
		finally
		{
			bitmap.UnlockBits(bitmapData);
		}
		return PngToDxt1FromBitmap(bitmap, w, w);
	}

	private static void W32(byte[] buf, int off, uint val)
	{
		BitConverter.GetBytes(val).CopyTo(buf, off);
	}

	private static void W64(byte[] buf, int off, ulong val)
	{
		BitConverter.GetBytes(val).CopyTo(buf, off);
	}

	private static string PatchMutators(string gamePath, string gameDir, string backupDir, byte[] pngBytes)
	{
		string text = Path.Combine(gameDir, "Textures4.tfc");
		if (!File.Exists(text))
		{
			return "skip:textures4_missing";
		}
		string bakPath = BackupUpk(gamePath, backupDir);
		byte[] array = File.ReadAllBytes(bakPath);
		(byte[], int, int)? tuple = DecompChunkAt(array, 5491748);
		if (!tuple.HasValue)
		{
			return Bail("error:block6_decomp_failed");
		}
		(byte[], int, int) value = tuple.Value;
		byte[] item = value.Item1;
		int item2 = value.Item2;
		int item3 = value.Item3;
		byte[] array2 = (byte[])item.Clone();
		(int, int, long)[] array3 = new(int, int, long)[6]
		{
			(644565, 4, 339187L),
			(644569, 8, 2792441005L),
			(644593, 4, 112868L),
			(644597, 8, 2792328137L),
			(644621, 4, 38630L),
			(644625, 8, 2792289507L)
		};
		for (int i = 0; i < array3.Length; i++)
		{
			(int, int, long) tuple2 = array3[i];
			int item4 = tuple2.Item1;
			int item5 = tuple2.Item2;
			long item6 = tuple2.Item3;
			long num = (long)((item5 == 4) ? BitConverter.ToUInt32(array2, item4) : BitConverter.ToUInt64(array2, item4));
			if (num != item6)
			{
				return Bail($"error:vanilla_mismatch@{item4}:{num}!={item6}");
			}
		}
		byte[] dxtRaw = PngToDxt1(pngBytes, 2048, 2048);
		byte[] dxtRaw2 = PngToDxt1(pngBytes, 1024, 1024);
		byte[] dxtRaw3 = PngToDxt1(pngBytes, 512, 512);
		byte[] array4 = MakeTfcEntry(dxtRaw);
		byte[] array5 = MakeTfcEntry(dxtRaw2);
		byte[] array6 = MakeTfcEntry(dxtRaw3);
		int num2 = array4.Length;
		int num3 = array5.Length;
		int num4 = array6.Length;
		long num5 = 3330012825L;
		long num6 = num5 + num2;
		long num7 = num6 + num3;
		RecordTfcSize(text, backupDir, 3330012825L);
		long length = new FileInfo(text).Length;
		long num8 = (ReservedTfcAppendWindows.TryGetValue("Textures4.tfc", out (long, long) value2) ? value2.Item2 : (3330012825u + num2 + num3 + num4));
		if (length > 3330012825u && length <= num8)
		{
			using (FileStream fileStream = new FileStream(text, FileMode.Open, FileAccess.Write))
			{
				fileStream.SetLength(3330012825L);
			}
			length = 3330012825L;
		}
		else if (length < 3330012825u)
		{
			return Bail("error:textures4_smaller_than_vanilla");
		}
		using (FileStream fileStream2 = new FileStream(text, FileMode.Open, FileAccess.Write))
		{
			long num9 = num7 + num4;
			if (fileStream2.Length < num9)
			{
				fileStream2.SetLength(num9);
			}
			fileStream2.Seek(num5, SeekOrigin.Begin);
			fileStream2.Write(array4);
			fileStream2.Write(array5);
			fileStream2.Write(array6);
		}
		W32(array2, 644565, (uint)num2);
		W64(array2, 644569, (ulong)num5);
		W32(array2, 644593, (uint)num3);
		W64(array2, 644597, (ulong)num6);
		W32(array2, 644621, (uint)num4);
		W64(array2, 644625, (ulong)num7);
		byte[] array7 = PngToDxt1(pngBytes, 64, 64);
		using (Bitmap srcImg = DecodeDxt1(array7, 64, 64))
		{
			byte[] array8 = PngToDxt1(pngBytes, 32, 32, srcImg);
			using Bitmap srcImg2 = DecodeDxt1(array8, 32, 32);
			byte[] array9 = PngToDxt1(pngBytes, 16, 16, srcImg2);
			using Bitmap srcImg3 = DecodeDxt1(array9, 16, 16);
			byte[] array10 = PngToDxt1(pngBytes, 8, 8, srcImg3);
			using Bitmap srcImg4 = DecodeDxt1(array10, 8, 8);
			byte[] value3 = PngToDxt1(pngBytes, 4, 4, srcImg4);
			Dictionary<int, byte[]> dictionary = new Dictionary<int, byte[]>
			{
				{ 64, array7 },
				{ 32, array8 },
				{ 16, array9 },
				{ 8, array10 },
				{ 4, value3 }
			};
			(int, int, int, int)[] mbMips = MbMips;
			for (int i = 0; i < mbMips.Length; i++)
			{
				var (key, _, index, _) = mbMips[i];
				dictionary[key].CopyTo(array2, index);
			}
			byte[] array11 = null;
			int num10 = item3;
			int num11 = 0;
			(byte[], int, int)? tuple4 = DecompChunkAt(array, item3);
			if (tuple4.HasValue)
			{
				(byte[], int, int) value4 = tuple4.Value;
				byte[] item7 = value4.Item1;
				int item8 = value4.Item2;
				int item9 = value4.Item3;
				byte[] array12 = (byte[])item7.Clone();
				num10 = item9;
				num11 = num10 - item3;
				if (Enumerable.SequenceEqual(array12[484734..484738], MbB7PfBc7Bytes))
				{
					MbB7PfDxt5Bytes.CopyTo(array12, 484734);
				}
				foreach (var (off, val) in _MB_D2K_OIF_OFFS_AND_NEW_OIFS)
				{
					W64(array12, off, (ulong)val);
				}
				mbMips = MbD2kMips;
				for (int i = 0; i < mbMips.Length; i++)
				{
					var (width, height, index2, _) = mbMips[i];
					PngToDxt5(pngBytes, width, height).CopyTo(array12, index2);
				}
				string text2 = Path.Combine(gameDir, "Textures3.tfc");
				if (File.Exists(text2))
				{
					byte[] array13 = MakeTfcEntry(PngToDxt5(pngBytes, 2048, 2048));
					PurgeStaleRegionBackups(text2, MbD2kNewOifs[0], array13.Length, backupDir);
					BackupTfcRegion(text2, MbD2kNewOifs[0], array13.Length, backupDir);
					using (FileStream fileStream3 = new FileStream(text2, FileMode.Open, FileAccess.Write))
					{
						fileStream3.Seek(MbD2kNewOifs[0], SeekOrigin.Begin);
						fileStream3.Write(array13);
					}
					WriteTfcRegionEcho(text2, MbD2kNewOifs[0], array13.Length, array13, backupDir);
					(long, int, int, int)[] mbD2kTfcWrites = MbD2kTfcWrites;
					for (int i = 0; i < mbD2kTfcWrites.Length; i++)
					{
						(long, int, int, int) tuple7 = mbD2kTfcWrites[i];
						long item10 = tuple7.Item1;
						int item11 = tuple7.Item2;
						int item12 = tuple7.Item3;
						int item13 = tuple7.Item4;
						byte[] dxtRaw4 = PngToDxt5(pngBytes, item12, item13);
						BackupTfcRegion(text2, item10, item11, backupDir);
						byte[] array14 = TfcCompress(dxtRaw4, item11, text2, item10);
						if (array14 == null)
						{
							byte[] array15 = MakeTfcEntry(dxtRaw4);
							if (array15.Length < item11)
							{
								byte[] array16 = new byte[item11];
								array15.CopyTo(array16, 0);
								array14 = array16;
							}
							else
							{
								array14 = array15;
							}
						}
						using FileStream fileStream4 = new FileStream(text2, FileMode.Open, FileAccess.Write);
						fileStream4.Seek(item10, SeekOrigin.Begin);
						fileStream4.Write(array14, 0, Math.Min(array14.Length, item11));
						WriteTfcRegionEcho(text2, item10, item11, array14, backupDir);
					}
				}
				(int, int, int)[] mbGeoFixes = MbGeoFixes;
				for (int i = 0; i < mbGeoFixes.Length; i++)
				{
					var (num12, num13, val2) = mbGeoFixes[i];
					if (BitConverter.ToUInt32(array12, num12) == (uint)num13)
					{
						WriteU32(array12, num12, (uint)val2);
					}
				}
				mbMips = MbN2kMips;
				for (int i = 0; i < mbMips.Length; i++)
				{
					var (w, h, index3, _) = mbMips[i];
					FlatNormalBc7(w, h).CopyTo(array12, index3);
				}
				if (File.Exists(text2))
				{
					string text3 = Path.Combine(gameDir, "Textures3.tfc");
					(long, int, int, int)[] mbD2kTfcWrites = MbN2kTfcWrites;
					for (int i = 0; i < mbD2kTfcWrites.Length; i++)
					{
						(long, int, int, int) tuple10 = mbD2kTfcWrites[i];
						long item14 = tuple10.Item1;
						int item15 = tuple10.Item2;
						int item16 = tuple10.Item3;
						int item17 = tuple10.Item4;
						byte[] dxtRaw5 = FlatNormalBc7(item16, item17);
						BackupTfcRegion(text3, item14, item15, backupDir);
						byte[] array17 = TfcCompress(dxtRaw5, item15, text3, item14);
						if (array17 == null)
						{
							byte[] array18 = MakeTfcEntry(dxtRaw5);
							byte[] array19 = new byte[item15];
							array18[..Math.Min(array18.Length, item15)].CopyTo(array19, 0);
							array17 = array19;
						}
						using FileStream fileStream5 = new FileStream(text3, FileMode.Open, FileAccess.Write);
						fileStream5.Seek(item14, SeekOrigin.Begin);
						fileStream5.Write(array17, 0, Math.Min(array17.Length, item15));
						WriteTfcRegionEcho(text3, item14, item15, array17, backupDir);
					}
				}
				int item18 = MbGeoFixes.Min(((int DecOff, int VanIdx, int WrkIdx) f) => f.DecOff);
				int item19 = MbN2kMips[^1].De;
				(int, int) modifiedRange = (item18, item19);
				(byte[]? NewChunk, int OrigSize, bool Ok) tuple11 = RecompChunkInplace(array, item3, array12, item8, modifiedRange);
				byte[] item20 = tuple11.NewChunk;
				array11 = (tuple11.Ok ? item20 : RecompChunk(array12, item8));
			}
			(int, int) modifiedRange2 = (644565, MbMips[^1].De);
			int num14 = item3 - 5491748;
			(byte[]? NewChunk, int OrigSize, bool Ok) tuple12 = RecompChunkInplace(array, 5491748, array2, item2, modifiedRange2);
			byte[] item21 = tuple12.NewChunk;
			byte[] array20 = (tuple12.Ok ? item21 : RecompChunk(array2, item2));
			List<byte> list = new List<byte>(array.Length);
			list.AddRange(array[..5491748]);
			list.AddRange(array20);
			if (array11 != null)
			{
				list.AddRange(array11);
			}
			list.AddRange(array[num10..]);
			byte[] array21 = list.ToArray();
			int num15 = array20.Length;
			if (num15 != num14 && !UpdateChunkTable(array21, 5491748, num14, num15))
			{
				return "error:chunk_table_update_failed";
			}
			if (array11 != null)
			{
				int num16 = array11.Length;
				int block6Pos = 5491748 + num15;
				if (num16 != num11 && !UpdateChunkTable(array21, block6Pos, num11, num16))
				{
					return "error:b7_chunk_table_update_failed";
				}
			}
			File.WriteAllBytes(gamePath, array21);
			GamePaths.SaveEchoBytes(array21, bakPath);
			return "ok";
		}
		string Bail(string reason)
		{
			try
			{
				File.Delete(bakPath);
			}
			catch
			{
			}
			return reason;
		}
	}

	private static ZipArchiveEntry? PickDiffuseFromZip(ZipArchive zip)
	{
		List<ZipArchiveEntry> list = zip.Entries.Where((ZipArchiveEntry e) => e.FullName.Split('/').Last().EndsWith(".png", StringComparison.OrdinalIgnoreCase)).ToList();
		List<ZipArchiveEntry> list2 = list.Where((ZipArchiveEntry e) => e.FullName.Contains("diffuse", StringComparison.OrdinalIgnoreCase) || e.FullName.Contains("_d.", StringComparison.OrdinalIgnoreCase)).ToList();
		List<ZipArchiveEntry> list3 = list.Where((ZipArchiveEntry e) => !NonDiffuseTokens.Any((string t) => e.FullName.Contains(t, StringComparison.OrdinalIgnoreCase))).ToList();
		List<ZipArchiveEntry> list4 = ((list2.Count > 0) ? list2 : ((list3.Count > 0) ? list3 : list));
		if (list4.Count != 0)
		{
			return list4.MaxBy((ZipArchiveEntry e) => e.Length);
		}
		return null;
	}

	public static List<(string Name, string File)> ListVariants(byte[] zipBytes)
	{
		try
		{
			using MemoryStream stream = new MemoryStream(zipBytes);
			using ZipArchive zipArchive = new ZipArchive(stream, ZipArchiveMode.Read);
			List<ZipArchiveEntry> list = zipArchive.Entries.Where((ZipArchiveEntry e) => e.FullName.Split('/').Last().EndsWith(".png", StringComparison.OrdinalIgnoreCase)).ToList();
			List<ZipArchiveEntry> list2 = list.Where((ZipArchiveEntry e) => e.FullName.Contains("diffuse", StringComparison.OrdinalIgnoreCase) || e.FullName.Contains("_d.", StringComparison.OrdinalIgnoreCase)).ToList();
			List<ZipArchiveEntry> list3 = list.Where((ZipArchiveEntry e) => !NonDiffuseTokens.Any((string t) => e.FullName.Contains(t, StringComparison.OrdinalIgnoreCase))).ToList();
			return ((list2.Count > 0) ? list2 : ((list3.Count > 0) ? list3 : list)).Select((ZipArchiveEntry e) => (Path.GetFileNameWithoutExtension(e.FullName.Split('/').Last()), FullName: e.FullName)).ToList();
		}
		catch
		{
			return new List<(string, string)>();
		}
	}

	public static byte[]? LoadPngFromZipByFile(byte[] zipBytes, string entryPath)
	{
		try
		{
			using MemoryStream stream = new MemoryStream(zipBytes);
			using ZipArchive zipArchive = new ZipArchive(stream, ZipArchiveMode.Read);
			ZipArchiveEntry zipArchiveEntry = zipArchive.Entries.FirstOrDefault((ZipArchiveEntry e) => string.Equals(e.FullName, entryPath, StringComparison.OrdinalIgnoreCase));
			if (zipArchiveEntry == null)
			{
				return null;
			}
			using Stream stream2 = zipArchiveEntry.Open();
			using MemoryStream memoryStream = new MemoryStream();
			stream2.CopyTo(memoryStream);
			return memoryStream.ToArray();
		}
		catch
		{
			return null;
		}
	}

	public static byte[]? LoadPngFromZip(byte[] zipBytes)
	{
		try
		{
			using MemoryStream stream = new MemoryStream(zipBytes);
			using ZipArchive zip = new ZipArchive(stream, ZipArchiveMode.Read);
			ZipArchiveEntry zipArchiveEntry = PickDiffuseFromZip(zip);
			if (zipArchiveEntry == null)
			{
				return null;
			}
			using Stream stream2 = zipArchiveEntry.Open();
			using MemoryStream memoryStream = new MemoryStream();
			stream2.CopyTo(memoryStream);
			return memoryStream.ToArray();
		}
		catch
		{
			return null;
		}
	}

	public static (byte[]? Png, string? Name) LoadPngFromZipWithName(byte[] zipBytes)
	{
		try
		{
			using MemoryStream stream = new MemoryStream(zipBytes);
			using ZipArchive zip = new ZipArchive(stream, ZipArchiveMode.Read);
			ZipArchiveEntry zipArchiveEntry = PickDiffuseFromZip(zip);
			if (zipArchiveEntry == null)
			{
				return (Png: null, Name: null);
			}
			string fileNameWithoutExtension = Path.GetFileNameWithoutExtension(zipArchiveEntry.FullName.Split('/').Last());
			using Stream stream2 = zipArchiveEntry.Open();
			using MemoryStream memoryStream = new MemoryStream();
			stream2.CopyTo(memoryStream);
			return (Png: memoryStream.ToArray(), Name: fileNameWithoutExtension);
		}
		catch
		{
			return (Png: null, Name: null);
		}
	}

	public static List<(string Name, byte[] Png)> LoadAllBallsFromZip(byte[] zipBytes)
	{
		List<(string, byte[])> list = new List<(string, byte[])>();
		try
		{
			using MemoryStream stream = new MemoryStream(zipBytes);
			using ZipArchive zipArchive = new ZipArchive(stream, ZipArchiveMode.Read);
			List<ZipArchiveEntry> list2 = zipArchive.Entries.Where((ZipArchiveEntry e) => e.FullName.Split('/').Last().EndsWith(".png", StringComparison.OrdinalIgnoreCase)).ToList();
			if (list2.Count == 0)
			{
				return list;
			}
			if (list2.Count == 1)
			{
				ZipArchiveEntry zipArchiveEntry = list2[0];
				string fileNameWithoutExtension = Path.GetFileNameWithoutExtension(zipArchiveEntry.FullName.Split('/').Last());
				using Stream stream2 = zipArchiveEntry.Open();
				using MemoryStream memoryStream = new MemoryStream();
				stream2.CopyTo(memoryStream);
				list.Add((fileNameWithoutExtension, memoryStream.ToArray()));
				return list;
			}
			List<ZipArchiveEntry> list3 = list2.Where((ZipArchiveEntry e) => !NonDiffuseTokens.Any((string t) => e.FullName.Contains(t, StringComparison.OrdinalIgnoreCase))).ToList();
			if (list3.Count == 0)
			{
				list3 = list2;
			}
			foreach (ZipArchiveEntry item in list3)
			{
				try
				{
					string fileNameWithoutExtension2 = Path.GetFileNameWithoutExtension(item.FullName.Split('/').Last());
					using Stream stream3 = item.Open();
					using MemoryStream memoryStream2 = new MemoryStream();
					stream3.CopyTo(memoryStream2);
					list.Add((fileNameWithoutExtension2, memoryStream2.ToArray()));
				}
				catch
				{
				}
			}
		}
		catch
		{
		}
		return list;
	}

	public static Dictionary<string, object> ApplyBall(byte[] pngBytes, string gameDir, string backupDir, Action<int, string>? progressCb = null)
	{
		try
		{
			Directory.CreateDirectory(backupDir);
			Prog(0, "Generating textures from PNG…");
			byte[] array = PngToDxt1(pngBytes, 64, 64);
			using Bitmap bitmap = DecodeDxt1(array, 64, 64);
			int[] array2 = Array.Empty<int>();
			int[] source = Array.Empty<int>();
			int[] source2 = Array.Empty<int>();
			int width = bitmap.Width;
			int height = bitmap.Height;
			int num = width * height;
			int[] rr = new int[num];
			int[] gg = new int[num];
			int[] bb = new int[num];
			GetRgbPixels(bitmap, rr, gg, bb);
			int[] array3 = (from i in Enumerable.Range(0, num)
				where Math.Max(rr[i], Math.Max(gg[i], bb[i])) >= 15
				select i).ToArray();
			if (array3.Length != 0)
			{
				array2 = array3.Select((int i) => rr[i]).ToArray();
				source = array3.Select((int i) => gg[i]).ToArray();
				source2 = array3.Select((int i) => bb[i]).ToArray();
			}
			(int, int, int) value = ((array2.Length != 0) ? ((int)array2.Average(), (int)source.Average(), (int)source2.Average()) : (128, 128, 128));
			byte[] postTrail = GeneratePostTrail(pngBytes, bitmap, value);
			byte[] array4 = PngToDxt1(pngBytes, 32, 32, bitmap);
			using Bitmap srcImg = DecodeDxt1(array4, 32, 32);
			byte[] array5 = PngToDxt1(pngBytes, 16, 16, srcImg);
			using Bitmap srcImg2 = DecodeDxt1(array5, 16, 16);
			byte[] array6 = PngToDxt1(pngBytes, 8, 8, srcImg2);
			using Bitmap srcImg3 = DecodeDxt1(array6, 8, 8);
			byte[] value2 = PngToDxt1(pngBytes, 4, 4, srcImg3);
			Dictionary<int, byte[]> ph4dDxt = new Dictionary<int, byte[]>
			{
				{ 64, array },
				{ 32, array4 },
				{ 16, array5 },
				{ 8, array6 },
				{ 4, value2 }
			};
			Prog(5, "Scanning game files…");
			List<string> list = (from f in Directory.GetFiles(gameDir, "*.upk")
				where BallUpks.Contains(Path.GetFileName(f))
				orderby f
				select f).ToList();
			int count = list.Count;
			int num2 = 0;
			int num3 = 0;
			int num4 = 0;
			for (int num5 = 0; num5 < list.Count; num5++)
			{
				Prog(5 + (int)((double)num5 * 65.0 / (double)Math.Max(count, 1)), "Patching " + Path.GetFileName(list[num5]) + "…");
				string text = PatchUpk(list[num5], backupDir, array, postTrail, ph4dDxt);
				if (text == "ok")
				{
					num2++;
				}
				else if (text == "skip")
				{
					num3++;
				}
				else
				{
					num4++;
				}
				try
				{
					GC.Collect(GC.MaxGeneration, GCCollectionMode.Optimized, blocking: false);
				}
				catch
				{
				}
			}
			Prog(72, "Patching Mutators_Balls_SF.upk…");
			string text2 = Path.Combine(gameDir, "Mutators_Balls_SF.upk");
			string value3 = "skip:not_found";
			if (File.Exists(text2))
			{
				value3 = PatchMutators(text2, gameDir, backupDir, pngBytes);
			}
			try
			{
				GC.Collect(GC.MaxGeneration, GCCollectionMode.Optimized, blocking: false);
			}
			catch
			{
			}
			Prog(75, "Preparing TFC texture cache…");
			Dictionary<(string, int), byte[]> dxtCache = new Dictionary<(string, int), byte[]>();
			List<(string, long, int, string, int)> list2 = VanillaTfcEntries.Concat<(string, long, int, string, int)>(AppendTfcEntries).ToList();
			AppendTfcEntries.ToHashSet();
			int count2 = list2.Count;
			int num6 = 0;
			int num7 = 0;
			int num8 = 0;
			Dictionary<(int, int), byte[]> dictionary = new Dictionary<(int, int), byte[]>();
			for (int num9 = 0; num9 < list2.Count; num9++)
			{
				var (tfcName, offset, slotSize, _, num10) = list2[num9];
				Prog(75 + (int)((double)num9 * 22.0 / (double)Math.Max(count2, 1)), "Patching " + tfcName + "…");
				string text3 = Path.Combine(gameDir, tfcName);
				if (!File.Exists(text3))
				{
					num7++;
					continue;
				}
				if (AppendTfcEntries.Any(((string Tfc, long Offset, int SlotSize, string Fmt, int W) e) => e.Tfc == tfcName && e.Offset == offset && e.SlotSize == slotSize))
				{
					RecordTfcSize(text3, backupDir, offset);
					long length = new FileInfo(text3).Length;
					long num11 = (ReservedTfcAppendWindows.TryGetValue(tfcName, out (long, long) value4) ? value4.Item2 : (offset + slotSize));
					if (length > offset && length <= num11)
					{
						using (FileStream fileStream = new FileStream(text3, FileMode.Open, FileAccess.Write))
						{
							fileStream.SetLength(offset);
						}
						length = offset;
					}
					else if (length < offset)
					{
						num8++;
						continue;
					}
					byte[] array7 = TfcCompress(GetDxt(num10), slotSize, null, 0L);
					if (array7 == null)
					{
						int[] array8 = new int[6] { 128, 64, 32, 16, 8, 4 };
						foreach (int num13 in array8)
						{
							(int, int) key = (num10, num13);
							if (!dictionary.TryGetValue(key, out var value5))
							{
								value5 = (dictionary[key] = QuantizeDxt1(pngBytes, num10, num13));
							}
							array7 = TfcCompress(value5, slotSize, null, 0L);
							if (array7 != null)
							{
								break;
							}
						}
					}
					if (array7 == null)
					{
						using Bitmap bitmap2 = new Bitmap(num10, num10, PixelFormat.Format32bppArgb);
						using Graphics graphics = Graphics.FromImage(bitmap2);
						graphics.Clear(Color.FromArgb(255, value.Item1, value.Item2, value.Item3));
						array7 = TfcCompress(PngToDxt1FromBitmap(bitmap2, num10, num10), slotSize, null, 0L);
					}
					if (array7 == null)
					{
						num8++;
						continue;
					}
					using (FileStream fileStream2 = new FileStream(text3, FileMode.Open, FileAccess.Write))
					{
						if (fileStream2.Length < offset + array7.Length)
						{
							fileStream2.SetLength(offset + array7.Length);
						}
						fileStream2.Seek(offset, SeekOrigin.Begin);
						fileStream2.Write(array7);
					}
					num6++;
					continue;
				}
				BackupTfcRegion(text3, offset, slotSize, backupDir);
				byte[] array10 = TfcCompress(GetDxt(num10), slotSize, text3, offset);
				if (array10 == null)
				{
					int[] array8 = new int[5] { 64, 32, 16, 8, 4 };
					foreach (int num14 in array8)
					{
						(int, int) key2 = (num10, num14);
						if (!dictionary.TryGetValue(key2, out var value6))
						{
							value6 = (dictionary[key2] = QuantizeDxt1(pngBytes, num10, num14));
						}
						array10 = TfcCompress(value6, slotSize, text3, offset);
						if (array10 != null)
						{
							break;
						}
					}
				}
				if (array10 == null)
				{
					num8++;
					continue;
				}
				using FileStream fileStream3 = new FileStream(text3, FileMode.Open, FileAccess.Write);
				fileStream3.Seek(offset, SeekOrigin.Begin);
				fileStream3.Write(array10);
				num6++;
				WriteTfcRegionEcho(text3, offset, slotSize, array10, backupDir);
			}
			Prog(100, "Done!");
			return new Dictionary<string, object>
			{
				["ok"] = true,
				["upk_ok"] = num2,
				["upk_skip"] = num3,
				["upk_err"] = num4,
				["tfc_ok"] = num6,
				["tfc_skip"] = num7,
				["tfc_err"] = num8,
				["mutators"] = value3
			};
			byte[] GetDxt(int w)
			{
				(string, int) key3 = ("DXT1", w);
				if (!dxtCache.TryGetValue(key3, out byte[] value7))
				{
					value7 = (dxtCache[key3] = PngToDxt1(pngBytes, w, w));
				}
				return value7;
			}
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

	public static Dictionary<string, object> RestoreBall(string gameDir, string backupDir, Action<int, string>? progressCb = null)
	{
		try
		{
			if (!Directory.Exists(backupDir))
			{
				return new Dictionary<string, object>
				{
					["ok"] = false,
					["error"] = "Backup folder not found"
				};
			}
			Prog(0, "Restoring UPK files…");
			int num = 0;
			List<string> list = (from f in Directory.GetFiles(backupDir)
				where f.EndsWith(".upk", StringComparison.OrdinalIgnoreCase)
				select f).ToList();
			int count = list.Count;
			for (int num2 = 0; num2 < count; num2++)
			{
				string text = list[num2];
				Prog((int)((double)num2 * 70.0 / (double)Math.Max(count, 1)), "Restoring " + Path.GetFileName(text) + "…");
				string text2 = Path.Combine(gameDir, Path.GetFileName(text));
				if (File.Exists(text2))
				{
					File.Copy(text, text2, overwrite: true);
					num++;
				}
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
			}
			Prog(72, "Restoring TFC regions…");
			string text3 = Path.Combine(backupDir, "tfc_regions");
			if (Directory.Exists(text3))
			{
				foreach (string item in from f in Directory.GetFiles(text3, "*.bin")
					where !f.EndsWith(".patched.bin", StringComparison.OrdinalIgnoreCase)
					select f)
				{
					string[] array = Path.GetFileNameWithoutExtension(item).Split('_');
					if (array.Length < 3 || !long.TryParse(array[^2], out var result) || !int.TryParse(array[^1], out var result2))
					{
						continue;
					}
					string tfcStem = string.Join("_", array[..^2]);
					List<string> list2 = (from f in Directory.GetFiles(gameDir, "*.tfc")
						where string.Equals(Path.GetFileNameWithoutExtension(f), tfcStem, StringComparison.OrdinalIgnoreCase)
						select f).ToList();
					if (list2.Count != 0)
					{
						string path = list2[0];
						byte[] array2 = File.ReadAllBytes(item);
						using (FileStream fileStream = new FileStream(path, FileMode.Open, FileAccess.Write))
						{
							fileStream.Seek(result, SeekOrigin.Begin);
							fileStream.Write(array2);
						}
						num++;
						try
						{
							File.Delete(item);
						}
						catch
						{
						}
						try
						{
							File.Delete(Path.Combine(text3, $"{tfcStem}_{result}_{result2}.patched.bin"));
						}
						catch
						{
						}
					}
				}
				try
				{
					if (!Directory.GetFiles(text3).Any())
					{
						Directory.Delete(text3);
					}
				}
				catch
				{
				}
			}
			Prog(85, "Truncating TFC files…");
			string path2 = Path.Combine(backupDir, "tfc_original_sizes.json");
			if (File.Exists(path2))
			{
				Dictionary<string, long> dictionary = new Dictionary<string, long>();
				try
				{
					if (JsonNode.Parse(File.ReadAllText(path2)) is JsonObject jsonObject)
					{
						foreach (KeyValuePair<string, JsonNode> item2 in jsonObject)
						{
							dictionary[item2.Key] = item2.Value?.GetValue<long>() ?? 0;
						}
					}
				}
				catch
				{
				}
				foreach (var (text5, num4) in dictionary)
				{
					string text6 = Path.Combine(gameDir, text5);
					if (!File.Exists(text6))
					{
						continue;
					}
					long length = new FileInfo(text6).Length;
					long num5 = (ReservedTfcAppendWindows.TryGetValue(text5, out (long, long) value) ? value.Item2 : num4);
					if (length > num4 && length <= num5)
					{
						using FileStream fileStream2 = new FileStream(text6, FileMode.Open, FileAccess.Write);
						fileStream2.SetLength(num4);
						num++;
					}
				}
				try
				{
					File.Delete(path2);
				}
				catch
				{
				}
			}
			Prog(100, "Done!");
			return new Dictionary<string, object>
			{
				["ok"] = true,
				["restored"] = num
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

	internal static byte[] ZlibCompress(byte[] data, int level = 9)
	{
		MemoryStream memoryStream = new MemoryStream();
		CompressionLevel compressionLevel;
		switch (level)
		{
		case 0:
			compressionLevel = CompressionLevel.NoCompression;
			break;
		case 1:
		case 2:
		case 3:
			compressionLevel = CompressionLevel.Fastest;
			break;
		case 9:
			compressionLevel = CompressionLevel.SmallestSize;
			break;
		default:
			compressionLevel = CompressionLevel.Optimal;
			break;
		}
		CompressionLevel compressionLevel2 = compressionLevel;
		using (ZLibStream zLibStream = new ZLibStream(memoryStream, compressionLevel2, leaveOpen: true))
		{
			zLibStream.Write(data, 0, data.Length);
		}
		return memoryStream.ToArray();
	}

	internal static byte[] ZlibDecompress(byte[] data, int offset, int length)
	{
		using MemoryStream stream = new MemoryStream(data, offset, length);
		using ZLibStream zLibStream = new ZLibStream(stream, CompressionMode.Decompress);
		using MemoryStream memoryStream = new MemoryStream();
		zLibStream.CopyTo(memoryStream);
		return memoryStream.ToArray();
	}

	private static int IndexOf(byte[] haystack, byte[] needle, int start, int end = -1)
	{
		if (end < 0)
		{
			end = haystack.Length;
		}
		int num = end - needle.Length;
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

	private static void WriteU32(byte[] buf, int off, uint val)
	{
		BitConverter.GetBytes(val).CopyTo(buf, off);
	}

	private static void WriteU32(byte[] buf, int off, int val)
	{
		BitConverter.GetBytes(val).CopyTo(buf, off);
	}

	private static byte[] Concat(byte[] a, byte[] b)
	{
		byte[] array = new byte[a.Length + b.Length];
		a.CopyTo(array, 0);
		b.CopyTo(array, a.Length);
		return array;
	}

	private static byte[] Concat(IEnumerable<byte[]> arrays)
	{
		List<byte[]> list = arrays.ToList();
		byte[] array = new byte[list.Sum((byte[] a) => a.Length)];
		int num = 0;
		foreach (byte[] item in list)
		{
			item.CopyTo(array, num);
			num += item.Length;
		}
		return array;
	}
}
