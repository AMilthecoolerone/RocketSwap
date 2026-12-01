using Newtonsoft.Json.Linq;
using Rocket_Swap;
using System.Reflection;
using System.Runtime.Loader;
using System.Text;

const string mine="aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", other="bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
int checks=0;
void Check(bool condition,string label) { if(!condition)throw new Exception(label); checks++; }
foreach(string path in new[]{NameSpoofingRules.GameAccountsPath,NameSpoofingRules.AccountsPath})
{
    string url="https://api.epicgames.dev"+path;
    Check(NameSpoofingRules.IsTargetAccountRequest(url+"?accountId="+mine,mine),"Current game and SDK routes must match");
    Check(NameSpoofingRules.IsTargetAccountRequest(url+"?accountId="+other+"&accountId="+mine,mine),"Local player in a batch must match");
    Check(NameSpoofingRules.IsTargetAccountRequest(url+"?accountId="+mine+"&accountId="+other,mine),"Batch order must not matter");
    Check(!NameSpoofingRules.IsTargetAccountRequest(url+"?accountId="+other,mine),"Other account must not match");
    Check(!NameSpoofingRules.IsTargetAccountRequest(url,mine),"Missing ID must not match");
    Check(!NameSpoofingRules.IsTargetAccountRequest(url+"?accountId="+mine,""),"Empty local ID must not match");
    Check(!NameSpoofingRules.IsTargetAccountRequest("https://api.epicgames.dev.invalid"+path+"?accountId="+mine,mine),"Lookalike host must not match");
}
Check(!NameSpoofingRules.IsTargetAccountRequest("https://api.epicgames.dev/epic/oauth/v1/token?accountId="+mine,mine),"Authentication route must not match");
Check(!NameSpoofingRules.IsTargetAccountRequest("https://api.epicgames.dev/epic/id/v1/accounts/extra?accountId="+mine,mine),"Only exact account routes match");

var accounts=new JArray(
    new JObject { ["accountId"]=other,["displayName"]="Other player",["cabinedMode"]=true },
    new JObject { ["accountId"]=mine,["displayName"]="Original",["cabinedMode"]=true,
        ["preferredLanguage"]="fr",["linkedAccounts"]=new JArray(new JObject{["platform"]="steam",["displayName"]="Linked name"}) });
foreach(JToken response in new JToken[]{accounts,new JObject{["accounts"]=accounts.DeepClone(),["hasMore"]=false}})
{
    string body=response.ToString();
    Check(NameSpoofingRules.TryRewriteDisplayName(body,mine,".",out string rewritten),"Selected name should change");
    var expected=response.DeepClone();
    foreach(var account in ((JContainer)expected).DescendantsAndSelf().OfType<JObject>())
        if(account.Value<string>("accountId")==mine) account["displayName"]=".";
    Check(JToken.DeepEquals(expected,JToken.Parse(rewritten)),"Every other player, linked account, and account flag must be preserved");
    Check(!NameSpoofingRules.TryRewriteDisplayName(rewritten,mine,".",out var repeated) && repeated==rewritten,"An unchanged name must not rewrite repeatedly");
    Check(!NameSpoofingRules.TryRewriteDisplayName(body,new string('c',32),".",out var absent) && absent==body,"An absent account must preserve the response");
}
Check(!NameSpoofingRules.TryRewriteDisplayName("{",mine,".",out _),"Malformed JSON must pass through");
Check(!NameSpoofingRules.TryRewriteDisplayName("{\"errorCode\":\"unauthorized\"}",mine,".",out _),"Error data must not be changed");
Console.WriteLine($"PASS: {checks} name routing and response-preservation checks; no network or certificate trust changes.");

if(args.Length==2 && args[0]=="--bridge")
{
    string bridge=Path.GetFullPath(args[1]),directory=Path.GetDirectoryName(bridge)!;
    AssemblyLoadContext.Default.Resolving+=(_,name)=>File.Exists(Path.Combine(directory,name.Name+".dll"))
        ?AssemblyLoadContext.Default.LoadFromAssemblyPath(Path.Combine(directory,name.Name+".dll")):null;
    var assembly=AssemblyLoadContext.Default.LoadFromAssemblyPath(bridge);
    var proxy=assembly.GetType("Rocket_Swap.NameSpoofingProxy",true)!;
    const BindingFlags hidden=BindingFlags.NonPublic|BindingFlags.Static;
    var statusType=assembly.GetType("Rocket_Swap.NameProxyStatus",true)!;
    string statusDirectory=Path.Combine(Path.GetTempPath(),"rs-name-status-"+Guid.NewGuid().ToString("N"));
    Directory.CreateDirectory(statusDirectory);
    statusType.GetMethod("Begin",hidden)!.Invoke(null,new object[]{statusDirectory});
    proxy.GetField("epicAccountId",hidden)!.SetValue(null,mine);
    proxy.GetField("spoofName",hidden)!.SetValue(null,".");
    var sessionType=assembly.GetType("Rocket_Swap.LocalProxy.ProxySession",true)!;
    var fromFixture=sessionType.GetMethod("FromFixtureBytes",hidden)!;
    var getBody=sessionType.GetMethod("GetDecodedResponseBodyAsString",BindingFlags.NonPublic|BindingFlags.Instance)!;
    int handlerChecks=0;
    foreach(string route in new[]{NameSpoofingRules.GameAccountsPath,NameSpoofingRules.AccountsPath})
    foreach(int status in new[]{200,401})
    {
        string body=accounts.ToString();
        byte[] request=Encoding.ASCII.GetBytes("GET https://api.epicgames.dev"+route+"?accountId="+other+"&accountId="+mine+" HTTP/1.1\r\nHost: api.epicgames.dev\r\n\r\n");
        byte[] response=Encoding.UTF8.GetBytes("HTTP/1.1 "+status+" Test\r\nContent-Type: application/json\r\nContent-Length: "+Encoding.UTF8.GetByteCount(body)+"\r\n\r\n"+body);
        // ProxySession parses fixture bytes only. Never start the proxy or open a socket.
        var session=fromFixture.Invoke(null,new object[]{request,response})!;
        proxy.GetMethod("HandleBeforeRequest",hidden)!.Invoke(null,new[]{session});
        proxy.GetMethod("HandleBeforeResponse",hidden)!.Invoke(null,new[]{session});
        string updated=(string)getBody.Invoke(session,null)!;
        var expected=(JArray)accounts.DeepClone();
        if(status==200)((JObject)expected[1])["displayName"]=".";
        Check(JToken.DeepEquals(expected,JToken.Parse(updated)),"Published handler must rewrite only the local name on success and preserve error responses");
        handlerChecks++;
    }
    var runtimeStatus=JObject.Parse(File.ReadAllText(Path.Combine(statusDirectory,"session-status.json")));
    Check(runtimeStatus.Value<int>("matchedRequests")==4 && runtimeStatus.Value<int>("accountResponses")==4 &&
        runtimeStatus.Value<int>("rewrittenResponses")==2,"Status must report actual handler matches and changes");
    string retained=runtimeStatus.ToString();
    Check(!retained.Contains(mine) && !retained.Contains(other) && !retained.Contains("Other player") &&
        !retained.Contains("Original") && !retained.Contains("https://"),"Troubleshooting status must omit account IDs, names, full URLs and payloads");
    statusType.GetMethod("End",hidden)!.Invoke(null,null);
    Directory.Delete(statusDirectory,true);
    Console.WriteLine($"PASS: {handlerChecks} published proxy-handler fixtures; no proxy startup, sockets, or certificate operations.");
}
