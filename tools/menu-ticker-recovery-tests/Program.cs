using RocketSwap;
using System.Security.Cryptography;

string root = Path.Combine(args.Length>0?Path.GetFullPath(args[0]):Path.GetTempPath(), "RocketSwap-menu-recovery-test-" + Guid.NewGuid().ToString("N"));
string cooked = Path.Combine(root, "game", "TAGame", "CookedPCConsole");
Directory.CreateDirectory(cooked);
string live = Path.Combine(cooked, "GFxShell_SF.upk"), backup = Path.Combine(root, "original.upk");
byte[] original = Enumerable.Range(0, 65536).Select(i => (byte)(i % 251)).ToArray();
byte[] patched = original.Reverse().ToArray();
byte[] updated = new byte[] { 42, 29, 9 };
string Hash(byte[] value) => Convert.ToHexString(SHA256.HashData(value));
void Assert(bool value, string message) { if (!value) throw new Exception(message); }
void Restore(Action? guard = null) => MenuTickerRecovery.RestoreVerified(cooked, backup, Hash(original), Hash(patched), guard ?? (() => { }));
void MustFail(Action run) { bool failed = false; try { run(); } catch (IOException) { failed = true; } catch (InvalidOperationException) { failed = true; } Assert(failed, "Unsafe restore was accepted."); }

var update60 = MenuTickerRecovery.RevisionFor(MenuTickerRecovery.Update60TickerHash);
Assert(update60.Original == MenuTickerRecovery.Update60OriginalHash && update60.Ticker == MenuTickerRecovery.Update60TickerHash,
    "Update60.1 restoration selected another revision's backup.");
foreach (var revision in new[] {
    (MenuTickerRecovery.OriginalHash, MenuTickerRecovery.TickerHash),
    (MenuTickerRecovery.CurrentOriginalHash, MenuTickerRecovery.CurrentTickerHash),
    (MenuTickerRecovery.UpdatedOriginalHash, MenuTickerRecovery.UpdatedTickerHash) })
    Assert(MenuTickerRecovery.RevisionFor(revision.Item2).Original == revision.Item1, "An earlier menu revision lost its recovery mapping.");

if (args.Length == 3) {
    string stock = Path.GetFullPath(args[1]), ticker = Path.GetFullPath(args[2]);
    Assert(MenuTickerRecovery.Hash(stock) == update60.Original && MenuTickerRecovery.Hash(ticker) == update60.Ticker,
        "The real Update60.1 menu fixtures do not match their verified hashes.");
    File.Copy(stock, backup, true); File.Copy(ticker, live, true);
    MenuTickerRecovery.RestoreVerified(cooked, backup, update60.Original, update60.Ticker, () => { });
    Assert(MenuTickerRecovery.Hash(live) == update60.Original, "The real new menu did not restore exactly.");
    MenuTickerRecovery.RestoreVerified(cooked, backup, update60.Original, update60.Ticker, () => { });
    Assert(MenuTickerRecovery.Hash(live) == update60.Original, "Repeated real new-menu recovery changed the original.");
    Console.WriteLine("PASS: actual Update60.1 ticker restores its own exact original, with repeated cleanup unchanged.");
}

File.WriteAllBytes(backup, original); File.WriteAllBytes(live, patched);
Restore(); Assert(File.ReadAllBytes(live).SequenceEqual(original), "Original menu was not restored exactly.");
Restore(); Assert(File.ReadAllBytes(live).SequenceEqual(original), "Repeated restore changed the original.");
File.WriteAllBytes(live, updated); File.WriteAllBytes(backup, updated);
Restore(); Assert(File.ReadAllBytes(live).SequenceEqual(updated), "A game update was overwritten.");
File.WriteAllBytes(live, patched);
MustFail(() => Restore()); Assert(File.ReadAllBytes(live).SequenceEqual(patched), "Invalid backup changed the live file.");
File.WriteAllBytes(backup, original);
MustFail(() => Restore(() => throw new InvalidOperationException("Game running")));
Assert(File.ReadAllBytes(live).SequenceEqual(patched), "Running-game guard changed the menu.");
int calls = 0;
MustFail(() => Restore(() => { if (++calls == 2) throw new InvalidOperationException("Game started while staging"); }));
Assert(File.ReadAllBytes(live).SequenceEqual(patched), "Late game start was ignored.");
calls = 0;
MustFail(() => Restore(() => { if (++calls == 2) File.WriteAllBytes(live, updated); }));
Assert(File.ReadAllBytes(live).SequenceEqual(updated), "Concurrent file change was overwritten.");
Assert(!Directory.EnumerateFiles(cooked, "*.tmp").Any(), "Recovery staging files were left behind.");
Assert(!MenuTickerRecovery.ShouldRestore(true, false, true, TimeSpan.FromMinutes(5)), "Watcher restores while game runs.");
Assert(!MenuTickerRecovery.ShouldRestore(false, true, false, TimeSpan.FromSeconds(10)), "Watcher restores before launch.");
Assert(MenuTickerRecovery.ShouldRestore(false, true, true, TimeSpan.FromSeconds(10)), "Game exit was not handled.");
Assert(MenuTickerRecovery.ShouldRestore(false, false, false, TimeSpan.FromSeconds(10)), "App exit before launch was not handled.");
Assert(MenuTickerRecovery.ShouldRestore(false, true, false, TimeSpan.FromMinutes(2)), "Abandoned launch was not handled.");
Assert(!MenuTickerRecovery.ShouldRestore(false, true, true, TimeSpan.FromSeconds(12), TimeSpan.FromSeconds(11)), "Epic startup gap triggered restoration.");
Assert(MenuTickerRecovery.ShouldRestore(false, true, true, TimeSpan.FromSeconds(22), TimeSpan.FromSeconds(11)), "Sustained game exit was not handled.");
Console.WriteLine("PASS: exact/idempotent menu restore, game updates retained, bad backup refused, running/late game guards, concurrent edit retained, watcher lifecycle.");
