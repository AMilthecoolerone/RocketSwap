using System;
using System.Collections.Concurrent;
using System.Formats.Asn1;
using System.Linq;
using System.Net;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;

namespace Rocket_Swap.LocalProxy;

internal sealed class CertificateAuthority : IDisposable
{
    private const string DefaultRootSubject = "CN=RocketSwap Local Root CA, O=RocketSwap";
    private const string ServerAuthOid = "1.3.6.1.5.5.7.3.1";
    internal const string NameConstraintsOid = "2.5.29.30";
    internal const int RootLifetimeDays = 90;
    internal const int RootRenewalMarginDays = 7;
    private static readonly string[] PermittedDnsSubtrees =
    {
        "epicgames.com",
        "epicgames.dev"
    };
    private static readonly byte[] ExpectedNameConstraintsValue = BuildNameConstraintsDer();

    internal static CertificateAuthority Shared { get; } = new CertificateAuthority();

    private readonly object rootLock = new object();
    private readonly ConcurrentDictionary<string, X509Certificate2> leafCache = new(StringComparer.OrdinalIgnoreCase);
    private X509Certificate2? rootCertificate;

    internal bool HasRoot
    {
        get
        {
            lock (rootLock)
                return rootCertificate != null;
        }
    }

    internal X509Certificate2? GetRootCertificateCopy()
    {
        lock (rootLock)
        {
            if (rootCertificate == null)
                return null;
            return X509CertificateLoader.LoadCertificate(rootCertificate.RawData);
        }
    }

    internal X509Certificate2? GetRootCertificateWithPrivateKeyCopy()
    {
        lock (rootLock)
        {
            if (rootCertificate == null)
                return null;
            byte[] pkcs12 = rootCertificate.Export(X509ContentType.Pkcs12, string.Empty);
            try
            {
                return X509CertificateLoader.LoadPkcs12(
                    pkcs12,
                    string.Empty,
                    X509KeyStorageFlags.Exportable | X509KeyStorageFlags.UserKeySet);
            }
            finally
            {
                CryptographicOperations.ZeroMemory(pkcs12);
            }
        }
    }

    internal X509Certificate2 LoadRootFromPkcs12(byte[] pkcs12Bytes, string? expectedThumbprint = null)
    {
        X509Certificate2 loaded = X509CertificateLoader.LoadPkcs12(
            pkcs12Bytes,
            string.Empty,
            X509KeyStorageFlags.Exportable | X509KeyStorageFlags.UserKeySet);

        try
        {
            if (!loaded.HasPrivateKey)
                throw new InvalidOperationException("The saved HTTPS certificate does not include its private key.");
            using RSA? privateKey = loaded.GetRSAPrivateKey();
            if (privateKey == null)
                throw new InvalidOperationException("The saved HTTPS certificate RSA private key could not be opened.");

            if (!string.IsNullOrEmpty(expectedThumbprint)
                && !loaded.Thumbprint.Equals(expectedThumbprint, StringComparison.OrdinalIgnoreCase))
            {
                throw new InvalidOperationException("The saved certificate does not match RocketSwap's ownership marker.");
            }
        }
        catch
        {
            loaded.Dispose();
            throw;
        }

        ReplaceRoot(loaded);
        return X509CertificateLoader.LoadCertificate(loaded.RawData);
    }

    internal byte[] ExportRootToPkcs12()
    {
        lock (rootLock)
        {
            if (rootCertificate == null)
                throw new InvalidOperationException("No HTTPS interception root certificate is loaded.");
            return rootCertificate.Export(X509ContentType.Pkcs12, string.Empty);
        }
    }

    internal X509Certificate2 CreateNewRoot()
    {
        DateTimeOffset now = DateTimeOffset.UtcNow;
        using RSA rootKey = RSA.Create(2048);
        var request = new CertificateRequest(
            DefaultRootSubject,
            rootKey,
            HashAlgorithmName.SHA256,
            RSASignaturePadding.Pkcs1);

        request.CertificateExtensions.Add(new X509BasicConstraintsExtension(
            certificateAuthority: true,
            hasPathLengthConstraint: true,
            pathLengthConstraint: 0,
            critical: true));
        request.CertificateExtensions.Add(new X509KeyUsageExtension(
            X509KeyUsageFlags.KeyCertSign | X509KeyUsageFlags.CrlSign,
            critical: true));
        request.CertificateExtensions.Add(new X509SubjectKeyIdentifierExtension(
            request.PublicKey,
            critical: false));
        request.CertificateExtensions.Add(new X509Extension(
            new Oid(NameConstraintsOid),
            ExpectedNameConstraintsValue,
            critical: true));

        using X509Certificate2 ephemeralRoot = request.CreateSelfSigned(
            now.AddDays(-1),
            now.AddDays(RootLifetimeDays));

        byte[] pkcs12 = ephemeralRoot.Export(X509ContentType.Pkcs12, string.Empty);
        X509Certificate2 persisted;
        try
        {
            persisted = X509CertificateLoader.LoadPkcs12(
                pkcs12,
                string.Empty,
                X509KeyStorageFlags.Exportable | X509KeyStorageFlags.UserKeySet);
        }
        finally
        {
            CryptographicOperations.ZeroMemory(pkcs12);
        }

        ReplaceRoot(persisted);
        return X509CertificateLoader.LoadCertificate(persisted.RawData);
    }

