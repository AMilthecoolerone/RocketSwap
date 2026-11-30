using System.Collections;
using System.Drawing;
using System.Drawing.Imaging;
using System.Reflection;
using BCnEncoder.Shared;

var type = Assembly.Load("RocketSwap.Textures").GetType("RocketSwap.Textures.DecalPatcher")!;
object Call(string name, params object?[] args) => type.GetMethod(name, BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic)!.Invoke(null, args)!;
object Field(object obj, string field) => obj.GetType().GetField(field)!.GetValue(obj)!;
void Check(bool ok, string message) { if (!ok) throw new Exception(message); }
string cooked = args.Length > 0 ? args[0] : @"C:\Program Files\Epic Games\rocketleague\TAGame\CookedPCConsole";
var bytes = File.ReadAllBytes(Path.Combine(cooked, "skin_grain_mono_A_SF.upk"));
var decoded = Call("DecompressUpk", bytes, null);
var raw = (byte[])Field(decoded, "Item1");
var textures = ((IEnumerable)Call("ParseBulkDataSafe", raw, cooked)).Cast<object>().ToArray();
foreach (var name in new[] { "Fennec_Mono_a_Body_Paintable_Mat_BaseColor", "Body_Grain_D", "Chassis_Grain_D" }) {
    var texture = textures.Single(t => (string)Field(t, "ExportName") == name);
    var mips = ((IEnumerable)Field(texture, "Mips")).Cast<object>().ToArray();
    Check(mips.Length == 12, "Inline small mips omitted: " + name);
    Check((int)Field(mips[0], "Width") == 2048 && (int)Field(mips[0], "Height") == 2048, "Wrong full mip dimensions.");
    Check((int)Field(mips[5], "InlineOffset") > 0, "Inline mip not distinguished from cache mip.");
    Check((string)Field(mips[0], "Format") == (name.Contains("BaseColor") ? "A8R8G8B8" : name.Contains("Chassis") ? "DXT1" : "DXT5"), "Guessed wrong compression format.");
}
var artwork = textures.Single(t => (string)Field(t, "ExportName") == "Fennec_Mono_a_Body_Paintable_Mat_BaseColor");
var primary = ((IEnumerable)Field(artwork, "Mips")).Cast<object>().First();
var rectangular = (byte[])raw.Clone();
int dimensionOffset = (int)Field(primary, "Off64Abs") + 8;
BitConverter.GetBytes(1024).CopyTo(rectangular, dimensionOffset);
BitConverter.GetBytes(4096).CopyTo(rectangular, dimensionOffset + 4);
var rectangleTextures = ((IEnumerable)Call("ParseBulkDataSafe", rectangular, cooked)).Cast<object>();
var rectangleArtwork = rectangleTextures.Single(t => (string)Field(t, "ExportName") == "Fennec_Mono_a_Body_Paintable_Mat_BaseColor");
var rectangleMip = ((IEnumerable)Field(rectangleArtwork, "Mips")).Cast<object>().First();
Check((int)Field(rectangleMip, "Width") == 1024 && (int)Field(rectangleMip, "Height") == 4096, "Rectangular mip guessed to be square.");
string hidden = Path.GetFullPath("build/decal-research/hidden-rgb.png");
var image = File.ReadAllBytes(hidden);
var bgra = (byte[])Call("PngToRawBgra", image, 2, 1, false);
Check(bgra.SequenceEqual(new byte[] { 30, 90, 190, 0, 200, 50, 10, 128 }), "Lost RGB channels below zero/partial alpha.");
var opaque = (byte[])Call("PngToRawBgra", image, 2, 1, true);
Check(opaque.SequenceEqual(new byte[] { 30, 90, 190, 255, 200, 50, 10, 255 }), "Full-color carrier changed RGB or retained paint alpha.");
using var clone = (Bitmap)Call("LoadAsArgb", image, 2, 1);
Check(clone.GetPixel(0, 0).R == 190 && clone.GetPixel(0, 0).A == 0, "Image conversion erased a hidden mask channel.");
var bc7 = (byte[])Call("PngToDxt5", image, 4, 4, true, CompressionFormat.Bc7);
Check(bc7.Length == 16, "Wrong BC7 block length.");
var decodedBc7 = new BCnEncoder.Decoder.BcDecoder().DecodeRaw(bc7, 4, 4, CompressionFormat.Bc7);
Check(decodedBc7.All(pixel => pixel.a == 255) && decodedBc7[0].r > 100, "BC7 artwork channels or alpha lost.");
try { Call("LoadAsArgb", new byte[] { 1, 2, 3 }, 2, 1); throw new Exception("Invalid upload silently became a blank texture."); }
catch (TargetInvocationException) { }
Console.WriteLine("PASS: real BGRA/DXT1/DXT5 metadata, all 12 mips, inline/cache distinction, RGB below alpha, opaque carrier, invalid-image rejection.");
