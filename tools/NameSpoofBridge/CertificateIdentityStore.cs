using System;
using System.IO;
using System.Security.Cryptography;
using Rocket_Swap.LocalProxy;

namespace Rocket_Swap;

internal static class CertificateIdentityStore
{
    // Startup only, while the name-proxy session lease is held. Without the
    // ownership marker this identity must never be loaded or granted trust.
    // Preserve its encrypted bytes and let normal startup create a new owned
    // identity instead. Cleanup continues to use the strict Load guard below.
    internal static bool PrepareForStartup(string path, string marker)
    {
        if (!File.Exists(path) || File.Exists(marker)) return false;
        string recovery = Path.Combine(Path.GetDirectoryName(Path.GetFullPath(path))!, "Recovery");
        Directory.CreateDirectory(recovery);
        string backup = Path.Combine(recovery, "orphaned-root-identity-" +
            DateTime.UtcNow.ToString("yyyyMMdd-HHmmss") + "-" + Guid.NewGuid().ToString("N") + ".dpapi");
        File.Move(path, backup, overwrite: false);
        return true;
    }

    internal static void Load(string path, string marker) =>
        Load(path, marker, CertificateAuthority.Shared);

    internal static void Load(string path, string marker, CertificateAuthority authority)
    {
        if (!File.Exists(path)) return;
        if (!File.Exists(marker)) throw new InvalidOperationException("The saved certificate has no ownership marker.");
        string expectedThumbprint = File.ReadAllText(marker).Trim();
        byte[] decoded = ProtectedData.Unprotect(File.ReadAllBytes(path), null, DataProtectionScope.CurrentUser);
        try
        {
            using var root = authority.LoadRootFromPkcs12(decoded, expectedThumbprint);
            if (!root.Thumbprint.Equals(expectedThumbprint, StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException("The saved certificate does not match RocketSwap's ownership marker.");
        }
        finally { CryptographicOperations.ZeroMemory(decoded); }
    }

    internal static void Save(string path)
    {
        if (!CertificateAuthority.Shared.HasRoot) return;
        byte[] plain = CertificateAuthority.Shared.ExportRootToPkcs12();
        try
        {
            byte[] encrypted = ProtectedData.Protect(plain, null, DataProtectionScope.CurrentUser);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            string temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
            try { File.WriteAllBytes(temporary, encrypted); File.Move(temporary, path, overwrite: true); }
            finally { if (File.Exists(temporary)) File.Delete(temporary); }
        }
        finally { CryptographicOperations.ZeroMemory(plain); }
    }

    internal static void Save(string path, CertificateAuthority authority)
    {
        if (!authority.HasRoot) return;
        byte[] plain = authority.ExportRootToPkcs12();
        try
        {
            byte[] encrypted = ProtectedData.Protect(plain, null, DataProtectionScope.CurrentUser);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            string temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
            try { File.WriteAllBytes(temporary, encrypted); File.Move(temporary, path, overwrite: true); }
            finally { if (File.Exists(temporary)) File.Delete(temporary); }
        }
        finally { CryptographicOperations.ZeroMemory(plain); }
    }
}
