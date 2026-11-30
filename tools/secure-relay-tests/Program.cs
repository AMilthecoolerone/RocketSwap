using System.Net;
using System.Net.Sockets;
using System.Net.Security;
using System.Net.WebSockets;
using System.Security.Authentication;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Text;
using System.Reflection;
using Newtonsoft.Json.Linq;
using Rocket_Swap;

int checks=0;
void Check(bool ok,string label){if(!ok)throw new Exception(label);checks++;}
List<KeyValuePair<string,string>> Headers()=>new(){new("Host","config.psynet.gg"),new("Upgrade","websocket"),new("Connection","keep-alive, Upgrade"),new("Sec-WebSocket-Version","13"),new("Sec-WebSocket-Key","dGhlIHNhbXBsZSBub25jZQ==")};
foreach(string bad in new[]{"host","version","key","upgrade","connection","path","method"}){
 var headers=Headers();string path="/ws/gc2",method="GET";
 string key=bad switch{"host"=>"Host","version"=>"Sec-WebSocket-Version","key"=>"Sec-WebSocket-Key","upgrade"=>"Upgrade","connection"=>"Connection",_=>""};
 if(key!="")headers[headers.FindIndex(h=>h.Key==key)]=new(key,"invalid");
 if(bad=="path")path="/other";if(bad=="method")method="POST";
 using var stream=new MemoryStream();bool rejected=false;
 try{using var ws=await ExperimentalSecureWebSocket.AcceptSecureWebSocketAsync(stream,method,path,headers,CancellationToken.None);}catch(InvalidDataException){rejected=true;}
 Check(rejected && stream.Length==0,"Malformed upgrade must fail before switching: "+bad);
}
using var rsa=RSA.Create(2048);
var request=new CertificateRequest("CN=config.psynet.gg",rsa,HashAlgorithmName.SHA256,RSASignaturePadding.Pkcs1);
var san=new SubjectAlternativeNameBuilder();san.AddDnsName("config.psynet.gg");request.CertificateExtensions.Add(san.Build());
request.CertificateExtensions.Add(new X509BasicConstraintsExtension(false,false,0,true));
request.CertificateExtensions.Add(new X509KeyUsageExtension(X509KeyUsageFlags.DigitalSignature|X509KeyUsageFlags.KeyEncipherment,true));
var usages=new OidCollection();usages.Add(new Oid("1.3.6.1.5.5.7.3.1"));request.CertificateExtensions.Add(new X509EnhancedKeyUsageExtension(usages,true));
using var generated=request.CreateSelfSigned(DateTimeOffset.UtcNow.AddMinutes(-1),DateTimeOffset.UtcNow.AddMinutes(5));
using var certificate=X509CertificateLoader.LoadPkcs12(generated.Export(X509ContentType.Pkcs12),null,X509KeyStorageFlags.UserKeySet|X509KeyStorageFlags.Exportable);
using var timeout=new CancellationTokenSource(TimeSpan.FromSeconds(15));
var listener=new TcpListener(IPAddress.Loopback,0);listener.Start();
try{
 var serverTask=Task.Run(async()=>{
  using var tcp=await listener.AcceptTcpClientAsync(timeout.Token);
  using var ssl=new SslStream(tcp.GetStream(),false);
  try { await ssl.AuthenticateAsServerAsync(new SslServerAuthenticationOptions{ServerCertificate=certificate,EnabledSslProtocols=SslProtocols.Tls12},timeout.Token); } catch(Exception ex) { Console.WriteLine("Test server TLS: "+ex.GetBaseException().Message);throw; }
  using var ws=await ExperimentalSecureWebSocket.AcceptSecureWebSocketAsync(ssl,"GET","/ws/gc2",Headers(),timeout.Token);
  var buffer=new byte[65536];using var received=new MemoryStream();WebSocketReceiveResult frame;
  do{frame=await ws.ReceiveAsync(new ArraySegment<byte>(buffer),timeout.Token);received.Write(buffer,0,frame.Count);}while(!frame.EndOfMessage);
  Check(frame.MessageType==WebSocketMessageType.Binary && received.ToArray().SequenceEqual(Enumerable.Range(0,70000).Select(i=>(byte)i)),"Encrypted fragmented binary message preserved");
  await ws.SendAsync(Encoding.UTF8.GetBytes("inventory-response"),WebSocketMessageType.Text,true,timeout.Token);
  await ws.CloseOutputAsync(WebSocketCloseStatus.NormalClosure,"done",timeout.Token);
 });
 using var tcp=new TcpClient();await tcp.ConnectAsync(IPAddress.Loopback,((IPEndPoint)listener.LocalEndpoint).Port,timeout.Token);
 using var ssl=new SslStream(tcp.GetStream(),false,(_,cert,_,_)=>cert?.GetCertHashString()==certificate.Thumbprint);
 await ssl.AuthenticateAsClientAsync(new SslClientAuthenticationOptions{TargetHost="config.psynet.gg",EnabledSslProtocols=SslProtocols.Tls12},timeout.Token);
 using var response=new MemoryStream();byte[] one=new byte[1];string header;
 do{Check(await ssl.ReadAsync(one,timeout.Token)==1,"Handshake stream remains open");response.WriteByte(one[0]);header=Encoding.ASCII.GetString(response.ToArray());}while(!header.EndsWith("\r\n\r\n"));
 Check(header.Contains("101 Switching Protocols") && header.Contains("s3pPLMBiTxaQ9kYGzzhZRbK+xOo="),"RFC 6455 handshake accept matches");
 using var client=WebSocket.CreateFromStream(ssl,new WebSocketCreationOptions{IsServer=false});
 byte[] payload=Enumerable.Range(0,70000).Select(i=>(byte)i).ToArray();
 await client.SendAsync(payload.AsMemory(0,35000),WebSocketMessageType.Binary,false,timeout.Token);
 await client.SendAsync(payload.AsMemory(35000),WebSocketMessageType.Binary,true,timeout.Token);
 byte[] reply=new byte[256];var result=await client.ReceiveAsync(reply,timeout.Token);
 Check(Encoding.UTF8.GetString(reply,0,result.Count)=="inventory-response","Encrypted response preserved");
 await serverTask;
}finally{listener.Stop();}
var rewrite=typeof(ProductDeliveryRelay).GetMethod("RewriteWebSocketUrl",BindingFlags.NonPublic|BindingFlags.Static)!;
var original=JObject.Parse("{\"Result\":{\"PerConURLv2\":\"wss://ws.rlpp.psynet.gg/ws/gc2\",\"other\":17},\"Error\":null}");
var actual=JObject.Parse(Encoding.UTF8.GetString((byte[])rewrite.Invoke(null,new object[]{Encoding.UTF8.GetBytes(original.ToString())})!));

Check(JToken.DeepEquals(original,actual),"Official WebSocket URL and every auth response field preserved");
byte[] exact=Encoding.UTF8.GetBytes(original.ToString());
Check(ReferenceEquals(exact,rewrite.Invoke(null,new object[]{exact})),"Original authentication response bytes and signature input preserved");
await OpenSslTrustTests.RunAsync(certificate);
Console.WriteLine($"PASS secure WebSocket relay: malformed-request rejection, TLS 1.2 with exact test-certificate pin, RFC handshake, fragmented bidirectional frames and response preservation ({checks} checks). No system proxy, trust store or game files changed.");
