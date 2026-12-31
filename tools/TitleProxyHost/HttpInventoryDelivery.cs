using System.Collections.Concurrent;
using System.Collections.Specialized;
using System.Diagnostics;
using System.Net;
using System.Net.WebSockets;
using System.Security.Cryptography;
using System.Text;
using Newtonsoft.Json.Linq;

namespace Rocket_Swap;

internal sealed partial class ProductDeliveryRelay
{
    private HttpInventorySocket httpInventory;
    private int httpInventoryGame;
    private string httpInventoryCapability = "";
    private int inventoryPolls, inventoryAcknowledgements, officialInventoryLoads;
    // After login Rocket League replaces its whole item list with the official
    // one, and may do so again later. Anything added before that is gone, so
    // spawned items are sent after each official load, never on a fixed timer.
    internal TimeSpan InventoryRestoreDelay = TimeSpan.FromMilliseconds(1500);
    // The first official reply is only applied once the cloud save is loaded
    // too. The applied reply normally follows and replaces this longer wait.
    internal TimeSpan InventoryReplyDelay = TimeSpan.FromSeconds(5);
    // Used when the game never reports an official load, for example offline.
    internal TimeSpan InventoryLoadTimeout = TimeSpan.FromSeconds(20);
    internal Task InventoryRestoreTask { get; private set; } = Task.CompletedTask;
    internal string InventoryStatusPath=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"RocketSwapRS","NativeInventory","delivery-status.json");
    private void ReportInventoryStatus()
    {
        try {
            if(string.IsNullOrEmpty(InventoryStatusPath))return;
            string stage=InventoryStatusPath+".tmp";Directory.CreateDirectory(Path.GetDirectoryName(InventoryStatusPath)!);
            File.WriteAllText(stage,new JObject{["gameProcessId"]=httpInventoryGame,["polls"]=inventoryPolls,["acknowledgements"]=inventoryAcknowledgements,["officialInventoryLoads"]=officialInventoryLoads}.ToString());
            File.Move(stage,InventoryStatusPath,true);
        }catch(IOException){}catch(UnauthorizedAccessException){}
    }
    internal Func<string> InventoryCapability = () => {
        string path=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"RocketSwapRS","NativeInventory","session.json");
        try { return JObject.Parse(File.ReadAllText(path)).Value<string>("capability") ?? ""; }
        catch { return ""; }
    };
    internal Func<int> InventoryGameProcess = () => {
        var processes=Process.GetProcessesByName("RocketLeague");
        try { return processes.FirstOrDefault()?.Id ?? 0; }
        finally { foreach(var process in processes)process.Dispose(); }
    };

    // Kept separate from HttpListener so the complete game request/reply path
    // can be tested without starting a proxy or changing any trust settings.
    internal byte[] ExchangeInventory(string service, NameValueCollection headers, byte[] body)
    {
        string expected=InventoryCapability(), provided=headers["PsyInventoryToken"] ?? "";
        int game=InventoryGameProcess();
        if(expected.Length<16 || game<=0 || !CryptographicOperations.FixedTimeEquals(
            Encoding.ASCII.GetBytes(expected),Encoding.ASCII.GetBytes(provided)))
            throw new UnauthorizedAccessException("The local inventory session is not active.");
        var official=headers["PsyInventorySync"]=="1"?ReadOfficialInventoryReply(body):OfficialInventoryReply.None;
        lock(liveGate) {
            if(httpInventory==null || httpInventoryGame!=game || httpInventoryCapability!=expected || httpInventory.State!=WebSocketState.Open) {
                if(httpInventory!=null) {
                    if(liveSession?.Client==httpInventory)liveSession.Disconnected.Cancel();
                    httpInventory.Dispose();
                }
                httpInventory=new HttpInventorySocket();httpInventoryGame=game;httpInventoryCapability=expected;
                inventoryPolls=inventoryAcknowledgements=officialInventoryLoads=0;
                ResetSessionWalletLatch();
                liveSession=new LiveSession(httpInventory);
                // The official startup inventory can replace the prepared save.
                // Restore through the same acknowledged reward path as live
                // spawning once the game reports that inventory as loaded.
                ScheduleInventoryRestore(InventoryLoadTimeout,false);
            }
            if(official!=OfficialInventoryReply.None) {
                if(official==OfficialInventoryReply.Applied)liveSession.OfficialInventoryApplied=true;
                officialInventoryLoads++;ReportInventoryStatus();
                ScheduleInventoryRestore(liveSession.OfficialInventoryApplied?InventoryRestoreDelay:InventoryReplyDelay,true);
            }
            if(service.Equals("RocketSwap/InventorySync 1",StringComparison.OrdinalIgnoreCase))
                return Array.Empty<byte>();
            if(service.Equals("RocketSwap/InventoryAck 1",StringComparison.OrdinalIgnoreCase)) {
                string id=headers["PsyResponseID"] ?? "";
                if(!id.StartsWith("RSLocal_",StringComparison.Ordinal) || !liveSession.Issued.ContainsKey(id))
                    throw new InvalidDataException("Unknown local inventory acknowledgement.");
                var lines=headers.AllKeys.Where(k=>k!=null && k.StartsWith("Psy",StringComparison.OrdinalIgnoreCase) && !k.Equals("PsyInventoryToken",StringComparison.OrdinalIgnoreCase))
                    .Select(k=>k+": "+headers[k]);
                byte[] prefix=Encoding.UTF8.GetBytes(string.Join("\r\n",lines)+"\r\n\r\n");
                if(!ConsumeLiveReply(httpInventory,prefix.Concat(body).ToArray(),liveSession))
                    throw new InvalidDataException("The local item reply was not recognized.");
                inventoryAcknowledgements++;ReportInventoryStatus();
                return Array.Empty<byte>();
            }
            if(service.Equals("RocketSwap/ShopCache 1",StringComparison.OrdinalIgnoreCase)) {
                CacheShopCatalogueResponse(body);
                CacheCrateShopResponse(body);
                ReapplySessionWalletDeductions(body);
                return Array.Empty<byte>();
            }
            if(service.Equals("RocketSwap/DropCache 1",StringComparison.OrdinalIgnoreCase)) {
                CacheContainerDropTableResponse(body);
                return Array.Empty<byte>();
            }
            if(!service.Equals("RocketSwap/InventoryPoll 1",StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("Unknown local inventory operation.");
            inventoryPolls++;
            if(inventoryPolls==1 || inventoryPolls%10==0)ReportInventoryStatus();
            return httpInventory.TryRead(out var frame)?frame:Array.Empty<byte>();
        }
    }

    // Only the newest request runs, so an inventory reply and the startup reply
    // that follows it still send the items once. Call this while holding liveGate.
    private void ScheduleInventoryRestore(TimeSpan delay,bool inventoryReplaced)
    {
        liveSession.RestoreRequest++;
        InventoryRestoreTask=RestoreRegisteredItemsAsync(liveSession,delay,inventoryReplaced);
    }

    internal enum OfficialInventoryReply { None, Received, Applied }

    // Applied: the game asks for the player's XP in one place only, right after
    // its startup sync has put the official inventory in the item list.
    // Received: an inventory reply. Later reloads apply it immediately.
    // Purchases and blueprints also carry products, but only add to the list.
    internal static OfficialInventoryReply ReadOfficialInventoryReply(byte[] body)
    {
        try {
            JObject root=JObject.Parse(Encoding.UTF8.GetString(body));
            var results=(root["Responses"] is JArray responses?responses.OfType<JObject>().Select(r=>r["Result"]):new[]{root["Result"]}).OfType<JObject>().ToArray();
            if(results.Any(r=>r["XPInfoResponse"]!=null))return OfficialInventoryReply.Applied;
            return results.Any(r=>r["ProductData"] is JArray && r["CurrencyData"]==null && r["WalletCurrencies"]==null)
                ?OfficialInventoryReply.Received:OfficialInventoryReply.None;
        }catch(Newtonsoft.Json.JsonException){return OfficialInventoryReply.None;}
    }

    internal async Task<byte[]> ExchangeInventoryAsync(string service,NameValueCollection headers,byte[] body,CancellationToken token)
    {
        byte[] frame=ExchangeInventory(service,headers,body);
        // The next 64-item batch is queued as soon as the previous ACK completes.
        // Carry it on this response, so bulk spawning doesn't wait one polling
        // interval per batch. Idle traffic still stays at one small poll/second.
        if(frame.Length==0 && service.Equals("RocketSwap/InventoryAck 1",StringComparison.OrdinalIgnoreCase)) {
            string capability=headers["PsyInventoryToken"] ?? "";
            for(int i=0;i<10;i++) {
                await Task.Delay(5,token).ConfigureAwait(false);
                lock(liveGate) {
                    if(httpInventoryCapability!=capability || httpInventory==null || httpInventory.State!=WebSocketState.Open)break;
                    if(httpInventory.TryRead(out frame))return frame;
                }
            }
        }
        return frame ?? Array.Empty<byte>();
    }

    private async Task HandleInventoryHttpAsync(HttpListenerContext context,string service,byte[] body,CancellationToken token)
    {
        byte[] frame;
        try { frame=await ExchangeInventoryAsync(service,context.Request.Headers,body,token).ConfigureAwait(false); }
        catch(UnauthorizedAccessException) { context.Response.StatusCode=403;context.Response.Close();return; }
        catch(InvalidDataException) { context.Response.StatusCode=400;context.Response.Close();return; }
        byte[] payload=Array.Empty<byte>();
        if(frame.Length>0) {
            int split=FindHeaderEnd(frame);
            if(split<0)throw new InvalidDataException("Invalid inventory frame.");
            foreach(string line in Encoding.UTF8.GetString(frame,0,split).Split("\r\n")) {
                int colon=line.IndexOf(':');if(colon>0)context.Response.Headers[line[..colon]]=line[(colon+1)..].Trim();
            }
            payload=frame[(split+4)..];
        }
        context.Response.StatusCode=200;context.Response.ContentType="application/json";
        context.Response.Headers["Cache-Control"]="no-store";
        context.Response.ContentLength64=payload.Length;
        if(payload.Length>0)await context.Response.OutputStream.WriteAsync(payload,token).ConfigureAwait(false);
        context.Response.Close();
    }

    private static int FindHeaderEnd(byte[] bytes)
    {
        for(int i=0;i+3<bytes.Length;i++)if(bytes[i]==13 && bytes[i+1]==10 && bytes[i+2]==13 && bytes[i+3]==10)return i;
        return -1;
    }

    // Adapts the existing acknowledged/stable-ID delivery engine to a local
    // pull inbox. No WebSocket connection or official traffic is intercepted.
    private sealed class HttpInventorySocket : WebSocket
    {
        private readonly ConcurrentQueue<byte[]> frames=new();
        private WebSocketState state=WebSocketState.Open;
        public override WebSocketState State=>state;
        public override WebSocketCloseStatus? CloseStatus=>null;
        public override string CloseStatusDescription=>null;
        public override string SubProtocol=>null;
        internal bool TryRead(out byte[] frame)=>frames.TryDequeue(out frame);
        public override Task SendAsync(ArraySegment<byte> buffer,WebSocketMessageType type,bool end,CancellationToken token) {
            token.ThrowIfCancellationRequested();
            if(state!=WebSocketState.Open || type!=WebSocketMessageType.Text || !end)throw new IOException("Local inventory inbox is closed.");
            frames.Enqueue(buffer.ToArray());return Task.CompletedTask;
        }
        public override Task<WebSocketReceiveResult> ReceiveAsync(ArraySegment<byte> buffer,CancellationToken token)=>throw new NotSupportedException();
        public override void Abort()=>state=WebSocketState.Aborted;
        public override Task CloseAsync(WebSocketCloseStatus status,string description,CancellationToken token){Dispose();return Task.CompletedTask;}
        public override Task CloseOutputAsync(WebSocketCloseStatus status,string description,CancellationToken token){Dispose();return Task.CompletedTask;}
        public override void Dispose(){state=WebSocketState.Closed;while(frames.TryDequeue(out _)){} }
    }
}