    internal bool TrustRootCertificate()
    {
        byte[] publicCertBytes;
        lock (rootLock)
        {
            if (rootCertificate == null)
                return false;
            publicCertBytes = rootCertificate.Export(X509ContentType.Cert);
        }

        try
        {
            using X509Certificate2 publicCert = X509CertificateLoader.LoadCertificate(publicCertBytes);
            using var store = new X509Store(StoreName.Root, StoreLocation.CurrentUser);
            store.Open(OpenFlags.ReadWrite);
            store.Add(publicCert);
            return true;
        }
        catch (CryptographicException)
        {
            // User declined the Windows root trust prompt or store rejected it.
            return false;
        }
    }

    internal X509Certificate2 GetOrCreateLeafCertificate(string host)
    {
        string normalizedHost = NormalizeHost(host);
        if (string.IsNullOrEmpty(normalizedHost))
            throw new ArgumentException("Host name is required to issue a TLS certificate.", nameof(host));

        if (leafCache.TryGetValue(normalizedHost, out X509Certificate2? cached)
            && cached.NotAfter.ToUniversalTime() > DateTime.UtcNow.AddMinutes(5))
        {
            return cached;
        }

        lock (rootLock)
        {
            if (leafCache.TryGetValue(normalizedHost, out cached)
                && cached.NotAfter.ToUniversalTime() > DateTime.UtcNow.AddMinutes(5))
            {
                return cached;
            }

            if (rootCertificate == null)
                throw new InvalidOperationException("No HTTPS interception root certificate is available to sign leaf certificates.");

            X509Certificate2 leaf = IssueLeafLocked(rootCertificate, normalizedHost);
            if (leafCache.TryRemove(normalizedHost, out X509Certificate2? expired))
                expired.Dispose();
            leafCache[normalizedHost] = leaf;
            return leaf;
        }
    }

    internal void ClearLeafCache()
    {
        lock (rootLock)
        {
            foreach (var entry in leafCache)
                entry.Value.Dispose();
            leafCache.Clear();
        }
    }

    internal void Reset()
    {
        lock (rootLock)
        {
            foreach (var entry in leafCache)
                entry.Value.Dispose();
            leafCache.Clear();
            rootCertificate?.Dispose();
            rootCertificate = null;
        }
    }

    public void Dispose() => Reset();

    private void ReplaceRoot(X509Certificate2 newRoot)
    {
        lock (rootLock)
        {
            foreach (var entry in leafCache)
                entry.Value.Dispose();
            leafCache.Clear();
            rootCertificate?.Dispose();
            rootCertificate = newRoot;
        }
    }

