using System.Security.Cryptography.X509Certificates;

namespace Rocket_Swap;

internal static class CertificateTrust
{
    // Fiddler's built-in query matches the issuer name. After saving/reloading
    // an identity, an unrelated old Fiddler root is not approval for this key.
    internal static bool ContainsIdentity(IEnumerable<X509Certificate2> certificates,string thumbprint) =>
        certificates.Any(c=>c.Thumbprint.Equals(thumbprint,StringComparison.OrdinalIgnoreCase));

    internal static bool IsTrusted(string thumbprint)
    {
        foreach(var location in new[]{StoreLocation.CurrentUser,StoreLocation.LocalMachine}) {
            using var store=new X509Store(StoreName.Root,location);
            store.Open(OpenFlags.ReadOnly|OpenFlags.OpenExistingOnly);
            if(ContainsIdentity(store.Certificates.Cast<X509Certificate2>(),thumbprint)) return true;
        }
        return false;
    }
}
