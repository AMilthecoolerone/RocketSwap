// Report 24: the title proxy records which kind of program rejected its
// certificate, whether the certificate was still trusted, and its age.
// Loopback sockets and a throwaway certificate only; no trust store is changed.
using System.ComponentModel;
using System.Net;
using System.Net.Sockets;
using System.Security.Authentication;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using Rocket_Swap;

static void Check(bool ok, string what) { if (!ok) throw new Exception("FAIL: " + what); }

// The connecting process is found from the accepted socket.
var listener = new TcpListener(IPAddress.Loopback, 0);
listener.Start();
int port = ((IPEndPoint)listener.LocalEndpoint).Port;
using (var client = new TcpClient(AddressFamily.InterNetwork))
{
    var connect = client.ConnectAsync(IPAddress.Loopback, port);
    using TcpClient accepted = listener.AcceptTcpClient();
    connect.Wait();
    int? owner = LocalTlsDiagnostics.ClientProcessId(accepted);
    Check(owner == Environment.ProcessId, "client process found from the accepted socket (got " + owner + ")");
    Check(LocalTlsDiagnostics.ClientCategory(owner) == "rocketswap", "own process counts as RocketSwap");
}
listener.Stop();

// Categories never carry another program's name.
Check(LocalTlsDiagnostics.Category("RocketLeague") == "game", "game");
Check(LocalTlsDiagnostics.Category("RocketLeague.exe") == "game", "game with extension");
Check(LocalTlsDiagnostics.Category("RocketSwap.TitleProxyHost") == "rocketswap", "rocketswap helper");
Check(LocalTlsDiagnostics.Category("SomeAntivirusService") == "other", "other program");
Check(LocalTlsDiagnostics.Category("") == "unknown", "empty name");
Check(LocalTlsDiagnostics.ClientCategory(null) == "unknown" && LocalTlsDiagnostics.ClientCategory(4) == "unknown", "no owner");

// The Schannel code is read through the exception chain.
var failure = new AuthenticationException("Authentication failed, see inner exception.",
    new Win32Exception(unchecked((int)0x80090327)));
Check(LocalTlsDiagnostics.Win32Code(failure) == "0x80090327", "win32 code " + LocalTlsDiagnostics.Win32Code(failure));
Check(LocalTlsDiagnostics.Win32Code(new AuthenticationException("x")) == "none", "no win32 code");

// A certificate that was never trusted reports trusted_*=no, and the age.
using RSA key = RSA.Create(2048);
var request = new CertificateRequest("CN=never-trusted.invalid", key, HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1);
using X509Certificate2 certificate = request.CreateSelfSigned(DateTimeOffset.UtcNow.AddMinutes(-5), DateTimeOffset.UtcNow.AddDays(1));
string described = LocalTlsDiagnostics.Describe(failure, "other", certificate, DateTimeOffset.UtcNow.AddSeconds(-90));
Check(described.StartsWith("stage=local_tls client=other win32=0x80090327 trusted_machine=no trusted_user=no certificate_age_s="), described);
long age = long.Parse(described[(described.LastIndexOf('=') + 1)..]);
Check(age is >= 89 and <= 120, "certificate age " + age);
Check(LocalTlsDiagnostics.Describe(failure, "game", null, null).EndsWith("trusted_machine=unknown trusted_user=unknown certificate_age_s=unknown"), "no certificate");

Console.WriteLine("PASS local TLS diagnostics: client process lookup, categories without names, Schannel code, trust state and age");
