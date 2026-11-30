using System.Drawing;
using System.Drawing.Imaging;

namespace RocketSwap.Textures;

// Interpret pack artwork once, then use stock body materials with SkinID 0.
// Never import a named decal's shader graph or require a real inventory decal.
internal static class BodyDecalPolicy
{
    static string Key(string value) => new(value.Where(char.IsLetterOrDigit).Select(char.ToLowerInvariant).ToArray());

    internal static DecalPatcher.DecalZipEntry Normalize(DecalPatcher.DecalZipEntry source, int bodyId)
    {
        if (bodyId < 0) throw new InvalidDataException("Choose a car body for this decal before applying it.");
        var fields = source.Fields.GroupBy(p => Key(p.Key)).ToDictionary(g => g.Key, g => g.First().Value);
        byte[]? artwork = null;
        foreach (string candidate in new[] { "diffuse", "bodydiffuse", "basecolor", "1diffuseskin", "diffuseskin", "skin" })
            if (fields.TryGetValue(candidate, out artwork)) break;
        if (artwork is null) throw new InvalidDataException("This pack has no body artwork image. Import a pack with Body Diffuse or Skin artwork.");
        var normalized = new DecalPatcher.DecalZipEntry {
            PackName = source.PackName, ManifestKey = source.ManifestKey,
            BodyId = bodyId, SkinId = 0, BodyTextureMode = true, OpaqueArtwork = true
        };
        normalized.Fields["diffuse"] = artwork;
        normalized.FieldLabels["diffuse"] = "Body.Diffuse";
        foreach (string candidate in new[] { "chassisdiffuse", "chassisbasecolor", "chassis" })
            if (fields.TryGetValue(candidate, out byte[]? chassis)) {
                normalized.Fields["chassisdiffuse"] = chassis;
                normalized.FieldLabels["chassisdiffuse"] = "Chassis.Diffuse";
                break;
            }
        return normalized;
    }

    internal static byte[] NeutralSkin()
    {
        using var bitmap = new Bitmap(1, 1, PixelFormat.Format32bppArgb);
        bitmap.SetPixel(0, 0, Color.Black);
        using var stream = new MemoryStream();
        bitmap.Save(stream, ImageFormat.Png);
        return stream.ToArray();
    }
}
