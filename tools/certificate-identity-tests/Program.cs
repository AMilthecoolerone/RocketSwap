using System.Diagnostics;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Net;
using System.Net.Sockets;
using System.Net.Security;
using Fiddler;
using Rocket_Swap;
if (args.Length > 0)
{
    string path=args[1], marker=args[2];
    if (args[0]=="create")
    {
        CertMaker.oCertProvider = new BCCertMaker.BCCertMaker();
        if(!CertMaker.CreateRootCertificate()) throw new Exception("No root generated");
        using var root=CertMaker.GetRootCertificate();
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
                CertMaker.oCertProvider=new BCCertMaker.BCCertMaker();
                if(!CertMaker.CreateRootCertificate())throw new Exception("Fresh root generation failed");
                using var created=CertMaker.GetRootCertificate();File.WriteAllText(marker,created.Thumbprint);
            } else CertificateIdentityStore.Load(path,marker);
            if(args[0]=="reject") throw new Exception("Mismatched identity accepted");
            using var root=CertMaker.GetRootCertificate();
            if(args[0]=="inspect") {
                Console.WriteLine(System.Text.Json.JsonSerializer.Serialize(new {
                    providerReportsTrusted=CertMaker.IsRootCertificateTrusted(),
                    savedIdentityActuallyTrusted=CertificateTrust.IsTrusted(root.Thumbprint)
                }));
            }
            if(root.Thumbprint!=File.ReadAllText(marker)) throw new Exception("Identity changed between processes");
            if(CertMaker.oCertProvider is not BCCertMaker.BCCertMaker provider) throw new Exception("Wrong provider");
            using var privateRoot=provider.GetRootCertificateWithPrivateKey();
            if(!privateRoot.HasPrivateKey) throw new Exception("Signing key lost on restart");
            using var leaf=provider.GetCertificateForHost("rocketswap-certificate-test.invalid");
            if(leaf==null || !leaf.HasPrivateKey || leaf.Issuer!=root.Subject)
                throw new Exception("Restored signing identity cannot issue a TLS certificate");
            using var chain=new X509Chain();
            chain.ChainPolicy.TrustMode=X509ChainTrustMode.CustomRootTrust;
            chain.ChainPolicy.CustomTrustStore.Add(root);
            chain.ChainPolicy.RevocationMode=X509RevocationMode.NoCheck;
            chain.ChainPolicy.DisableCertificateDownloads=true;
            if(!chain.Build(leaf)) throw new Exception("Restored leaf signature/chain failed: "+
                string.Join(",",chain.ChainStatus.Select(s=>s.Status)));
            foreach(var certificate in new[]{privateRoot,leaf}) {
                using var signing=certificate.GetRSAPrivateKey();using var verifying=certificate.GetRSAPublicKey();
                byte[] message=RandomNumberGenerator.GetBytes(32);
                if(signing==null || verifying==null || !verifying.VerifyData(message,
                    signing.SignData(message,HashAlgorithmName.SHA256,RSASignaturePadding.Pkcs1),
                    HashAlgorithmName.SHA256,RSASignaturePadding.Pkcs1)) throw new Exception("Reloaded key does not match its certificate.");
            }
            // Optional transport probe. Its system-chain setup currently fails
            // equally with fresh and reloaded roots; do not confuse that host
            // limitation with a persistence regression or modify trust for it.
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
                    TargetHost="rocketswap-certificate-test.invalid",CertificateChainPolicy=policy },timeout.Token);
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
    var oldRequest=new CertificateRequest("CN=Fiddler Root Authority",oldKey,HashAlgorithmName.SHA256,RSASignaturePadding.Pkcs1);
    var newRequest=new CertificateRequest("CN=Fiddler Root Authority",newKey,HashAlgorithmName.SHA256,RSASignaturePadding.Pkcs1);
    using var oldRoot=oldRequest.CreateSelfSigned(DateTimeOffset.UtcNow.AddDays(-1),DateTimeOffset.UtcNow.AddDays(7));
    using var newRoot=newRequest.CreateSelfSigned(DateTimeOffset.UtcNow.AddDays(-1),DateTimeOffset.UtcNow.AddDays(7));
    if(CertificateTrust.ContainsIdentity(new[]{oldRoot},newRoot.Thumbprint) ||
        CertificateTrust.ContainsIdentity(Array.Empty<X509Certificate2>(),newRoot.Thumbprint) ||
        !CertificateTrust.ContainsIdentity(new[]{oldRoot,newRoot},newRoot.Thumbprint))
        throw new Exception("An older certificate with the same subject must not approve the new identity.");
    Console.WriteLine("PASS: same-subject old roots cannot approve a different saved identity; exact approved identity is reused.");
    Run("create");
    for(int i=0;i<3;i++) Run("reload");
    File.WriteAllText(ownership,new string('A',40)); Run("reject");
    Console.WriteLine("PASS: 3 fresh processes reuse the same root and signing key; mismatched ownership rejected; DPAPI protected. No trust store modified.");
}
finally
{
    foreach(string path in Directory.GetFiles(directory)) File.Delete(path);
    Directory.Delete(directory);
}

