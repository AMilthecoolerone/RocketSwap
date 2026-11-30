namespace RocketSwap.Textures;

using System.Text.Json.Nodes;

public static class GamePaths
{
    public static string? CookedPcConsole { get; set; }

    public static void SaveEchoBytes(byte[] patchedBytes, string backupPath)
    {
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(backupPath)!);
            File.WriteAllBytes(backupPath + ".patched", patchedBytes);
        }
        catch { }
    }
}

internal static class EmbeddedFiles
{
    public static string? ReadAllText(string relative)
    {
        string path = Path.Combine(AppContext.BaseDirectory,
            relative.Replace('/', Path.DirectorySeparatorChar));
        return File.Exists(path) ? File.ReadAllText(path) : null;
    }
}

internal static class CatalogManager
{
    private static JsonObject Load(string name)
    {
        string path = Path.Combine(AppContext.BaseDirectory, "assets", name);
        return JsonNode.Parse(File.ReadAllText(path))?.AsObject() ?? new JsonObject();
    }

    public static JsonObject LoadSkinsCatalog() => Load("skins_catalog.json");
    public static JsonObject LoadBodiesCatalog() => Load("bodies_catalog.json");
}