    private static X509Certificate2 IssueLeafLocked(X509Certificate2 issuer, string normalizedHost)
    {
        DateTimeOffset now = DateTimeOffset.UtcNow;
        DateTimeOffset issuerNotBefore = new DateTimeOffset(issuer.NotBefore.ToUniversalTime(), TimeSpan.Zero);
        DateTimeOffset issuerNotAfter = new DateTimeOffset(issuer.NotAfter.ToUniversalTime(), TimeSpan.Zero);

        DateTimeOffset notBefore = now.AddDays(-1);
        if (notBefore < issuerNotBefore)
            notBefore = issuerNotBefore;

        DateTimeOffset notAfter = now.AddMonths(11);
        if (notAfter > issuerNotAfter)
            notAfter = issuerNotAfter;

        if (notAfter <= notBefore)
        {
            notBefore = issuerNotBefore;
            notAfter = issuerNotAfter;
        }

        using RSA leafKey = RSA.Create(2048);
        var request = new CertificateRequest(
            "CN=" + normalizedHost,
            leafKey,
            HashAlgorithmName.SHA256,
            RSASignaturePadding.Pkcs1);

        var san = new SubjectAlternativeNameBuilder();
        if (IPAddress.TryParse(normalizedHost, out IPAddress? ipAddress))
            san.AddIpAddress(ipAddress);
        else
            san.AddDnsName(normalizedHost);
        request.CertificateExtensions.Add(san.Build());

        request.CertificateExtensions.Add(new X509BasicConstraintsExtension(
            certificateAuthority: false,
            hasPathLengthConstraint: false,
            pathLengthConstraint: 0,
            critical: false));
        request.CertificateExtensions.Add(new X509KeyUsageExtension(
            X509KeyUsageFlags.DigitalSignature | X509KeyUsageFlags.KeyEncipherment,
            critical: true));
        request.CertificateExtensions.Add(new X509EnhancedKeyUsageExtension(
            new OidCollection { new Oid(ServerAuthOid) },
            critical: false));
        request.CertificateExtensions.Add(new X509SubjectKeyIdentifierExtension(
            request.PublicKey,
            critical: false));
        request.CertificateExtensions.Add(X509AuthorityKeyIdentifierExtension.CreateFromCertificate(
            issuer,
            includeKeyIdentifier: true,
            includeIssuerAndSerial: false));

        byte[] serial = RandomNumberGenerator.GetBytes(16);
        serial[0] &= 0x7F;
        if (serial[0] == 0)
            serial[0] = 1;

        using X509Certificate2 publicLeaf = request.Create(issuer, notBefore, notAfter, serial);
        using X509Certificate2 inMemoryLeaf = publicLeaf.CopyWithPrivateKey(leafKey);

        // On Windows/.NET 10, CertificateRequest.Create + CopyWithPrivateKey can leave
        // the key purely ephemeral so Schannel rejects it in SslStream. Round-tripping
        // through PKCS#12 into UserKeySet attaches the provider metadata Schannel needs;
        // disposal cleans up the temporary key container.
        string tempPassword = Convert.ToHexString(RandomNumberGenerator.GetBytes(24));
        byte[] pkcs12 = inMemoryLeaf.Export(X509ContentType.Pkcs12, tempPassword);
        try
        {
            X509Certificate2 readyLeaf = X509CertificateLoader.LoadPkcs12(
                pkcs12,
                tempPassword,
                X509KeyStorageFlags.UserKeySet);
            if (!readyLeaf.HasPrivateKey)
            {
                readyLeaf.Dispose();
                throw new InvalidOperationException("The issued leaf TLS certificate did not retain its private key.");
            }
            return readyLeaf;
        }
        finally
        {
            CryptographicOperations.ZeroMemory(pkcs12);
        }
    }

    internal static bool HasExpectedNameConstraints(X509Certificate2 certificate)
    {
        X509Extension? ext = certificate.Extensions[NameConstraintsOid];
        return ext != null
            && ext.Critical
            && ext.RawData.AsSpan().SequenceEqual(ExpectedNameConstraintsValue);
    }

    internal static bool NeedsRotation(X509Certificate2 certificate, DateTimeOffset? utcNow = null)
    {
        DateTimeOffset now = utcNow ?? DateTimeOffset.UtcNow;
        if (!HasExpectedNameConstraints(certificate))
            return true;
        DateTimeOffset notAfter = new DateTimeOffset(certificate.NotAfter.ToUniversalTime(), TimeSpan.Zero);
        return notAfter <= now.AddDays(RootRenewalMarginDays);
    }

    private static byte[] BuildNameConstraintsDer()
    {
        var writer = new AsnWriter(AsnEncodingRules.DER);
        using (writer.PushSequence())
        {
            // permittedSubtrees [0] GeneralSubtrees
            using (writer.PushSequence(new Asn1Tag(TagClass.ContextSpecific, 0, isConstructed: true)))
            {
                foreach (string dns in PermittedDnsSubtrees)
                {
                    using (writer.PushSequence())
                    {
                        // GeneralName dNSName [2] IMPLICIT IA5String
                        writer.WriteCharacterString(
                            UniversalTagNumber.IA5String,
                            dns,
                            new Asn1Tag(TagClass.ContextSpecific, 2, isConstructed: false));
                    }
                }
            }

            // excludedSubtrees [1] GeneralSubtrees — forbid IP literals (0.0.0.0/0 and ::/0)
            using (writer.PushSequence(new Asn1Tag(TagClass.ContextSpecific, 1, isConstructed: true)))
            {
                using (writer.PushSequence())
                {
                    writer.WriteOctetString(new byte[8], new Asn1Tag(TagClass.ContextSpecific, 7, isConstructed: false));
                }
                using (writer.PushSequence())
                {
                    writer.WriteOctetString(new byte[32], new Asn1Tag(TagClass.ContextSpecific, 7, isConstructed: false));
                }
            }
        }
        return writer.Encode();
    }

    private static string NormalizeHost(string host)
    {
        string trimmed = (host ?? string.Empty).Trim().TrimEnd('.');
        if (trimmed.StartsWith("[", StringComparison.Ordinal) && trimmed.EndsWith("]", StringComparison.Ordinal))
            trimmed = trimmed[1..^1];
        return trimmed.ToLowerInvariant();
    }
}
