using System.Reflection;
using System.Text;
using Newtonsoft.Json.Linq;
using Rocket_Swap;
static class LiveCreditTests {
 internal static async Task Run() {
  string root=Path.Combine(Path.GetTempPath(),"rs-credits-test-"+Guid.NewGuid().ToString("N"));Directory.CreateDirectory(root);
  try {
   string registry=Path.Combine(root,"registry.json");
   using var relay=new ProductDeliveryRelay(Path.Combine(root,"pending.json"),registry,(_,_)=>{});
   relay.CosmeticCreditsHookReady=()=>false;
   try {await relay.SetCosmeticCreditsAsync(100);throw new Exception("Missing display hook accepted");}catch(IOException){}
   relay.CosmeticCreditsHookReady=()=>true;
   var socket=new GameSocket();var type=typeof(ProductDeliveryRelay).GetNestedType("LiveSession",BindingFlags.NonPublic)!;
   var session=Activator.CreateInstance(type,BindingFlags.Instance|BindingFlags.NonPublic,null,new object[]{socket},null);
   typeof(ProductDeliveryRelay).GetField("liveSession",BindingFlags.NonPublic|BindingFlags.Instance)!.SetValue(relay,session);
   var consume=typeof(ProductDeliveryRelay).GetMethod("ConsumeLiveReply",BindingFlags.NonPublic|BindingFlags.Instance)!;
   int expected=500;
   socket.OnSend=raw=>{
    string text=Encoding.UTF8.GetString(raw);var body=JObject.Parse(text.Split("\r\n\r\n")[1]);
    if(!text.StartsWith("PsyService: Currency/Added\r\n") || body.Value<int>("CurrencyID")!=1381188434 || body.Value<int>("Amount")!=expected)throw new Exception("Invalid cosmetic display message");
    string id=text.Split("\r\n").Single(s=>s.StartsWith("PsyServiceID:")).Split(':')[1].Trim();
    if(!(bool)consume.Invoke(relay,new object[]{socket,Encoding.UTF8.GetBytes("PsyResponseID: "+id+"\r\n\r\n"),null})!)throw new Exception("Credits ACK not consumed");
   };
   if(!(await relay.SetCosmeticCreditsAsync(expected)).Value<bool>("success"))throw new Exception("Live credits update failed");
   expected=-1;await relay.SetCosmeticCreditsAsync(-1);
   if(File.Exists(registry))throw new Exception("Cosmetic credits wrote actual product inventory");
   try{await relay.SetCosmeticCreditsAsync(-2);throw new Exception("Invalid amount accepted");}catch(ArgumentOutOfRangeException){}
   Console.WriteLine("PASS: live cosmetic credits update/delete and missing-hook checks");
  }finally{Directory.Delete(root,true);}
 }
}
