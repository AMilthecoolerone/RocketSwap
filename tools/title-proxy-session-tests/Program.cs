using System.Diagnostics;
using System.Reflection;
using Rocket_Swap;

if(args.Length==3 && args[0]=="--hold") {
    using var held=TitleProxySessionLease.TryAcquire(args[1]) ?? throw new Exception("Child could not own fixture.");
    File.WriteAllText(args[2],"ready");
    Console.ReadLine();
    return;
}
Func<string,IDisposable?> acquire=directory=>TitleProxySessionLease.TryAcquire(directory);
string root=Path.GetFullPath(args[0]);
if(args.Length==3 && args[0]=="--assembly") {
    string assemblyPath=Path.GetFullPath(args[1]);
    System.Runtime.Loader.AssemblyLoadContext.Default.Resolving+=(_,name)=> {
        string candidate=Path.Combine(Path.GetDirectoryName(assemblyPath)!,name.Name+".dll");
        return File.Exists(candidate)?Assembly.LoadFrom(candidate):null;
    };
    const BindingFlags members=BindingFlags.Public|BindingFlags.NonPublic|BindingFlags.Static|BindingFlags.Instance;
    var assembly=Assembly.LoadFrom(assemblyPath);
    var lease=assembly.GetTypes().Single(t=>typeof(IDisposable).IsAssignableFrom(t) &&
        t.GetConstructors(members).Any(c=>c.GetParameters().Select(p=>p.ParameterType).SequenceEqual(new[]{typeof(FileStream)})));
    var method=lease.GetMethods(members).Single(m=>m.IsStatic && m.ReturnType==lease &&
        m.GetParameters().Select(p=>p.ParameterType).SequenceEqual(new[]{typeof(string)}));
    acquire=directory=>(IDisposable?)method.Invoke(null,new object[]{directory});
    root=Path.GetFullPath(args[2]);
}
Directory.CreateDirectory(root);
void Check(bool value,string message){if(!value)throw new Exception(message);}
var first=acquire(root);
Check(first!=null,"Initial session could not acquire ownership.");
using(var duplicate=acquire(root))Check(duplicate==null,"Second owner acquired an active session.");
Task.Run(()=>first!.Dispose()).GetAwaiter().GetResult();
using(var replacement=acquire(root))Check(replacement!=null,"Cleanup from another thread failed to release ownership.");
var start=new ProcessStartInfo(Environment.ProcessPath!){UseShellExecute=false,CreateNoWindow=true,RedirectStandardInput=true};
if(string.Equals(Path.GetFileNameWithoutExtension(Environment.ProcessPath),"dotnet",StringComparison.OrdinalIgnoreCase))start.ArgumentList.Add(Assembly.GetExecutingAssembly().Location);
string ready=Path.Combine(root,"child-ready");
start.ArgumentList.Add("--hold");start.ArgumentList.Add(root);start.ArgumentList.Add(ready);
using var child=Process.Start(start) ?? throw new Exception("Fixture child did not start.");
try {
    var timer=Stopwatch.StartNew();
    while(!File.Exists(ready) && !child.HasExited && timer.Elapsed<TimeSpan.FromSeconds(10))Thread.Sleep(20);
    Check(File.Exists(ready)&&!child.HasExited,"Fixture child did not acquire ownership.");
    string hostsFixture=Path.Combine(root,"hosts-fixture");File.WriteAllText(hostsFixture,"new session redirect");
    using(var retiredWatcher=acquire(root)) {
        if(retiredWatcher!=null)File.WriteAllText(hostsFixture,"removed by retired watcher");
    }
    Check(File.ReadAllText(hostsFixture)=="new session redirect","Retired cleanup changed a newer process's session.");
    child.Kill();Check(child.WaitForExit(5000),"Fixture child did not exit.");
    using var recovered=acquire(root);
    Check(recovered!=null,"A crashed process retained session ownership.");
    Console.WriteLine("PASS: exclusive ownership, cross-thread cleanup, real cross-process handoff protection and OS recovery after a fixture crash. No game, hosts or certificates were changed.");
} finally {if(!child.HasExited){child.Kill();child.WaitForExit();}}
