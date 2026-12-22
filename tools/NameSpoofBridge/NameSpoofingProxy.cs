using System;
using System.Diagnostics;
using System.IO;
using System.Collections.Generic;
using System.Linq;
using System.Security.Cryptography.X509Certificates;
using System.Threading;
using Rocket_Swap.LocalProxy;

namespace Rocket_Swap
{
    internal static class NameSpoofingProxy
    {
        internal const int ProxyPort = 8866;

        private static readonly object LifecycleLock = new object();
        private static readonly object LogLock = new object();
        private static readonly bool DiagnosticLoggingEnabled = false;
        private static readonly string DataDirectory = Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
            "RocketSwapRS",
            "NameSpoofing");
        private static readonly string ResponseFile = Path.Combine(DataDirectory, "DynamicResponse.json");
        private static readonly string SnapshotFile = Path.Combine(DataDirectory, "rs-proxy-snapshot.json");
        private static readonly string OwnedCertificateMarkerFile = Path.Combine(
            DataDirectory,
            "created-root.thumbprint");
        private static readonly string TrustCertificateMarkerFile = Path.Combine(
            DataDirectory,
            "trusted-root.thumbprint");
        private static readonly string RetiredCertificatesFile = Path.Combine(
            DataDirectory,
            "retired-roots.thumbprints");
        private static string? epicAccountId;
        private static string? spoofName;
        private static string? armedEpicAccountId;
        private static string? armedSpoofName;
        private static IReadOnlyList<FakeFriendEntry> fakeFriends = Array.Empty<FakeFriendEntry>();
        private static IReadOnlyList<FakeFriendEntry> armedFakeFriends = Array.Empty<FakeFriendEntry>();
        private static ProxyServer? proxyServer;
        private static bool started;

        internal static bool IsStarted
        {
            get
            {
                lock (LifecycleLock)
                {
                    return started || (proxyServer?.IsRunning ?? false);
                }
            }
        }

        internal static bool IsArmed
        {
            get
            {
                lock (LifecycleLock)
                {
                    return (!string.IsNullOrEmpty(armedEpicAccountId)
                            && !string.IsNullOrEmpty(armedSpoofName))
                        || armedFakeFriends.Count > 0;
                }
            }
        }

        internal static bool HasPendingCleanup
        {
            get
            {
                lock (LifecycleLock)
                {
                    if (started
                        || File.Exists(ResponseFile)
                        || File.Exists(OwnedCertificateMarkerFile)
                        || File.Exists(TrustCertificateMarkerFile)
                        || File.Exists(RetiredCertificatesFile))
                    {
                        return true;
                    }

                    return proxyServer?.IsRunning ?? false;
                }
            }
        }

        internal static void Arm(string? accountId, string? requestedSpoofName,
                                 IReadOnlyList<FakeFriendEntry> requestedFakeFriends)
        {
            string? normalizedAccountId = null;
            string? normalizedSpoofName = null;
            bool hasIdentity = !string.IsNullOrWhiteSpace(accountId) ||
                               !string.IsNullOrWhiteSpace(requestedSpoofName);
            if (hasIdentity && !NameSpoofingInput.TryNormalize(
                accountId ?? string.Empty,
                requestedSpoofName ?? string.Empty,
                out normalizedAccountId,
                out normalizedSpoofName,
                out string error))
            {
                throw new ArgumentException(error);
            }

            if (!hasIdentity && requestedFakeFriends.Count == 0)
                throw new ArgumentException("No local Epic display changes are enabled.");

            lock (LifecycleLock)
            {
                if (started || (proxyServer?.IsRunning ?? false))
                    throw new InvalidOperationException("Name Spoofing cannot be changed while its launch proxy is active.");

                armedEpicAccountId = normalizedAccountId;
                armedSpoofName = normalizedSpoofName;
                armedFakeFriends = requestedFakeFriends.ToArray();
            }
        }

