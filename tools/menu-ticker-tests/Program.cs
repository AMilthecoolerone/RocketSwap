using RocketSwap;

string root = Path.GetFullPath(args[0]);
string originals = Path.GetFullPath(args[1]);
string assets = Path.GetFullPath(args[2]);
string cooked = Path.Combine(root, "TAGame", "CookedPCConsole");
Directory.CreateDirectory(cooked);
string live = Path.Combine(cooked, "GFxShell_SF.upk");
foreach (var revision in new[] {
    (Original: MenuTickerRecovery.OriginalHash, Ticker: MenuTickerRecovery.TickerHash,
        File: "LegacyTicker.upk", Backup: "LegacyOriginal.upk"),
    (Original: MenuTickerRecovery.CurrentOriginalHash, Ticker: MenuTickerRecovery.CurrentTickerHash,
        File: "CurrentTicker.upk", Backup: "CurrentOriginal.upk"),
    (Original: MenuTickerRecovery.UpdatedOriginalHash, Ticker: MenuTickerRecovery.UpdatedTickerHash,
        File: "UpdatedTicker.upk", Backup: "UpdatedOriginal.upk") })
{
    var selected = MenuTickerRecovery.RevisionFor(revision.Ticker);
    if (selected.Original != revision.Original || selected.Ticker != revision.Ticker)
        throw new Exception("Recovery selected another game revision's original menu.");
    string backup = Path.Combine(originals, revision.Backup);
    if (MenuTickerRecovery.Hash(backup) != revision.Original) throw new Exception("Unexpected menu fixture baseline.");
    File.Copy(Path.Combine(originals, revision.File), live, true);
    if (MenuTickerRecovery.Hash(live) != revision.Ticker) throw new Exception("Unexpected menu fixture banner.");
    MenuTickerRecovery.RestoreVerified(cooked, backup, revision.Original, revision.Ticker, () => {});
    if (MenuTickerRecovery.Hash(live) != revision.Original) throw new Exception("Menu restore did not preserve this game's exact original.");
    MenuTickerRecovery.RestoreVerified(cooked, backup, revision.Original, revision.Ticker, () => {});
    File.WriteAllText(live, "another tool's changes");
    string foreign = MenuTickerRecovery.Hash(live);
    MenuTickerRecovery.RestoreVerified(cooked, backup, revision.Original, revision.Ticker, () => {});
    if (MenuTickerRecovery.Hash(live) != foreign) throw new Exception("Menu restoration overwrote unrelated changes.");
    File.Copy(Path.Combine(originals, revision.File), live, true);
    try {
        MenuTickerRecovery.RestoreVerified(cooked, backup, revision.Original, revision.Ticker,
            () => throw new InvalidOperationException("running game"));
        throw new Exception("Menu restoration ignored the game guard.");
    } catch (InvalidOperationException error) when (error.Message == "running game") { }
}
if (MenuTickerRecovery.ShouldRestore(true, false, true, TimeSpan.FromMinutes(3)) ||
    !MenuTickerRecovery.ShouldRestore(false, true, true, TimeSpan.FromSeconds(20)))
    throw new Exception("Menu cleanup did not respect the active game session.");
Console.WriteLine("PASS: all three menu revisions restore exact originals; repeat cleanup, active game refusal and unrelated edits are preserved.");
