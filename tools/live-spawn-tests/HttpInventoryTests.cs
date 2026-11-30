using System.Collections.Specialized;
using System.Text;
using Newtonsoft.Json.Linq;
using Rocket_Swap;

internal static class HttpInventoryTests
{
    internal static async Task RunAsync()
    {
        await OfflineLaunchAsync();
        string root=Path.Combine(Path.GetTempPath(),"rs-http-inventory-"+Guid.NewGuid().ToString("N"));Directory.CreateDirectory(root);
        string capability=Guid.NewGuid().ToString("N");int game=123;
        using var relay=new ProductDeliveryRelay(Path.Combine(root,"pending.json"),Path.Combine(root,"products.json"),(_,_)=>{});
        relay.InventoryCapability=()=>capability;relay.InventoryGameProcess=()=>game;relay.InventoryStatusPath=Path.Combine(root,"status.json");
        NameValueCollection Headers()=>new(){["PsyInventoryToken"]=capability};
        void Check(bool ok,string message){if(!ok)throw new Exception(message);}
        void Rejected(Action action){bool caught=false;try{action();}catch(UnauthorizedAccessException){caught=true;}Check(caught,"An unrelated caller accessed inventory");}
        Rejected(()=>relay.ExchangeInventory("RocketSwap/InventoryPoll 1",new NameValueCollection(),Array.Empty<byte>()));
        game=0;Rejected(()=>relay.ExchangeInventory("RocketSwap/InventoryPoll 1",Headers(),Array.Empty<byte>()));game=123;
        byte[] Poll()=>relay.ExchangeInventory("RocketSwap/InventoryPoll 1",Headers(),Array.Empty<byte>());
        Check(Poll().Length==0,"An idle poll returned a reward");
        async Task<(NameValueCollection Headers,JArray Products)> Reward(byte[] supplied=null)
        {
            byte[] frame=supplied ?? Array.Empty<byte>();
            for(int i=0;i<200 && frame.Length==0;i++){frame=Poll();if(frame.Length==0)await Task.Delay(5);}
            Check(frame.Length>0,"No HTTP reward arrived");string text=Encoding.UTF8.GetString(frame);int split=text.IndexOf("\r\n\r\n");var headers=new NameValueCollection();
            foreach(var line in text[..split].Split("\r\n")){int colon=line.IndexOf(':');headers[line[..colon]]=line[(colon+1)..].Trim();}
            Check(headers["PsyService"]=="Reward/RewardResult" && headers["PsyServiceVersion"]=="2","Wrong game reward service");
            Check(headers["PsyRequestID"]!.StartsWith("RSLocal_") && headers["PsySig"]!.Length>0,"Missing local ACK/signature");
            return(headers,(JArray)JObject.Parse(text[(split+4)..])["ProductData"]!);
        }
        void Ack(NameValueCollection response,bool error=false)
        {
            var headers=Headers();headers["PsyResponseID"]=response["PsyRequestID"];
            if(error)headers["PsyErrorType"]="TestRejected";
            Check(relay.ExchangeInventory("RocketSwap/InventoryAck 1",headers,Encoding.UTF8.GetBytes("{}" )).Length==0,"ACK generated a response loop");
        }
        var variants=new JArray(Enumerable.Range(1,65).Select(i=>new JObject{["productId"]=i,["paintId"]=i%19}));
        Task<JObject> pending=relay.SpawnLiveAsync(variants);var first=await Reward();Check(first.Products.Count==64 && !pending.IsCompleted,"Spawn succeeded before the game ACK");
        var acknowledgement=Headers();acknowledgement["PsyResponseID"]=first.Headers["PsyRequestID"];
        byte[] tail=await relay.ExchangeInventoryAsync("RocketSwap/InventoryAck 1",acknowledgement,Encoding.UTF8.GetBytes("{}"),CancellationToken.None);
        Check(tail.Length>0,"Bulk delivery waited for another poll instead of using the ACK response");
        var second=await Reward(tail);Check(second.Products.Count==1,"Batch tail missing");Ack(second.Headers);var result=await pending.WaitAsync(TimeSpan.FromSeconds(2));Check(result.Value<int>("delivered")==65,"Multiple selection was not completely delivered");
        Check((await relay.SpawnLiveAsync(variants)).Value<int>("delivered")==0 && Poll().Length==0,"Duplicate spawn was delivered twice");
        var retry=new JArray(new JObject{["productId"]=4284,["paintId"]=14});pending=relay.SpawnLiveAsync(retry);var rejected=await Reward();string instance=rejected.Products[0]!.Value<string>("InstanceID")!;Ack(rejected.Headers,true);
        bool rejectedByGame=false;try{await pending;}catch(InvalidDataException){rejectedByGame=true;}Check(rejectedByGame,"Game rejection reported success");
        pending=relay.SpawnLiveAsync(retry);var retryReward=await Reward();Check(retryReward.Products[0]!.Value<string>("InstanceID")==instance,"Retry created another instance");Ack(retryReward.Headers);await pending;
        game=456;Check(Poll().Length==0,"A new game inherited an old frame");pending=relay.SpawnLiveAsync(retry);var reconnect=await Reward();Check(reconnect.Products[0]!.Value<string>("InstanceID")==instance,"Relaunch changed the saved instance");Ack(reconnect.Headers);await pending;
        Console.WriteLine("PASS: authenticated HTTP inbox, no-game refusal, 65-item batching, acknowledgement before success, deduplication, game rejection, stable retry/relaunch IDs. No listener or certificate changes.");
    }

