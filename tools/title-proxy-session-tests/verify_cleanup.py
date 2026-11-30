"""Run the actual old/new cleanup methods with isolated hosts/certificate stand-ins."""
from pathlib import Path
import html,json,subprocess,zipfile

root=Path(__file__).resolve().parents[2]
work=root/'build/spawn-session-owner'
name='tools/TitleProxyHost/TitleCatalogProxy.cs'
with zipfile.ZipFile(root/'rollback/spawn-session-owner-2026-10-21/sources-before.zip') as archive:
    baseline=archive.read(name).decode('utf-8-sig')
fixed=(root/name).read_text(encoding='utf-8-sig')

def method(source,name):
    start=source.index('        '+name)
    body=source.index('{',start);depth=1;end=body+1
    while depth:
        if source[end]=='{':depth+=1
        if source[end]=='}':depth-=1
        end+=1
    return source[start:end]

prefix='''using System.Net;
using System.Net.Sockets;
namespace Rocket_Swap;
internal static class Program {
 public static void Main(string[] args) {
  TitleCatalogProxy.DirectoryPath=args[0];
  using(var newerSession=TitleProxySessionLease.TryAcquire(args[0])) {
   if(newerSession==null)throw new Exception("Fixture lease unavailable");
   TitleCatalogProxy.Stop();
   TitleCatalogProxy.CleanupStale();
   if(!TitleCatalogProxy.HostsPresent || TitleCatalogProxy.Cleanups!=0)
    throw new Exception("Retired cleanup removed a newer session's hosts/certificate state");
  }
  TitleCatalogProxy.CleanupStale();
  if(TitleCatalogProxy.Cleanups!=1)throw new Exception("Orphan cleanup failed after session owner exited");
  Console.WriteLine("PASS: actual Stop/CleanupStale protect the newer owner and still recover an orphan");
 }
}
internal static class GameSessionGuard {public static bool IsRunning()=>false;public static void RequireClosed(){}}
internal sealed class CatalogProxyConfig {}
internal static class TitleCatalogProxy {
 public static string DirectoryPath="";
 private static string DataDirectory=>DirectoryPath;
 private static string CertificateMarkerPath=>Path.Combine(DirectoryPath,"absent-marker");
 private const int HttpsPort=0;
 private static readonly object LifecycleLock=new();
 private static bool started=false;
 private static TitleProxySessionLease? sessionLease=null;
 private static Task? acceptLoop;
 private static Action<string,bool>? activeLog;
 private static CatalogProxyConfig activeConfig=new();
 public static bool HostsPresent=true;public static int Cleanups;
 private static bool HostsContainsManagedBlock()=>HostsPresent;
 private static void RemoveManagedHostsBlock(){HostsPresent=false;}
 private static void FlushDnsCache(){}
 private static void TryStopListener(){}
 private static void DisposeNetworkState(){}
 private static void CleanupStaleCore(bool throwOnFailure){Cleanups++;HostsPresent=false;}
 private static void Log(string message,bool error){}
'''
records=[]
for label,source in [('before',baseline),('after',fixed)]:
    target=work/('cleanup-'+label);target.mkdir(exist_ok=True)
    methods=[method(source,'internal static void Stop('),method(source,'internal static void CleanupStale(')]
    if label=='after':methods.append(method(source,'private static bool HasExternalCatalogListener('))
    (target/'Program.cs').write_text(prefix+'\n'.join(methods)+'\n}\n')
    lease=html.escape(str(root/'tools/TitleProxyHost/TitleProxySessionLease.cs'),quote=True)
    (target/'Tests.csproj').write_text('<Project Sdk="Microsoft.NET.Sdk"><PropertyGroup><OutputType>Exe</OutputType><TargetFramework>net10.0-windows</TargetFramework><ImplicitUsings>enable</ImplicitUsings><Nullable>enable</Nullable></PropertyGroup><ItemGroup><Compile Include="'+lease+'" Link="TitleProxySessionLease.cs" /></ItemGroup></Project>')
    run=subprocess.run(['dotnet','run','--project',str(target/'Tests.csproj'),'-c','Release','--',str(target/'fixture')],capture_output=True,text=True,timeout=120)
    if label=='before':assert run.returncode!=0 and 'Retired cleanup removed a newer session' in run.stderr,run.stdout+run.stderr
    else:assert run.returncode==0,run.stdout+run.stderr
    records.append(dict(source=label,exitCode=run.returncode,expectedOutcomeConfirmed=True))
    print('PASS:',label,'actual cleanup methods reproduced the expected ownership outcome.',flush=True)
(work/'cleanup-verification.json').write_text(json.dumps(records,indent=2))
