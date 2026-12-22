using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Security.Cryptography;

namespace Rocket_Swap;

// Remembers replaced root certificates until Windows no longer trusts them, so
// a failed removal is tried again instead of being forgotten.
internal static class RetiredCertificates
{
    internal delegate bool RemoveTrustedRoot(string thumbprint, out string error);

    // Recorded before anything else changes: once the new root has overwritten
    // the ownership marker, nothing else identifies the old one.
    internal static bool Retire(string path, string identityPath, string thumbprint, RemoveTrustedRoot remove)
    {
        Save(path, Read(path).Append(thumbprint));
        // The new marker is written before the new identity. Without the old
        // identity, stopping between the two leaves a state startup can recover.
        File.Delete(identityPath);
        return RemoveTrust(path, remove);
    }

    // True when no replaced certificate is still trusted.
    internal static bool RemoveTrust(string path, RemoveTrustedRoot remove)
    {
        try
        {
            if (!File.Exists(path)) return true;
            string[] remaining = Read(path).Where(thumbprint => !remove(thumbprint, out _)).ToArray();
            Save(path, remaining);
            return remaining.Length == 0;
        }
        catch (IOException) { return false; }
        catch (UnauthorizedAccessException) { return false; }
        catch (CryptographicException) { return false; } // The certificate store could not be read.
    }

    internal static string[] Read(string path) => !File.Exists(path)
        ? Array.Empty<string>()
        : File.ReadAllLines(path).Select(line => line.Trim())
            .Where(line => line.Length == 40 && line.All(char.IsAsciiHexDigit)).ToArray();

    private static void Save(string path, IEnumerable<string> thumbprints)
    {
        string[] lines = thumbprints.Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
        if (lines.Length == 0) { File.Delete(path); return; }
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        string temporary = path + ".tmp";
        File.WriteAllLines(temporary, lines);
        File.Move(temporary, path, overwrite: true);
    }
}
