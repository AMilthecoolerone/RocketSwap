using System.Security.Cryptography;
using System.Text.Json;

// Puts back the start-screen pictures RocketSwap branded for one game session.
internal static class IntroBrandingRecovery
{
    private static string HashFile(string path)
    {
        using FileStream stream = File.OpenRead(path);
        return Convert.ToHexString(SHA256.HashData(stream));
    }

    private static bool IsConfirmedMissing(string file)
    {
        var cache = Directory.GetParent(file);
        if (cache is null || !cache.Name.Equals("WebCache", StringComparison.OrdinalIgnoreCase) ||
            !string.Equals(cache.Parent?.Name, "Cache", StringComparison.OrdinalIgnoreCase))
            return false;
        try {
            var attributes = File.GetAttributes(cache.FullName);
            if ((attributes & (FileAttributes.Directory | FileAttributes.ReparsePoint)) != FileAttributes.Directory)
                return false;
        } catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { return false; }
        try { File.GetAttributes(file); return false; }
        catch (FileNotFoundException) { return true; }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { return false; }
    }

    internal static void Restore(string root)
    {
        string marker = Path.Combine(root, "installed.json");
        if (!File.Exists(marker)) return;
        using JsonDocument document = JsonDocument.Parse(File.ReadAllText(marker));
        string webCache = document.RootElement.GetProperty("webCache").GetString() ?? "";
        foreach (JsonElement entry in document.RootElement.GetProperty("files").EnumerateArray())
        {
            string name = entry.GetProperty("name").GetString() ?? "";
            if (string.IsNullOrWhiteSpace(name) || name != Path.GetFileName(name))
                throw new InvalidDataException("The intro-branding recovery journal contains an unsafe name.");
            string live = Path.Combine(webCache, name);
            string backup = Path.Combine(root, "TransactionOriginal", name);
            string originalHash = entry.GetProperty("originalSha256").GetString() ?? "";
            string installedHash = entry.GetProperty("installedSha256").GetString() ?? "";
            string liveHash = File.Exists(live) ? HashFile(live) : "";
            if (liveHash.Equals(originalHash, StringComparison.OrdinalIgnoreCase)) continue;
            if (liveHash.Length == 0 && IsConfirmedMissing(live)) continue;
            // The game also downloads newer pictures over branded ones. That file is
            // the game's own and the branding is already gone, so leave it alone.
            if (liveHash.Length != 0 && !liveHash.Equals(installedHash, StringComparison.OrdinalIgnoreCase)) continue;
            if (liveHash.Length == 0 || !File.Exists(backup) ||
                !HashFile(backup).Equals(originalHash, StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("A Rocket League start-screen file or its backup could not be read; recovery was preserved.");
            string stage = live + ".rocketswap-intro-restore";
            File.Copy(backup, stage, overwrite: true);
            if (!HashFile(stage).Equals(originalHash, StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("The staged start-screen recovery file failed verification.");
            File.Move(stage, live, overwrite: true);
        }
        File.Delete(marker);
        string transaction = Path.Combine(root, "TransactionOriginal");
        if (Directory.Exists(transaction)) Directory.Delete(transaction, recursive: true);
    }
}
