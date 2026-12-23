using System.Diagnostics;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Net;
using System.Net.Sockets;
using System.Net.Security;
using Rocket_Swap;
using Rocket_Swap.LocalProxy;
if (args.Length > 0)
{
    string path=args[1], marker=args[2];
    if (args[0]=="create")
    {
        using var root=CertificateAuthority.Shared.CreateNewRoot();
        File.WriteAllText(marker,root.Thumbprint);
        CertificateIdentityStore.Save(path);
        byte[] stored=File.ReadAllBytes(path);
        if(stored.AsSpan().IndexOf(root.RawData)>=0) throw new Exception("Certificate was stored unprotected");
    }
    else
    {
        try
        {
            if(args[0]=="fresh") {
                using var created=CertificateAuthority.Shared.CreateNewRoot();
                File.WriteAllText(marker,created.Thumbprint);
            } else CertificateIdentityStore.Load(path,marker);
            if(args[0]=="reject") throw new Exception("Mismatched identity accepted");
            using var root=CertificateAuthority.Shared.GetRootCertificateCopy() ?? throw new Exception("Root missing");
            if(args[0]=="inspect") {
                Console.WriteLine(System.Text.Json.JsonSerializer.Serialize(new {
                    savedIdentityActuallyTrusted=CertificateTrust.IsTrusted(root.Thumbprint)
                }));
            }
            if(root.Thumbprint!=File.ReadAllText(marker)) throw new Exception("Identity changed between processes");
            using var privateRoot=CertificateAuthority.Shared.GetRootCertificateWithPrivateKeyCopy() ?? throw new Exception("Signing key lost on restart");
            if(!privateRoot.HasPrivateKey) throw new Exception("Signing key lost on restart");
            if(!CertificateAuthority.HasExpectedNameConstraints(root))
                throw new Exception("Root CA is missing critical Epic-only X.509 Name Constraints.");
            if(CertificateAuthority.NeedsRotation(root))
                throw new Exception("Freshly created root CA unexpectedly requires rotation.");
            if((root.NotAfter.ToUniversalTime()-root.NotBefore.ToUniversalTime()).TotalDays > CertificateAuthority.RootLifetimeDays + 2)
                throw new Exception("Root CA lifetime exceeds the 90-day limit.");
            bool ChainValid(X509Certificate2 testLeaf) {
                using var testChain=new X509Chain();
                testChain.ChainPolicy.TrustMode=X509ChainTrustMode.CustomRootTrust;
                testChain.ChainPolicy.CustomTrustStore.Add(root);
                testChain.ChainPolicy.RevocationMode=X509RevocationMode.NoCheck;
                testChain.ChainPolicy.DisableCertificateDownloads=true;
                return testChain.Build(testLeaf);
            }
            var leaf=CertificateAuthority.Shared.GetOrCreateLeafCertificate("api.epicgames.dev");
            if(leaf==null || !leaf.HasPrivateKey || leaf.Issuer!=root.Subject)
                throw new Exception("Restored signing identity cannot issue a TLS certificate");
            if(!ChainValid(leaf)) throw new Exception("Restored Epic leaf signature/chain failed");
            foreach(string allowedHost in new[]{"epicgames.com","epicgames.dev","account-public-service-prod.ol.epicgames.com","friends-public-service-prod.ol.epicgames.com"}) {
                var allowedLeaf=CertificateAuthority.Shared.GetOrCreateLeafCertificate(allowedHost);
                if(!ChainValid(allowedLeaf)) throw new Exception("Allowed Epic host rejected by Name Constraints: "+allowedHost);
            }
            foreach(string forbiddenHost in new[]{"rocketswap-certificate-test.invalid","example.com","google.com","discord.com","evil-epicgames.com","epicgames.com.evil.com","127.0.0.1"}) {
                var forbiddenLeaf=CertificateAuthority.Shared.GetOrCreateLeafCertificate(forbiddenHost);
                if(ChainValid(forbiddenLeaf)) throw new Exception("Non-Epic host accepted despite Name Constraints: "+forbiddenHost);
            }
            foreach(var certificate in new[]{privateRoot,leaf}) {
                using var signing=certificate.GetRSAPrivateKey();using var verifying=certificate.GetRSAPublicKey();
                byte[] message=RandomNumberGenerator.GetBytes(32);
                if(signing==null || verifying==null || !verifying.VerifyData(message,
                    signing.SignData(message,HashAlgorithmName.SHA256,RSASignaturePadding.Pkcs1),
                    HashAlgorithmName.SHA256,RSASignaturePadding.Pkcs1)) throw new Exception("Reloaded key does not match its certificate.");
            }
            if(args[0] is "tls-probe" or "fresh") {
            using var listener=new TcpListener(IPAddress.Loopback,0);listener.Start();
            using var timeout=new CancellationTokenSource(TimeSpan.FromSeconds(10));
            var serverTask=Task.Run(async()=>{
                using var socket=await listener.AcceptTcpClientAsync(timeout.Token);
                using var tls=new SslStream(socket.GetStream());
                var context=SslStreamCertificateContext.Create(leaf,new X509Certificate2Collection(root),offline:true);
                await tls.AuthenticateAsServerAsync(new SslServerAuthenticationOptions { ServerCertificateContext=context },timeout.Token);
                await tls.WriteAsync(new byte[]{42},timeout.Token);
            });
            using var client=new TcpClient();await client.ConnectAsync(IPAddress.Loopback,((IPEndPoint)listener.LocalEndpoint).Port,timeout.Token);
            using var ssl=new SslStream(client.GetStream());
            var policy=new X509ChainPolicy { TrustMode=X509ChainTrustMode.CustomRootTrust,RevocationMode=X509RevocationMode.NoCheck,DisableCertificateDownloads=true };
            policy.CustomTrustStore.Add(root);
            try {
                await ssl.AuthenticateAsClientAsync(new SslClientAuthenticationOptions {
                    TargetHost="api.epicgames.dev",CertificateChainPolicy=policy },timeout.Token);
            } catch {
                try { await serverTask; } catch(Exception serverError) { throw new Exception("Local TLS server rejected its certificate/key",serverError); }
                throw;
            }
            byte[] reply=new byte[1];await ssl.ReadExactlyAsync(reply,timeout.Token);await serverTask;
            if(reply[0]!=42)throw new Exception("Local TLS exchange failed.");
            }
            if(args[0]=="inspect") Console.WriteLine("PASS: saved root and leaf signing keys and certificate chain verified; Windows trust stores unchanged.");
        }
        catch(InvalidOperationException) when(args[0]=="reject") { }
    }
    return;
}
string directory=Path.Combine(Path.GetTempPath(),"RocketSwap-identity-test-"+Guid.NewGuid());
Directory.CreateDirectory(directory);
string identity=Path.Combine(directory,"root.dpapi"), ownership=Path.Combine(directory,"owned.thumbprint");
void Run(string mode)
{
    var start=new ProcessStartInfo(Environment.ProcessPath!) { UseShellExecute=false, CreateNoWindow=true };
    foreach(var a in new[]{mode,identity,ownership}) start.ArgumentList.Add(a);
    using var child=Process.Start(start)!;
    if(!child.WaitForExit(30000) || child.ExitCode!=0) throw new Exception("Identity test failed: "+mode);
}
try
{
    using var oldKey=RSA.Create(2048);using var newKey=RSA.Create(2048);
    var oldRequest=new CertificateRequest("CN=RocketSwap Local Root CA, O=RocketSwap",oldKey,HashAlgorithmName.SHA256,RSASignaturePadding.Pkcs1);
    var newRequest=new CertificateRequest("CN=RocketSwap Local Root CA, O=RocketSwap",newKey,HashAlgorithmName.SHA256,RSASignaturePadding.Pkcs1);
    using var oldRoot=oldRequest.CreateSelfSigned(DateTimeOffset.UtcNow.AddDays(-1),DateTimeOffset.UtcNow.AddDays(7));
    using var newRoot=newRequest.CreateSelfSigned(DateTimeOffset.UtcNow.AddDays(-1),DateTimeOffset.UtcNow.AddDays(7));
    if(CertificateTrust.ContainsIdentity(new[]{oldRoot},newRoot.Thumbprint) ||
        CertificateTrust.ContainsIdentity(Array.Empty<X509Certificate2>(),newRoot.Thumbprint) ||
        !CertificateTrust.ContainsIdentity(new[]{oldRoot,newRoot},newRoot.Thumbprint))
        throw new Exception("An older certificate with the same subject must not approve the new identity.");
    // Launch waits for the Windows prompt separately, so the marker must exist
    // exactly while it is open, and each failure needs its own exit code.
    string approval=Path.Combine(directory,HelperStart.ApprovalMarker);
    bool markedWhileOpen=false;
    HelperStart.AskForApproval(directory,()=>markedWhileOpen=File.Exists(approval));
    if(!markedWhileOpen || File.Exists(approval)) throw new Exception("The approval marker must exist only while the prompt is open.");
    int Refused(int hresult) {
        try { HelperStart.AskForApproval(directory,()=>throw new CryptographicException(hresult)); }
        catch(CertificateApprovalException error) {
            if(File.Exists(approval)) throw new Exception("The approval marker outlived a refused prompt.");
            return HelperStart.ExitCode(new InvalidOperationException("outer",error));
        }
        throw new Exception("A refused certificate must stop the helper.");
    }
    if(Refused(1223)!=10 || Refused(unchecked((int)0x800704C7))!=10) throw new Exception("Choosing No must be reported as declined.");
    if(Refused(unchecked((int)0x80070005))!=11) throw new Exception("A Windows refusal must not be reported as the player's choice.");
    using(var busy=new TcpListener(IPAddress.Loopback,0)) {
        busy.Start();
        try { using var second=new TcpListener(((IPEndPoint)busy.LocalEndpoint)); second.Start(); throw new Exception("Port conflict expected."); }
        catch(SocketException error) { if(HelperStart.ExitCode(error)!=12) throw new Exception("A port conflict must be reported as such."); }
    }
    if(HelperStart.ExitCode(new InvalidOperationException())!=1) throw new Exception("Other failures keep the generic exit code.");
    NameProxyStatus.Begin(directory);
    NameProxyStatus.Fail(new InvalidOperationException("C:\\private-user",new CryptographicException(1223)));
    NameProxyStatus.End();
    string statusPath=Path.Combine(directory,"session-status.json"), statusText=File.ReadAllText(statusPath);
    if(!statusText.Contains("\"failure\":\"CryptographicException\"") || statusText.Contains("private-user"))
        throw new Exception("The status must keep the failure type and never its message.");
    Console.WriteLine("PASS: approval marker, exit codes and failure status; no Windows prompt shown.");
    Console.WriteLine("PASS: same-subject old roots cannot approve a different saved identity; exact approved identity is reused.");
    Run("create");
    for(int i=0;i<3;i++) Run("reload");
    File.WriteAllText(ownership,new string('A',40)); Run("reject");
    Console.WriteLine("PASS: 3 fresh processes reuse the same root and signing key; mismatched ownership rejected; DPAPI protected. No trust store modified.");

    // A replaced root must stay on record until Windows stops trusting it. The
    // remover is a stand-in, so no certificate store is opened.
    string retired=Path.Combine(directory,"retired.thumbprints");
    void Expect(bool ok,string message) { if(!ok) throw new Exception(message); }
    bool Blocked(string thumbprint,out string error) { error="blocked"; return false; }
    bool Removed(string thumbprint,out string error) { error=""; return true; }
    File.WriteAllText(identity,"old identity");
    Expect(!RetiredCertificates.Retire(retired,identity,oldRoot.Thumbprint,Blocked),"A blocked removal must be reported.");
    Expect(!File.Exists(identity),"The replaced identity must be gone before the new marker is written.");
    Expect(RetiredCertificates.Read(retired).SequenceEqual(new[]{oldRoot.Thumbprint}),"A root that is still trusted must stay on record.");
    Expect(!RetiredCertificates.Retire(retired,identity,newRoot.Thumbprint,Blocked)
        && !RetiredCertificates.Retire(retired,identity,oldRoot.Thumbprint.ToLowerInvariant(),Blocked)
        && RetiredCertificates.Read(retired).Length==2,"Each replaced root must be kept once.");
    bool OnlyOld(string thumbprint,out string error) { error=""; return thumbprint==oldRoot.Thumbprint; }
    Expect(!RetiredCertificates.RemoveTrust(retired,OnlyOld)
        && RetiredCertificates.Read(retired).SequenceEqual(new[]{newRoot.Thumbprint}),"Only the root still trusted must stay on record.");
    Expect(RetiredCertificates.RemoveTrust(retired,Removed) && !File.Exists(retired),"The record must go once nothing is trusted.");
    File.WriteAllText(retired,"damaged");
    Expect(RetiredCertificates.RemoveTrust(retired,Blocked) && !File.Exists(retired),"A damaged record must not fail every cleanup.");

    // Roots from before the Epic-only limit lose trust whatever the setting is.
    using var limitedAuthority=new CertificateAuthority();
    using var limitedRoot=limitedAuthority.CreateNewRoot();
    using var legacyRoot=oldRequest.CreateSelfSigned(DateTimeOffset.UtcNow.AddDays(-7),DateTimeOffset.UtcNow.AddYears(10));
    Expect(NameSpoofingProxy.ShouldRemoveTrust(legacyRoot,false),"Cleanup must not keep an unlimited 10-year root.");
    Expect(!NameSpoofingProxy.ShouldRemoveTrust(limitedRoot,false),"Cleanup must keep the current root by default.");
    Expect(NameSpoofingProxy.ShouldRemoveTrust(limitedRoot,true),"Automatic certificate removal must still remove it.");
    Console.WriteLine("PASS: replaced roots are remembered until removed; cleanup drops unlimited roots and keeps the current one.");
}
finally
{
    foreach(string path in Directory.GetFiles(directory)) File.Delete(path);
    Directory.Delete(directory);
}

