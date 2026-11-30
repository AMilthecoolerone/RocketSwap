using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Net.Security;
using System.Security.Authentication;
using System.Security.Cryptography.X509Certificates;
using System.Text;
using Rocket_Swap;

internal static class OpenSslTrustTests
{
 internal static async Task RunAsync(X509Certificate2 certificate)
 {
  string folder=Path.Combine(Path.GetTempPath(),"rs-openssl-test-"+Guid.NewGuid().ToString("N"));Directory.CreateDirectory(folder);
  string bundle=Path.Combine(folder,"cert.pem"),journal=Path.Combine(folder,"journal.json");
  // A fixture copy of the installed public roots. The real bundle is read only.
  byte[] original=File.ReadAllBytes(OpenSslEndpointTrust.BundlePath);
  void Check(bool ok,string label){if(!ok)throw new Exception(label);}
  try{
   File.WriteAllBytes(bundle,original);OpenSslEndpointTrustFixture.Install(certificate,journal,bundle);
   byte[] applied=File.ReadAllBytes(bundle);Check(applied.AsSpan(0,original.Length).SequenceEqual(original),"Existing public roots changed");
   // Prove a separate OpenSSL client validates the actual self-signed endpoint
   // using the additive bundle, without adding it to any Windows store.
   using var timeout=new CancellationTokenSource(TimeSpan.FromSeconds(15));var listener=new TcpListener(IPAddress.Loopback,0);listener.Start();
   try{
    var server=Task.Run(async()=>{using var tcp=await listener.AcceptTcpClientAsync(timeout.Token);using var ssl=new SslStream(tcp.GetStream(),false);await ssl.AuthenticateAsServerAsync(new SslServerAuthenticationOptions{ServerCertificate=certificate,EnabledSslProtocols=SslProtocols.Tls12},timeout.Token);await ssl.WriteAsync(Encoding.ASCII.GetBytes("verified"),timeout.Token);});
    var start=new ProcessStartInfo("python"){UseShellExecute=false,CreateNoWindow=true,RedirectStandardOutput=true,RedirectStandardError=true};
    start.Environment["SSL_CERT_FILE"]=bundle;
    start.ArgumentList.Add("-c");start.ArgumentList.Add("import socket,ssl,sys; s=ssl.create_default_context().wrap_socket(socket.create_connection(('127.0.0.1',int(sys.argv[1]))),server_hostname='config.psynet.gg'); assert s.recv(8)==b'verified'; print('OpenSSL verified the endpoint with normal chain and hostname checks')");start.ArgumentList.Add(((IPEndPoint)listener.LocalEndpoint).Port.ToString());
    using var process=Process.Start(start)!;string output=await process.StandardOutput.ReadToEndAsync(),error=await process.StandardError.ReadToEndAsync();await process.WaitForExitAsync(timeout.Token);Check(process.ExitCode==0,"OpenSSL verification: "+error);await server;Console.WriteLine(output.Trim());
   }finally{listener.Stop();}
   byte[] concurrent=Encoding.ASCII.GetBytes("\n# unrelated concurrent bundle update\n");using(var append=new FileStream(bundle,FileMode.Append,FileAccess.Write)){append.Write(concurrent);}
   OpenSslEndpointTrust.Recover(journal,bundle);Check(File.ReadAllBytes(bundle).SequenceEqual(original.Concat(concurrent)),"Unrelated bundle update lost");Check(!File.Exists(journal),"Recovery journal remains");
   File.WriteAllBytes(bundle,original);OpenSslEndpointTrustFixture.Install(certificate,journal,bundle);applied=File.ReadAllBytes(bundle);File.WriteAllBytes(bundle,applied.AsSpan(0,original.Length+19).ToArray());OpenSslEndpointTrust.Recover(journal,bundle);Check(File.ReadAllBytes(bundle).SequenceEqual(original),"Interrupted append did not recover");
   OpenSslEndpointTrustFixture.Install(certificate,journal,bundle);OpenSslEndpointTrustFixture.Install(certificate,journal,bundle);OpenSslEndpointTrust.Recover(journal,bundle);Check(File.ReadAllBytes(bundle).SequenceEqual(original),"Repeated install did not restore exactly");
   File.WriteAllText(bundle,"unknown file");bool rejected=false;try{OpenSslEndpointTrustFixture.Install(certificate,journal,bundle);}catch(Exception e)when(e is System.IO.IOException or System.Security.Cryptography.CryptographicException){rejected=true;}Check(rejected && File.ReadAllText(bundle)=="unknown file","Unknown CA bundle modified");
   Console.WriteLine("PASS OpenSSL bundle: existing roots preserved, independent OpenSSL trust and hostname verified, unrelated updates retained, interrupted writes recovered, repeated setup/restoration exact, unknown bundle rejected. Real bundle unchanged.");
  }finally{Directory.Delete(folder,true);}
 }
}
