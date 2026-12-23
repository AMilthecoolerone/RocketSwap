using System.Net.Sockets;
using System.Security.Cryptography;

namespace Rocket_Swap;

internal sealed class CertificateApprovalException(bool declined, Exception cause)
    : Exception("Windows did not trust RocketSwap's saved HTTPS certificate.", cause)
{
    internal bool Declined { get; } = declined;
}

// What RocketSwap needs to know while it waits for this helper to become ready.
// The marker name and exit codes are read by src/backend/NameHelperStart.h.
internal static class HelperStart
{
    internal const string ApprovalMarker = "approval-pending";
    internal const int Failed = 1, CertificateDeclined = 10, CertificateRefused = 11, PortUnavailable = 12;

    // Windows shows a prompt and does not return until the player answers it.
    // The marker lets RocketSwap say so and not count it as a slow start.
    internal static void AskForApproval(string directory, Action trustCertificate)
    {
        string marker = Path.Combine(directory, ApprovalMarker);
        try { File.WriteAllText(marker, ""); }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
        try { trustCertificate(); }
        catch (CryptographicException ex)
        {
            // ERROR_CANCELLED, as a plain Windows error or wrapped in an HRESULT.
            throw new CertificateApprovalException((ex.HResult & 0xFFFF) == 1223, ex);
        }
        finally
        {
            try { File.Delete(marker); }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
        }
    }

    internal static int ExitCode(Exception error)
    {
        for (Exception? cause = error; cause != null; cause = cause.InnerException)
        {
            if (cause is CertificateApprovalException approval)
                return approval.Declined ? CertificateDeclined : CertificateRefused;
            // In use by another program, or inside a range Windows has reserved.
            if (cause is SocketException { SocketErrorCode: SocketError.AddressAlreadyInUse or SocketError.AccessDenied })
                return PortUnavailable;
        }
        return Failed;
    }
}
