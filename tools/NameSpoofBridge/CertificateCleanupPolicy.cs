using System;
using System.IO;
using System.Text.Json;

namespace Rocket_Swap;

internal static class CertificateCleanupPolicy
{
    internal static bool ShouldRemoveOwnedRoot() => ReadRemovalPreference(Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
        "RocketSwapRS", "preferences.json"));

    // Read at cleanup, so changes also apply to a helper already running.
    internal static bool ReadRemovalPreference(string path)
    {
        try
        {
            using var input = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            using var document = JsonDocument.Parse(input);
            if (!document.RootElement.TryGetProperty("automaticCertificateRemoval", out var value))
                return false; // Existing installations and first launch keep trust.
            return value.ValueKind switch
            {
                JsonValueKind.True => true,
                JsonValueKind.False => false,
                _ => true // Unreadable/invalid settings retain the old cleanup behavior.
            };
        }
        catch (FileNotFoundException) { return false; }
        catch (DirectoryNotFoundException) { return false; }
        catch { return true; }
    }
}