        internal static bool StartArmedForLauncher()
        {
            string? accountId;
            string? requestedSpoofName;
            IReadOnlyList<FakeFriendEntry> requestedFakeFriends;
            lock (LifecycleLock)
            {
                accountId = armedEpicAccountId;
                requestedSpoofName = armedSpoofName;
                requestedFakeFriends = armedFakeFriends;
            }

            if ((string.IsNullOrEmpty(accountId) || string.IsNullOrEmpty(requestedSpoofName)) &&
                requestedFakeFriends.Count == 0)
                return false;

            StartCore(accountId, requestedSpoofName, requestedFakeFriends);
            return true;
        }

        internal static void UpdateLiveIdentity(string? accountId, string? requestedSpoofName)
        {
            if (string.IsNullOrWhiteSpace(accountId) || string.IsNullOrWhiteSpace(requestedSpoofName))
            {
                Volatile.Write(ref spoofName, null);
                DiagnosticLog("[LIVE] Cleared live spoofed display name.");
                return;
            }
            if (!NameSpoofingInput.TryNormalize(
                accountId,
                requestedSpoofName,
                out string normalizedAccountId,
                out string normalizedSpoofName,
                out _))
            {
                return;
            }
            Volatile.Write(ref epicAccountId, normalizedAccountId);
            Volatile.Write(ref spoofName, normalizedSpoofName);
            DiagnosticLog("[LIVE] Updated live spoofed display name.");
        }

        internal static void Disarm()
        {
            Exception cleanupFailure = null;
            try
            {
                if (HasPendingCleanup)
                    Stop();
            }
            catch (Exception ex)
            {
                cleanupFailure = ex;
            }
            finally
            {
                lock (LifecycleLock)
                {
                    armedEpicAccountId = null;
                    armedSpoofName = null;
                    armedFakeFriends = Array.Empty<FakeFriendEntry>();
                }
            }

            if (cleanupFailure != null)
                throw cleanupFailure;
        }

        internal static void DisarmSilently()
        {
            try
            {
                Disarm();
            }
            catch (Exception ex)
            {
                DiagnosticLog("Cleanup error: " + ex.Message);
            }
        }

        private static void StartCore(string? accountId, string? requestedSpoofName,
                                      IReadOnlyList<FakeFriendEntry> requestedFakeFriends)
        {
            lock (LifecycleLock)
            {
                if (started || (proxyServer?.IsRunning ?? false))
                    throw new InvalidOperationException("Rocket Swap's Name Spoofing proxy is already running.");

                Directory.CreateDirectory(DataDirectory);
                // Remove response files left by older builds. Replacing an entire
                // account response loses other players and authentic account flags.
                TryDeleteResponseFile();
                Volatile.Write(ref epicAccountId, accountId);
                Volatile.Write(ref spoofName, requestedSpoofName);
                Volatile.Write(ref fakeFriends, requestedFakeFriends.ToArray());

                try
                {
                    EnsureRootCertificate();

                    UpstreamProxyConfig upstream = UpstreamProxyConfig.CaptureFromSnapshotOrRegistry(
                        SnapshotFile,
                        ProxyPort);
                    var server = new ProxyServer(CertificateAuthority.Shared, upstream)
                    {
                        BeforeRequest = HandleBeforeRequest,
                        BeforeResponse = HandleBeforeResponse,
                        DiagnosticLog = DiagnosticLog
                    };
                    server.Start(ProxyPort);
                    proxyServer = server;
                    started = true;
                    DiagnosticLog("Proxy started on port " + ProxyPort + ".");
                }
                catch
                {
                    TryShutdownAfterFailedStart();
                    Volatile.Write(ref epicAccountId, null);
                    Volatile.Write(ref spoofName, null);
                    Volatile.Write(ref fakeFriends, Array.Empty<FakeFriendEntry>());
                    TryDeleteResponseFile();

                    // Startup can fail after the certificate has been created
                    // and trusted but before the listener reports itself as started.
                    // Restore that trust state here so a failed launch cannot
                    // leave an interception root enabled indefinitely.
                    if (!TryRestoreCertificateState(out string certificateError))
                        DiagnosticLog("Failed-start certificate cleanup error: " + certificateError);

                    throw;
                }
            }
        }

        internal static void AttachHandlers(ProxyServer server)
        {
            server.BeforeRequest = HandleBeforeRequest;
            server.BeforeResponse = HandleBeforeResponse;
            server.DiagnosticLog = DiagnosticLog;
        }

