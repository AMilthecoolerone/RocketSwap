string root = Path.Combine(Path.GetTempPath(), "RocketSwap.GateTest", Guid.NewGuid().ToString("N"));
using var release = new ManualResetEventSlim();
using var entered = new ManualResetEventSlim();
Exception? workerError = null;
var owner = new Thread(() => {
    try {
        using var gate = new SwapperOperationGate(root);
        entered.Set();
        if (!release.Wait(TimeSpan.FromSeconds(5))) throw new Exception("Owner was not released.");
    } catch (Exception error) { workerError = error; entered.Set(); }
});
owner.Start();
if (!entered.Wait(TimeSpan.FromSeconds(5))) throw new Exception("Owner did not enter.");
try {
    using var blocked = new SwapperOperationGate(Path.Combine(root, "."), TimeSpan.FromMilliseconds(100));
    throw new Exception("Concurrent transaction was admitted.");
} catch (TimeoutException) { }
// Independent fixture journals must not block each other.
using (var independent = new SwapperOperationGate(root + "-other", TimeSpan.FromSeconds(1))) { }
release.Set();
if (!owner.Join(TimeSpan.FromSeconds(5)) || workerError is not null)
    throw new Exception("Owner failed.", workerError);
using (var successor = new SwapperOperationGate(root, TimeSpan.FromSeconds(1))) { }

// A killed/crashed helper must not permanently strand the transaction gate.
SwapperOperationGate? abandoned = null;
var crashed = new Thread(() => abandoned = new SwapperOperationGate(root));
crashed.Start();
if (!crashed.Join(TimeSpan.FromSeconds(5))) throw new Exception("Crash fixture did not exit.");
using (var recovered = new SwapperOperationGate(root, TimeSpan.FromSeconds(1))) { }
GC.KeepAlive(abandoned);
Console.WriteLine("Swap transaction gate checks passed: serialization, independent journals, release and abandoned-owner recovery.");