    private static async Task OfflineLaunchAsync()
    {
        string root=Path.Combine(Path.GetTempPath(),"rs-offline-inventory-"+Guid.NewGuid().ToString("N"));Directory.CreateDirectory(root);
        string registry=Path.Combine(root,"products.json"), capability=Guid.NewGuid().ToString("N");int game=123;
        var records=new JArray(Enumerable.Range(1,130).Select(i=>new JObject {
            ["ProductID"]=i,["InstanceID"]=Guid.NewGuid().ToString("N"),["SeriesID"]=1,
            ["Attributes"]=new JArray(new JObject{["Key"]="Painted",["Value"]=3}),["DeliveryPending"]=true
        }));
        records.Add(new JObject{["ProductID"]=3036,["InstanceID"]=Guid.NewGuid().ToString("N"),["SeriesID"]=1,
            ["Attributes"]=new JArray(new JObject{["Key"]="TitleId",["Value"]="BackupPlan"}),["DeliveryPending"]=true,["RevealPending"]=true});
        LocalProductRegistry.Update(registry,current=>{foreach(var record in records)current.Add(record.DeepClone());});
        using var relay=new ProductDeliveryRelay(Path.Combine(root,"pending.json"),registry,(_,_)=>{});
        relay.InventoryCapability=()=>capability;relay.InventoryGameProcess=()=>game;relay.InventoryStatusPath=Path.Combine(root,"status.json");
        relay.LiveReplyTimeout=TimeSpan.FromMilliseconds(150);relay.LiveRetryDelay=TimeSpan.FromMilliseconds(1);
        void Check(bool ok,string message){if(!ok)throw new Exception(message);}
        byte[] Poll()=>relay.ExchangeInventory("RocketSwap/InventoryPoll 1",new(){["PsyInventoryToken"]=capability},Array.Empty<byte>());
        var flags=System.Reflection.BindingFlags.NonPublic|System.Reflection.BindingFlags.Instance;
        object injector=typeof(ProductDeliveryRelay).GetField("injector",flags)!.GetValue(relay)!;
        var mutate=injector.GetType().GetMethod("TryMutate",flags)!;
        JArray Refresh()
        {
            object[] args={"Products/GetPlayerProducts v2","offline-launch","12345",Encoding.UTF8.GetBytes("{\"Result\":{\"ProductData\":[]}}"),null!,null!};
            mutate.Invoke(injector,args);
            return (JArray)JObject.Parse(Encoding.UTF8.GetString((byte[])args[4]))["Result"]!["ProductData"]!;
        }
        Check(Refresh().Count==0,"Startup inventory pre-inserted offline items before their reward/reveal");
        async Task<(string Id,JArray Products)> Reward()
        {
            byte[] frame=Array.Empty<byte>();
            for(int i=0;i<800 && frame.Length==0;i++){frame=Poll();if(frame.Length==0)await Task.Delay(5);}
            Check(frame.Length>0,"Offline items were not automatically restored when the HTTP inbox connected");
            string text=Encoding.UTF8.GetString(frame);
            string id=text.Split("\r\n").Single(line=>line.StartsWith("PsyRequestID:")).Split(':')[1].Trim();
            return(id,(JArray)JObject.Parse(text.Split("\r\n\r\n")[1])["ProductData"]!);
        }
        void Ack(string id,bool rejected=false)
        {
            NameValueCollection headers=new(){["PsyInventoryToken"]=capability,["PsyResponseID"]=id};
            if(rejected)headers["PsyErrorType"]="TestRejected";
            relay.ExchangeInventory("RocketSwap/InventoryAck 1",headers,Encoding.UTF8.GetBytes("{}"));
        }
        Check(Poll().Length==0,"Connection unexpectedly returned a stale frame");
        var first=await Reward();
        Check(first.Products.Count==64 && LocalProductRegistry.Read(registry).All(p=>p.Value<bool>("DeliveryPending")),
            "Offline items were committed before an acknowledgement");
        var retry=await Reward();
        Check(JToken.DeepEquals(first.Products,retry.Products),"Offline timeout retry changed stable IDs or attributes");
        // Accept the original request after its retry was sent.
        Ack(first.Id);
        var second=await Reward();Check(second.Products.Count==64,"Offline second batch missing");Ack(second.Id);
        var tail=await Reward();Check(tail.Products.Count==3,"Offline batch tail missing");Ack(tail.Id);
        await relay.InventoryRestoreTask.WaitAsync(TimeSpan.FromSeconds(3));
        var confirmed=LocalProductRegistry.Read(registry);
        Check(confirmed.Count==131 && confirmed.All(p=>!p.Value<bool>("DeliveryPending")),"Offline ACK did not commit delivery");
        Check(Refresh().Count==131,"Acknowledged offline items stayed hidden from inventory refresh");
        Check(confirmed.Select(p=>p.Value<string>("InstanceID")).SequenceEqual(records.Select(p=>p.Value<string>("InstanceID"))),
            "Offline restore changed registered IDs");
        Check((await relay.SpawnLiveAsync(new JArray(new JObject{["productId"]=1,["paintId"]=3}))).Value<int>("delivered")==0 && Poll().Length==0,
            "An acknowledged offline item was delivered twice in the same game");
        // Startup inventory replacement/new process must restore every selection
        // again without a manual spawn action or a GetPlayerProducts request.
        game=456;Poll();var relaunched=new List<string>();
        for(int i=0;i<3;i++){var reward=await Reward();relaunched.AddRange(reward.Products.Values<JObject>().Select(p=>p.Value<string>("InstanceID")));Ack(reward.Id);}
        await relay.InventoryRestoreTask.WaitAsync(TimeSpan.FromSeconds(3));
        Check(relaunched.SequenceEqual(records.Values<JObject>().Select(p=>p.Value<string>("InstanceID"))),"Automatic relaunch restore changed IDs or lost items");
        // Rejection preserves pending state, and a new connection retries it.
        string rejectedId=Guid.NewGuid().ToString("N");
        LocalProductRegistry.Update(registry,current=>{current.Clear();current.Add(new JObject{["ProductID"]=4284,["InstanceID"]=rejectedId,
            ["Attributes"]=new JArray(new JObject{["Key"]="Painted",["Value"]=14}),["DeliveryPending"]=true});});
        game=789;Poll();var rejected=await Reward();Ack(rejected.Id,true);await relay.InventoryRestoreTask;
        Check(LocalProductRegistry.Read(registry)[0]!.Value<bool>("DeliveryPending"),"Rejected offline reward was marked delivered");
        capability=Guid.NewGuid().ToString("N");Poll();var recovered=await Reward();
        Check(recovered.Products[0]!.Value<string>("InstanceID")==rejectedId && recovered.Products[0]!["Attributes"]![0]!.Value<int>("Value")==14,
            "Offline reconnect changed the rejected item's ID or paint");
        Ack(recovered.Id);await relay.InventoryRestoreTask;
        Check(!LocalProductRegistry.Read(registry)[0]!.Value<bool>("DeliveryPending"),"Reconnected reward was not committed");
        Console.WriteLine("PASS: offline HTTP launch automatically restores 131 items in batches, preserves paints/titles and IDs, waits for ACK, retries late ACKs, deduplicates and recovers rejected delivery on relaunch.");
    }
}