        internal static void ConfigureRulesForTest(
            string? accountId,
            string? requestedSpoofName,
            IReadOnlyList<FakeFriendEntry>? requestedFakeFriends)
        {
            Volatile.Write(ref epicAccountId, accountId);
            Volatile.Write(ref spoofName, requestedSpoofName);
            Volatile.Write(ref fakeFriends, requestedFakeFriends?.ToArray() ?? Array.Empty<FakeFriendEntry>());
        }

        internal static void Stop()
        {
            Exception? shutdownFailure = null;
            string? certificateFailure = null;

            lock (LifecycleLock)
            {
                try
                {
                    if (proxyServer != null)
                    {
                        proxyServer.Stop();
                        proxyServer.Dispose();
                        proxyServer = null;
                    }
                }
                catch (Exception ex)
                {
                    shutdownFailure = ex;
                }
                finally
                {
                    started = false;
                    Volatile.Write(ref epicAccountId, null);
                    Volatile.Write(ref spoofName, null);
                    Volatile.Write(ref fakeFriends, Array.Empty<FakeFriendEntry>());
                    TryDeleteResponseFile();
                    CertificateAuthority.Shared.ClearLeafCache();
                }

                bool proxyStillRunning = proxyServer?.IsRunning ?? (shutdownFailure != null);

                if (!proxyStillRunning
                    && !TryRestoreCertificateState(out certificateFailure))
                {
                    DiagnosticLog(certificateFailure);
                }
            }

            if (shutdownFailure != null && certificateFailure != null)
            {
                throw new AggregateException(
                    "The local proxy and certificate cleanup both failed.",
                    shutdownFailure,
                    new InvalidOperationException(certificateFailure));
            }

            if (shutdownFailure != null)
            {
                throw new InvalidOperationException(
                    "Failed to stop the local proxy and restore the previous Windows proxy settings.",
                    shutdownFailure);
            }

            if (certificateFailure != null)
                throw new InvalidOperationException(certificateFailure);
        }

        internal static void StopSilently()
        {
            if (!HasPendingCleanup)
                return;

            try
            {
                Stop();
            }
            catch (Exception ex)
            {
                DiagnosticLog("Cleanup error: " + ex.Message);
            }
        }

