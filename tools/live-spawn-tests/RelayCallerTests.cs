using System.Net;
using System.Net.Sockets;
using System.Net.WebSockets;
using System.Reflection;
using Rocket_Swap;

// A web page can reach any local port. These requests go through the relay's
// real request handler on a free port; nothing leaves this PC.
internal static class RelayCallerTests
{
    internal static async Task RunAsync()
    {
        void Check(bool ok,string message){if(!ok)throw new Exception(message);}
        string root=Path.Combine(Path.GetTempPath(),"rs-relay-caller-"+Guid.NewGuid().ToString("N"));Directory.CreateDirectory(root);
        string capability=Guid.NewGuid().ToString("N");
        using var relay=new ProductDeliveryRelay(Path.Combine(root,"pending.json"),Path.Combine(root,"products.json"),(_,_)=>{});
        relay.InventoryCapability=()=>capability;relay.InventoryGameProcess=()=>123;relay.InventoryStatusPath=Path.Combine(root,"status.json");
        var handle=typeof(ProductDeliveryRelay).GetMethod("HandleAsync",BindingFlags.NonPublic|BindingFlags.Instance)!;

        var probe=new TcpListener(IPAddress.Loopback,0);probe.Start();int port=((IPEndPoint)probe.LocalEndpoint).Port;probe.Stop();
        using var listener=new HttpListener();listener.Prefixes.Add($"http://127.0.0.1:{port}/");listener.Start();
        async Task ServeOne(){var context=await listener.GetContextAsync();await (Task)handle.Invoke(relay,new object[]{context,CancellationToken.None})!;}

        using var client=new HttpClient{Timeout=TimeSpan.FromSeconds(10)};
        async Task<HttpStatusCode> Poll(string header=null,string value=null)
        {
            using var request=new HttpRequestMessage(HttpMethod.Post,$"http://127.0.0.1:{port}/");
            request.Headers.Add("PsyService","RocketSwap/InventoryPoll 1");request.Headers.Add("PsyInventoryToken",capability);
            if(header!=null)request.Headers.TryAddWithoutValidation(header,value);
            Task served=ServeOne();using var response=await client.SendAsync(request);await served;return response.StatusCode;
        }
        Check(await Poll()==HttpStatusCode.OK,"The game's own request was refused");
        Check(await Poll("Origin","https://config.psynet.gg")==HttpStatusCode.OK,"The game's own servers were refused");
        foreach(string origin in new[]{"https://example.com","null","http://127.0.0.1:8025","http://localhost","http://config.psynet.gg","https://psynet.gg.example.com","https://notpsynet.gg"})
            Check(await Poll("Origin",origin)==HttpStatusCode.Forbidden,"A web page was accepted: "+origin);
        foreach(string site in new[]{"cross-site","same-site","same-origin","none"})
            Check(await Poll("Sec-Fetch-Site",site)==HttpStatusCode.Forbidden,"A browser request was accepted: "+site);

        using var socket=new ClientWebSocket();socket.Options.SetRequestHeader("Origin","https://example.com");
        socket.Options.CollectHttpResponseDetails=true;
        Task refused=ServeOne();
        try{await socket.ConnectAsync(new Uri($"ws://127.0.0.1:{port}/ws/gc2"),CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));}catch(WebSocketException){}
        await refused;
        Check(socket.State!=WebSocketState.Open && socket.HttpStatusCode==HttpStatusCode.Forbidden,"A web page opened the item socket");
        Directory.Delete(root,true);
        Console.WriteLine("PASS: item relay refuses web pages over HTTP and WebSocket, and still accepts the game.");
    }
}
