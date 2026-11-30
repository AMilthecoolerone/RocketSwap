using System;
using System.IO;
using System.Security.Cryptography;
using Fiddler;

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

    internal static void Load(string path, string marker)
    {
        if (!File.Exists(path)) return;
        if (!File.Exists(marker)) throw new InvalidOperationException("The saved certificate has no ownership marker.");
        CertMaker.EnsureReady();
        if (CertMaker.oCertProvider is not BCCertMaker.BCCertMaker provider)
            throw new InvalidOperationException("The saved certificate provider is unavailable.");
        byte[] decoded = ProtectedData.Unprotect(File.ReadAllBytes(path), null, DataProtectionScope.CurrentUser);
        try
        {
            using var input = new MemoryStream(decoded, writable: false);
            provider.ReadRootCertificateAndPrivateKeyFromStream(input, string.Empty);
            using var root = provider.GetRootCertificate();
            if (root == null || !root.Thumbprint.Equals(File.ReadAllText(marker).Trim(), StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException("The saved certificate does not match RocketSwap's ownership marker.");
        }
        finally { CryptographicOperations.ZeroMemory(decoded); }
    }

    internal static void Save(string path)
    {
        CertMaker.EnsureReady();
        if (CertMaker.oCertProvider is not BCCertMaker.BCCertMaker provider) return;
        using var stream = new MemoryStream();
        provider.WriteRootCertificateAndPrivateKeyToStream(stream, string.Empty);
        byte[] plain = stream.ToArray();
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