        private static void EnsureRootCertificate()
        {
            bool createdByRocketSwap = false;
            bool shouldRestoreAddedTrust = false;

            try
            {
                string identityPath = Path.Combine(DataDirectory, "root-identity.dpapi");
                if (CertificateIdentityStore.PrepareForStartup(identityPath, OwnedCertificateMarkerFile))
                    DiagnosticLog("An incomplete saved certificate identity was preserved; creating a new owned identity.");
                CertificateIdentityStore.Load(identityPath, OwnedCertificateMarkerFile);
                if (CertificateAuthority.Shared.HasRoot)
                {
                    if (!TryMarkerMatchesCurrentRoot(
                        OwnedCertificateMarkerFile,
                        out bool ownsExistingCertificate,
                        out string markerError))
                    {
                        throw new InvalidOperationException(markerError);
                    }

                    if (!ownsExistingCertificate)
                    {
                        throw new InvalidOperationException(
                            "A pre-existing HTTPS root certificate was found, but Rocket Swap cannot prove it created that certificate. " +
                            "For safety, Name Spoofing will not reuse or alter it. Remove it with the software that created it before trying again.");
                    }

                    createdByRocketSwap = true;

                    // Rotate legacy unconstrained 10-year roots or roots nearing expiry
                    // to a fresh 90-day Epic-only Name-Constrained root.
                    using var existingRoot = CertificateAuthority.Shared.GetRootCertificateCopy();
                    if (existingRoot == null || CertificateAuthority.NeedsRotation(existingRoot))
                    {
                        DiagnosticLog("Rotating saved root certificate to a fresh 90-day Epic-constrained root.");
                        if (existingRoot != null
                            && !RetiredCertificates.Retire(
                                RetiredCertificatesFile, identityPath, existingRoot.Thumbprint, TryRemoveTrustedRootSilently))
                            DiagnosticLog("The replaced root certificate is still trusted; cleanup will try again.");
                        using var rotatedRoot = CertificateAuthority.Shared.CreateNewRoot();
                        if (rotatedRoot == null)
                            throw new InvalidOperationException("The HTTPS interception certificate could not be rotated.");
                        MarkCurrentRootCertificate(OwnedCertificateMarkerFile);
                    }
                }
                else
                {
                    using var createdRoot = CertificateAuthority.Shared.CreateNewRoot();
                    if (createdRoot == null)
                        throw new InvalidOperationException("The HTTPS interception certificate could not be created.");

                    createdByRocketSwap = true;
                    MarkCurrentRootCertificate(OwnedCertificateMarkerFile);
                }

                // Save before showing Windows approval, including the signing key.
                // Only this Windows user can decrypt it on the next launch.
                CertificateIdentityStore.Save(identityPath);
                using var currentRoot = CertificateAuthority.Shared.GetRootCertificateCopy();
                if (currentRoot == null) throw new InvalidOperationException("The saved HTTPS certificate is unavailable.");
                if (!CertificateTrust.IsTrusted(currentRoot.Thumbprint))
                {
                    shouldRestoreAddedTrust = !createdByRocketSwap;

                    if (!CertificateAuthority.Shared.TrustRootCertificate())
                    {
                        throw new InvalidOperationException(
                            "The HTTPS interception certificate was not trusted. The proxy was not started.");
                    }
                    if (!CertificateTrust.IsTrusted(currentRoot.Thumbprint))
                        throw new InvalidOperationException("Windows did not trust RocketSwap's saved HTTPS certificate. The proxy was not started.");

                    if (shouldRestoreAddedTrust)
                        MarkCurrentRootCertificate(TrustCertificateMarkerFile);
                }
            }
            catch
            {
                if (createdByRocketSwap)
                {
                    // StartCore performs marker-scoped, silent trust cleanup
                    // below after the proxy has been shut down. It never calls
                    // any modal certificate-deletion API.
                }
                else if (shouldRestoreAddedTrust)
                {
                    UntrustCurrentRootCertificate(out _);
                    TryDeleteFile(TrustCertificateMarkerFile, "certificate-trust marker");
                }

                throw;
            }
        }

        private static void MarkCurrentRootCertificate(string markerFile)
        {
            using (X509Certificate2? certificate = CertificateAuthority.Shared.GetRootCertificateCopy())
            {
                if (certificate == null || string.IsNullOrWhiteSpace(certificate.Thumbprint))
                    throw new InvalidOperationException("The HTTPS interception certificate has no thumbprint.");

                Directory.CreateDirectory(DataDirectory);
                File.WriteAllText(markerFile, certificate.Thumbprint);
            }
        }

        private static bool TryRestoreCertificateState(out string error)
        {
            error = null!;

            // Independent of the current identity, which may be missing or unreadable.
            if (!RetiredCertificates.RemoveTrust(RetiredCertificatesFile, TryRemoveTrustedRootSilently))
                DiagnosticLog("A replaced root certificate is still trusted; the next cleanup will try again.");

            try
            {
                CertificateIdentityStore.Load(Path.Combine(DataDirectory, "root-identity.dpapi"), OwnedCertificateMarkerFile);
                if (!CertificateAuthority.Shared.HasRoot)
                {
                    TryDeleteCertificateMarkers();
                    return true;
                }
            }
            catch (Exception ex)
            {
                error = "Could not inspect the HTTPS interception certificate during cleanup: " + ex.Message;
                return false;
            }

            if (!TryMarkerMatchesCurrentRoot(
                OwnedCertificateMarkerFile,
                out bool ownsCertificate,
                out error))
            {
                return false;
            }

            if (ownsCertificate)
            {
                // Only a proven RocketSwap-owned root may retain trust. Proxy
                // shutdown/restoration still happens independently of this policy.
                // RocketSwap runs this cleanup when it opens, so a root from before
                // the Epic-only limit goes even if Name Spoofing is never used again.
                using (X509Certificate2? root = CertificateAuthority.Shared.GetRootCertificateCopy())
                {
                    if (root != null && !ShouldRemoveTrust(root, CertificateCleanupPolicy.ShouldRemoveOwnedRoot()))
                        return true;
                }
                // Retain the reusable certificate, removing its trust silently.
                if (!UntrustCurrentRootCertificate(out error))
                    return false;
                return true;
            }

            if (!TryMarkerMatchesCurrentRoot(
                TrustCertificateMarkerFile,
                out bool addedTrust,
                out error))
            {
                return false;
            }

            if (!addedTrust)
                return true;

            if (!UntrustCurrentRootCertificate(out error))
                return false;

            TryDeleteFile(TrustCertificateMarkerFile, "certificate-trust marker");
            return true;
        }

