using System;
using System.IO;
using System.Reflection;

namespace RocketSwap.Textures;

[Obfuscation(Exclude = false)]
internal static class UpkHeaderCommon
{
	public readonly record struct Fields(int Ths, int Nc, int No, int Gs, int Ccio, int Depends, int GsPos, int CcioPos);

	private ref struct Cursor(ReadOnlySpan<byte> b)
	{
		private readonly ReadOnlySpan<byte> _b = b;

		public int Pos = 0;

		public int I32()
		{
			int result = BitConverter.ToInt32(_b.Slice(Pos, 4));
			Pos += 4;
			return result;
		}

		public uint U32()
		{
			uint result = BitConverter.ToUInt32(_b.Slice(Pos, 4));
			Pos += 4;
			return result;
		}

		public ushort U16()
		{
			ushort result = BitConverter.ToUInt16(_b.Slice(Pos, 2));
			Pos += 2;
			return result;
		}

		public void Skip(int n)
		{
			Pos += n;
		}

		public void FString()
		{
			int num = I32();
			if (num != 0)
			{
				if (num < 0)
				{
					Skip(-num * 2);
				}
				else
				{
					Skip(num);
				}
			}
		}

		public void TArray(int elemSize)
		{
			Skip(I32() * elemSize);
		}
	}

	public static Fields Read(byte[] raw)
	{
		uint num = BitConverter.ToUInt32(raw, 0);
		if (num != 2653586369u)
		{
			throw new InvalidDataException($"bad UPK magic {num:X8}");
		}
		Cursor cursor = new Cursor(raw);
		cursor.U32();
		cursor.U16();
		cursor.U16();
		int ths = cursor.I32();
		cursor.FString();
		cursor.U32();
		int nc = cursor.I32();
		int no = cursor.I32();
		cursor.I32();
		cursor.I32();
		cursor.I32();
		cursor.I32();
		int depends = cursor.I32();
		cursor.I32();
		cursor.I32();
		cursor.I32();
		cursor.I32();
		cursor.Skip(16);
		cursor.TArray(12);
		cursor.U32();
		cursor.U32();
		cursor.U32();
		cursor.TArray(16);
		cursor.I32();
		int num2 = cursor.I32();
		for (int i = 0; i < num2; i++)
		{
			cursor.FString();
		}
		int num3 = cursor.I32();
		for (int j = 0; j < num3; j++)
		{
			cursor.Skip(20);
			cursor.TArray(4);
		}
		int pos = cursor.Pos;
		int gs = cursor.I32();
		int pos2 = cursor.Pos;
		int ccio = cursor.I32();
		cursor.I32();
		return new Fields(ths, nc, no, gs, ccio, depends, pos, pos2);
	}

	public static int DetectChunkStride(byte[] decHdr, int ccio, int count)
	{
		if (count < 2)
		{
			return 24;
		}
		int num = ccio + 4;
		long num2 = BitConverter.ToInt64(decHdr, num);
		int num3 = BitConverter.ToInt32(decHdr, num + 8);
		long num4 = num2 + num3;
		if (num + 36 + 8 <= decHdr.Length && BitConverter.ToInt64(decHdr, num + 36) == num4)
		{
			return 36;
		}
		return 24;
	}
}
