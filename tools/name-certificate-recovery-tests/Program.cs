using System.Reflection;
using System.Runtime.Loader;
const BindingFlags flags = BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Static;
string assemblyPath = Path.GetFullPath(args[0]), root = Path.GetFullPath(args[1]);
Directory.CreateDirectory(root);
AssemblyLoadContext.Default.Resolving += (_, name) => {
    string file = Path.Combine(Path.GetDirectoryName(assemblyPath), name.Name + ".dll");
    return File.Exists(file) ? AssemblyLoadContext.Default.LoadFromAssemblyPath(file) : null;
};
var assembly = Assembly.LoadFrom(assemblyPath);
bool Signature(MethodInfo m, Type result, params Type[] parameters) => m.ReturnType == result && m.GetParameters().Select(p => p.ParameterType).SequenceEqual(parameters);
bool ProtectsIdentity(MethodInfo method) {
    if (!Signature(method, typeof(void), typeof(string))) return false;
    byte[] il = method.GetMethodBody()?.GetILAsByteArray() ?? Array.Empty<byte>();
    for (int i = 0; i + 4 < il.Length; i++) {
        if (il[i] != 0x28) continue;
        try {
            var target = method.Module.ResolveMethod(BitConverter.ToInt32(il, i + 1));
            if (target?.DeclaringType?.FullName == "System.Security.Cryptography.ProtectedData" && target.Name == "Protect") return true;
        } catch (ArgumentException) { }
    }
    return false;
}
var identityType = assembly.GetTypes().Single(t => t.GetMethods(flags).Any(ProtectsIdentity));
string path = Path.Combine(root, "identity.dpapi"), marker = Path.Combine(root, "ownership.thumbprint");
byte[] original = Enumerable.Range(0, 64).Select(i => (byte)i).ToArray();
void Check(bool ok, string message) { if (!ok) throw new Exception(message); }
if (args.Length == 3 && args[2] == "before") {
    File.WriteAllBytes(path, original);
    bool reproduced = false;
        foreach (var method in identityType.GetMethods(flags).Where(m => Signature(m, typeof(void), typeof(string), typeof(string)))) {
            try { method.Invoke(null, new object[] { path, marker }); }
            catch (TargetInvocationException e) when (e.InnerException is InvalidOperationException && e.InnerException.Message == "The saved certificate has no ownership marker.") { reproduced = true; }
        }
    Check(reproduced && File.ReadAllBytes(path).SequenceEqual(original) && !File.Exists(marker), "Original missing-marker failure was not reproduced");
    Console.WriteLine("PASS: original packaged helper reproduces missing ownership-marker failure on a synthetic saved identity; no certificate or proxy changes.");
    return;
}
var store = identityType;
var prepare = store.GetMethods(flags).Single(m => Signature(m, typeof(bool), typeof(string), typeof(string)));
var load = store.GetMethods(flags).Single(m => Signature(m, typeof(void), typeof(string), typeof(string)));
bool Prepare() => (bool)prepare.Invoke(null, new object[] { path, marker });
Check(!Prepare() && !Directory.Exists(Path.Combine(root, "Recovery")), "Empty profile created unnecessary recovery state");
File.WriteAllBytes(path, original);
// Cleanup/loading must still refuse the orphan; only startup may retire it.
try { load.Invoke(null, new object[] { path, marker }); throw new Exception("Strict ownership guard was bypassed"); }
catch (TargetInvocationException e) when (e.InnerException is InvalidOperationException && e.InnerException.Message.Contains("ownership marker")) { }
Check(Prepare(), "Orphan was not retired at startup");
string[] backups = Directory.GetFiles(Path.Combine(root, "Recovery"));
Check(backups.Length == 1 && File.ReadAllBytes(backups[0]).SequenceEqual(original), "Encrypted orphan was not preserved exactly");
Check(!File.Exists(path) && !File.Exists(marker) && !Prepare(), "Orphan handling adopted identity, fabricated ownership or was not idempotent");
// A marker's presence keeps the strict verification path, even if malformed.
File.WriteAllBytes(path, original); File.WriteAllText(marker, "unverified-marker");
Check(!Prepare() && File.ReadAllBytes(path).SequenceEqual(original) && File.ReadAllText(marker) == "unverified-marker", "Existing marked identity was changed");
Check(Directory.GetFiles(Path.Combine(root, "Recovery")).Length == 1, "Marked identity was moved unexpectedly");
Console.WriteLine("PASS: packaged startup recovery preserves orphan bytes, never invents ownership, retains strict Load guard, is idempotent, and leaves marked identities untouched. No trust store, listener or Windows proxy changed.");