        // The player's setting only keeps a certificate that is still fit to use.
        internal static bool ShouldRemoveTrust(X509Certificate2 root, bool removalRequested) =>
            removalRequested || CertificateAuthority.NeedsRotation(root);

        private static bool TryMarkerMatchesCurrentRoot(
            string markerFile,
            out bool matches,
            out string error)
        {
            matches = false;
            error = null;

            if (!File.Exists(markerFile))
                return true;

            try
            {
                string recordedThumbprint = File.ReadAllText(markerFile).Trim();
                using (X509Certificate2? certificate = CertificateAuthority.Shared.GetRootCertificateCopy())
                {
                    matches = certificate != null
                        && !string.IsNullOrWhiteSpace(certificate.Thumbprint)
                        && certificate.Thumbprint.Equals(
                            recordedThumbprint,
                            StringComparison.OrdinalIgnoreCase);
                    return true;
                }
            }
            catch (Exception ex)
            {
                error = "Could not verify Rocket Swap's certificate marker: " + ex.Message;
                return false;
            }
        }

        private static bool RemoveGeneratedCertificates(out string error)
        {
            // Removing trust is sufficient to make the reusable root inert
            // between launches and can be done silently without blocking the UI.
            return UntrustCurrentRootCertificate(out error);
        }

        private static bool UntrustCurrentRootCertificate(out string error)
        {
            try
            {
                using (X509Certificate2? certificate = CertificateAuthority.Shared.GetRootCertificateCopy())
                {
                    if (certificate == null || string.IsNullOrWhiteSpace(certificate.Thumbprint))
                    {
                        error = "The HTTPS interception certificate could not be identified for trust cleanup.";
                        return false;
                    }

                    return TryRemoveTrustedRootSilently(certificate.Thumbprint, out error);
                }
            }
            catch (Exception ex)
            {
                error = "Rocket Swap could not restore the previous certificate trust state: " + ex.Message;
                return false;
            }
        }

