using RocketSwap;
using Rocket_Swap;
unsafe {
 delegate* unmanaged<nint,int> close=&NativeTitleProxyBridge.CleanupTitleProxy;
 void Check(bool ok,string message){if(!ok)throw new Exception(message);}
 GameSessionGuard.Running=true;Check(close(0)!=0 && TitleCatalogProxy.Stops==0,"Running-game cleanup was attempted");
 GameSessionGuard.Running=false;TitleCatalogProxy.FailStop=true;Check(close(0)!=0 && TitleCatalogProxy.Cleanups==0,"Stop failure was swallowed");
 TitleCatalogProxy.FailStop=false;TitleCatalogProxy.FailCleanup=true;Check(close(0)!=0,"Certificate cleanup failure reported success");
 TitleCatalogProxy.FailCleanup=false;Check(close(0)==0,"Successful cleanup reported failure");
 Check(close(0)==0,"Repeated cleanup was not idempotent");
 Console.WriteLine("PASS: actual native cleanup entry point refuses a running game, propagates Stop and stale-cleanup failures, succeeds on completed and repeated cleanup. Proxy operations were simulated.");
}
namespace RocketSwap {internal static class PublicErrors {public static void Report(string source){}}}
namespace Rocket_Swap {
 internal static class GameSessionGuard {public static bool Running;public static bool IsRunning()=>Running;public static void WaitUntilClosed(){}}
 internal class Loadout {public List<int> ProductIds{get;set;}=new();}
 internal class CatalogProxyConfig {public List<object> Titles{get;set;}=new(); public bool HasChanges=>true;public Loadout? LocalLoadoutOverride{get;set;} public static CatalogProxyConfig Parse(string json)=>new();}
 internal static class TitleCatalogProxy {
  public static bool FailStop,FailCleanup;public static int Stops,Cleanups;public static bool IsStarted=>false;
  public static string SpawnLiveItems(string value)=>"{}";
  public static void Start(CatalogProxyConfig c,Action<string,bool>? log=null){}
  public static void Stop(Action<string,bool>? log=null){Stops++;if(FailStop)throw new IOException("fixture hosts cleanup denied");}
  public static void StopSilently(){try{Stop();}catch{}}
  public static void CheckRecoveryPorts(){}
  public static void CleanupStale(){Cleanups++;if(FailCleanup)throw new IOException("fixture certificate cleanup denied");}
 }
}