        private static bool TryRemoveTrustedRootSilently(string thumbprint, out string error)
        {
            error = null;
            string normalizedThumbprint = (thumbprint ?? string.Empty)
                .Replace(" ", string.Empty)
                .ToUpperInvariant();
            bool hasHexLetter = false;
            foreach (char character in normalizedThumbprint)
            {
                bool isDecimalDigit = character >= '0' && character <= '9';
                bool isHexLetter = character >= 'A' && character <= 'F';
                if (!isDecimalDigit && !isHexLetter)
                {
                    error = "The HTTPS interception certificate thumbprint was invalid, so automatic cleanup was blocked.";
                    return false;
                }

                hasHexLetter |= isHexLetter;
            }

            if (normalizedThumbprint.Length != 40 || !hasHexLetter)
            {
                error = "The HTTPS interception certificate thumbprint was not an unambiguous SHA-1 identifier, so automatic cleanup was blocked.";
                return false;
            }

            if (!CertificateTrust.IsTrusted(normalizedThumbprint))
                return true;

            string certUtilPath = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.System),
                "certutil.exe");
            if (!File.Exists(certUtilPath))
            {
                error = "Windows certutil.exe was unavailable, so the trusted root could not be removed automatically.";
                return false;
            }

            int userExitCode = RunCertUtilDelete(
                certUtilPath,
                normalizedThumbprint,
                currentUser: true,
                out string userAttemptError);
            if (!CertificateTrust.IsTrusted(normalizedThumbprint))
                return true;

            int machineExitCode = RunCertUtilDelete(
                certUtilPath,
                normalizedThumbprint,
                currentUser: false,
                out string machineAttemptError);
            if (!CertificateTrust.IsTrusted(normalizedThumbprint))
                return true;

            error =
                "Windows kept Rocket Swap's HTTPS interception certificate trusted after silent cleanup. " +
                "Current-user deletion exit code: " + userExitCode +
                (string.IsNullOrWhiteSpace(userAttemptError) ? "." : " (" + userAttemptError + ").") +
                " Machine deletion exit code: " + machineExitCode +
                (string.IsNullOrWhiteSpace(machineAttemptError) ? "." : " (" + machineAttemptError + ").");
            return false;
        }

        private static int RunCertUtilDelete(
            string certUtilPath,
            string thumbprint,
            bool currentUser,
            out string error)
        {
            error = null;
            try
            {
                var startInfo = new ProcessStartInfo
                {
                    FileName = certUtilPath,
                    UseShellExecute = false,
                    CreateNoWindow = true,
                    WindowStyle = ProcessWindowStyle.Hidden
                };
                if (currentUser)
                    startInfo.ArgumentList.Add("-user");

                startInfo.ArgumentList.Add("-Silent");
                startInfo.ArgumentList.Add("-f");
                startInfo.ArgumentList.Add("-delstore");
                startInfo.ArgumentList.Add("Root");
                startInfo.ArgumentList.Add(thumbprint);

                using (Process process = Process.Start(startInfo))
                {
                    if (process == null)
                    {
                        error = "The certificate cleanup process could not be started.";
                        return -1;
                    }

                    if (!process.WaitForExit(10000))
                    {
                        try
                        {
                            process.Kill(entireProcessTree: true);
                        }
                        catch
                        {
                        }

                        error = "The certificate cleanup process timed out.";
                        return -1;
                    }

                    return process.ExitCode;
                }
            }
            catch (Exception ex)
            {
                error = ex.Message;
                return -1;
            }
        }

        private static void HandleBeforeRequest(ProxySession session)
        {
            try
            {
                string host = session.Host ?? string.Empty;
                bool launcherClient = IsEpicGamesLauncherClient(session);
                if (NameSpoofingRules.IsAllowedDecryptHost(host))
                    NameProxyStatus.Transport(session.IsConnect, launcherClient);

                // Ported from the original C# client: Epic Launcher has its own
                // TLS trust store and must never be decrypted with RocketSwap's
                // temporary root. Keep launcher traffic in a byte-for-byte
                // tunnel; only RocketLeague.exe can reach the account rewrite.
                if (launcherClient)
                {
                    session.BypassGateway = true;
                    if (session.IsConnect)
                        session.NoDecrypt = true;
                    if (DiagnosticLoggingEnabled)
                        DiagnosticLog("[BYPASS] Epic Games Launcher " + host + ".");
                    return;
                }

                if (DiagnosticLoggingEnabled && NameSpoofingRules.IsAllowedDecryptHost(host))
                {
                    DiagnosticLog("[REQ] " + NameSpoofingRules.GetSafeRequestDescription(
                        session.Method,
                        session.FullUrl));
                }

                string? accountId = Volatile.Read(ref epicAccountId);
                IReadOnlyList<FakeFriendEntry> activeFakeFriends = Volatile.Read(ref fakeFriends);
                bool nameTarget = !string.IsNullOrEmpty(accountId)
                    && NameSpoofingRules.IsTargetAccountRequest(session.FullUrl, accountId);
                bool fakeFriendsTarget = activeFakeFriends.Count > 0
                    && FakeFriendsRules.IsTargetRequest(session.FullUrl);
                if (nameTarget || fakeFriendsTarget)
                {
                    session.BufferResponse = true;
                    if (nameTarget) NameProxyStatus.Request(session.FullUrl);

                    return;
                }

                if (session.IsConnect
                    && !NameSpoofingRules.IsAllowedDecryptHost(host))
                {
                    session.NoDecrypt = true;
                }
            }
            catch (Exception ex)
            {
                DiagnosticLog("[REQ ERROR] " + ex.Message);
            }
        }

        private static bool IsEpicGamesLauncherClient(ProxySession session)
        {
            if (session == null) return false;
            try
            {
                if (IsEpicLauncherInfrastructureProcess(session.ProcessName ?? string.Empty))
                    return true;
                int? processId = session.ProcessId;
                if (processId is null or <= 0) return false;
                using Process process = Process.GetProcessById(processId.Value);
                return IsEpicLauncherInfrastructureProcess(process.ProcessName);
            }
            catch
            {
                return false;
            }
        }

        private static bool IsEpicLauncherInfrastructureProcess(string processInfo)
        {
            if (string.IsNullOrWhiteSpace(processInfo)) return false;
            return processInfo.IndexOf("EpicGamesLauncher", StringComparison.OrdinalIgnoreCase) >= 0
                || processInfo.IndexOf("EpicWebHelper", StringComparison.OrdinalIgnoreCase) >= 0
                || processInfo.IndexOf("EpicGamesUpdater", StringComparison.OrdinalIgnoreCase) >= 0;
        }

        private static void HandleBeforeResponse(ProxySession session)
        {
            try
            {
                string? accountId = Volatile.Read(ref epicAccountId);
                string? requestedSpoofName = Volatile.Read(ref spoofName);
                IReadOnlyList<FakeFriendEntry> activeFakeFriends = Volatile.Read(ref fakeFriends);

                bool nameTarget = !string.IsNullOrEmpty(accountId)
                    && !string.IsNullOrEmpty(requestedSpoofName)
                    && NameSpoofingRules.IsTargetAccountRequest(session.FullUrl, accountId);
                bool fakeFriendsTarget = activeFakeFriends.Count > 0
                    && FakeFriendsRules.IsTargetRequest(session.FullUrl);
                if (!nameTarget && !fakeFriendsTarget)
                {
                    return;
                }

                // Errors and authentication responses must pass through unchanged.
                if (session.ResponseCode < 200 || session.ResponseCode >= 300)
                {
                    if (nameTarget) NameProxyStatus.Response(session.ResponseCode, false);
                    return;
                }

                string contentType = session.GetResponseHeader("Content-Type");
                if (contentType.Length != 0
                    && contentType.IndexOf("json", StringComparison.OrdinalIgnoreCase) < 0)
                {
                    if (nameTarget) NameProxyStatus.Response(session.ResponseCode, false);
                    return;
                }

                string body = session.GetDecodedResponseBodyAsString();
                bool changed = false;

                if (nameTarget && NameSpoofingRules.TryRewriteDisplayName(
                    body,
                    accountId!,
                    requestedSpoofName!,
                    out string updatedBody))
                {
                    body = updatedBody;
                    changed = true;
                    DiagnosticLog("[RESP] Rewrote the selected account display name.");
                }
                if (nameTarget) NameProxyStatus.Response(session.ResponseCode, changed);
                if (fakeFriendsTarget && FakeFriendsRules.TryRewrite(
                    session.FullUrl, body, activeFakeFriends, out string fakeFriendsBody))
                {
                    body = fakeFriendsBody;
                    changed = true;
                    DiagnosticLog("[RESP] Added local fake-friend display entries.");
                }
                if (changed) session.SetRewrittenResponseBody(body);
            }
            catch (Exception ex)
            {
                DiagnosticLog("[RESP ERROR] " + ex.Message);
            }
        }

        private static void TryShutdownAfterFailedStart()
        {
            try
            {
                if (proxyServer != null)
                {
                    proxyServer.Stop();
                    proxyServer.Dispose();
                    proxyServer = null;
                }
            }
            catch (Exception ex)
            {
                DiagnosticLog("Failed-start cleanup error: " + ex.Message);
            }
            finally
            {
                started = false;
                CertificateAuthority.Shared.ClearLeafCache();
            }
        }

        private static void TryDeleteResponseFile()
        {
            TryDeleteFile(ResponseFile, "response file");
        }

        private static void TryDeleteCertificateMarkers()
        {
            TryDeleteFile(OwnedCertificateMarkerFile, "created-certificate marker");
            TryDeleteFile(TrustCertificateMarkerFile, "certificate-trust marker");
        }

        private static void TryDeleteFile(string path, string description)
        {
            try
            {
                if (File.Exists(path))
                    File.Delete(path);
            }
            catch (Exception ex)
            {
                DiagnosticLog("Could not delete the " + description + ": " + ex.Message);
            }
        }

        private static void DiagnosticLog(string message) { RocketSwap.PublicErrors.FromStatus("Name", message); }
    }
}
