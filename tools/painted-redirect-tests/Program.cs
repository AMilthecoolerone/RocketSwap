using System.Security.Cryptography;
using System.Text.Json;
using RocketRedirect;

string source = Path.GetFullPath(args[0]);
string fixture = Path.GetFullPath(args[1]);
string cooked = Path.Combine(fixture, "CookedPCConsole");
string stateRoot = Path.Combine(fixture, "State");
Directory.CreateDirectory(cooked);
foreach (string file in new[] { "TAGame.upk", "skin_grain_lightning_SF.upk", "Skin_bartees_SF.upk", "Boost_Standard_SF.upk", "Boost_Sparkles_SF.upk", "Boost_HolyLight_SF.upk" })
    File.Copy(Path.Combine(source, file), Path.Combine(cooked, file), true);
var keys = File.ReadLines(Path.Combine(AppContext.BaseDirectory, "keys.txt"))
    .Select(line => { try { return Convert.FromBase64String(line.Trim()); } catch { return Array.Empty<byte>(); } })
    .Where(key => key.Length is 16 or 24 or 32).ToList();
using var catalogDocument = JsonDocument.Parse(File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "items.json")));
var catalog = catalogDocument.RootElement.GetProperty("Items").Deserialize<List<CatalogItem>>(EmbeddedData.JsonOptions())!;
CatalogItem Item(int id) => catalog.Single(item => item.Id == id);
string Hash(string file) => Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(file)));
var originals = Directory.GetFiles(cooked).ToDictionary(Path.GetFileName, Hash);
// Reproduce the frozen helper's format mismatch independently of redirects.
var broken = Path.Combine(fixture, "LegacyPaintedAffluenter.upk");
// The existing helper still writes legacy records; retain this exact output as
// a rejection fixture. Compatibility must be checked against the source format.
var start = new System.Diagnostics.ProcessStartInfo(Path.Combine(AppContext.BaseDirectory, "RocketRedirectHelper.exe")) {
    UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true
};
foreach (string argument in new[] { "paint", "--tagame", Path.Combine(cooked, "TAGame.upk"),
    "--input", Path.Combine(cooked, "Skin_bartees_SF.upk"), "--output", broken, "--paint", "Blue_00", "--slot", "Decal",
    "--keys", Path.Combine(AppContext.BaseDirectory, "Resources", "keys.txt"), "--temp", Path.Combine(fixture, "RawPaint") }) start.ArgumentList.Add(argument);
using (var process = System.Diagnostics.Process.Start(start)!) {
    var stdout = process.StandardOutput.ReadToEndAsync();
    var stderr = process.StandardError.ReadToEndAsync();
    if (!process.WaitForExit(240000)) { process.Kill(true); throw new Exception("Paint fixture timed out."); }
    if (process.ExitCode != 0) throw new Exception(stdout.GetAwaiter().GetResult() + stderr.GetAwaiter().GetResult());
}
string pristineAffluenter = Path.Combine(cooked, "Skin_bartees_SF.upk");
if (RocketSwapRedirect.EncryptedPackageLayout.RecordWidth(pristineAffluenter, keys) != 36 ||
    RocketSwapRedirect.EncryptedPackageLayout.RecordWidth(broken, keys) != 24)
    throw new Exception("Crash fixture no longer reproduces the 36 -> 24 record mismatch.");
try { RocketSwapRedirect.EncryptedPackageLayout.Validate(pristineAffluenter, broken, keys);
    throw new Exception("Hash-valid but game-incompatible paint was accepted.");
} catch (InvalidDataException error) when (error.Message.Contains("differs")) { }
Console.WriteLine("PASS: exact Sky Blue Affluenter legacy format mismatch is reproduced and rejected.");
var old = new RocketRedirect.RedirectEngine(keys, stateRoot, enforceGameClosed: false);
var blue = old.GetPaints(cooked).Single(paint => paint.Internal == "Blue_00");
old.Apply(cooked, Item(4292), Item(7598), false, blue);
if (old.LoadState().AuxiliaryFiles.Single().Kind != "isolated-paint") throw new Exception("Legacy fixture is not isolated.");

var current = new RocketSwapRedirect.RedirectEngine(keys, stateRoot, enforceGameClosed: false);
var migrated = current.Apply(cooked, Item(4292), Item(7598), false, blue).State;
if (migrated.CurrentHash == migrated.BaseHash || migrated.AuxiliaryFiles.Single().RelativePath != "Skin_bartees_SF.upk")
    throw new Exception("Painted decal did not use the central donor redirect.");
if (Hash(Path.Combine(cooked, "skin_grain_lightning_SF.upk")) != originals["skin_grain_lightning_SF.upk"])
    throw new Exception("Legacy replacement target was not restored.");
RocketSwapRedirect.EncryptedPackageLayout.Validate(migrated.AuxiliaryFiles.Single().BaseBackupPath,
    Path.Combine(cooked, "Skin_bartees_SF.upk"), keys);
Console.WriteLine("PASS: legacy isolated state migrates to a real ProductAsset redirect and restores the original target.");

current.Apply(cooked, Item(63), Item(62), false, blue);
foreach (var auxiliary in current.LoadState().AuxiliaryFiles)
    RocketSwapRedirect.EncryptedPackageLayout.Validate(auxiliary.BaseBackupPath, Path.Combine(cooked, auxiliary.RelativePath), keys);
if (current.LoadState().Active.Count != 2 || Hash(Path.Combine(cooked, "Boost_Sparkles_SF.upk")) == originals["Boost_Sparkles_SF.upk"])
    throw new Exception("Combined Sparkles paint was not applied.");
if (Hash(Path.Combine(cooked, "Boost_Standard_SF.upk")) != originals["Boost_Standard_SF.upk"])
    throw new Exception("Boost target package was replaced instead of redirected.");
File.Copy(Path.Combine(cooked, "TAGame.upk"), Path.Combine(fixture, "CombinedTAGame.upk"), true);
File.Copy(Path.Combine(cooked, "Skin_bartees_SF.upk"), Path.Combine(fixture, "PaintedAffluenter.upk"), true);
File.Copy(Path.Combine(cooked, "Boost_Sparkles_SF.upk"), Path.Combine(fixture, "PaintedSparkles.upk"), true);
string repairedPaint = Path.Combine(fixture, "PaintedAffluenter.upk");
string paintedHash = Hash(repairedPaint);
RocketSwapRedirect.EncryptedPackageLayout.Preserve(migrated.AuxiliaryFiles.Single().BaseBackupPath, repairedPaint, keys);
if (Hash(repairedPaint) != paintedHash) throw new Exception("Package layout preservation is not idempotent.");
string truncatedPaint = Path.Combine(fixture, "TruncatedAffluenter.upk");
File.WriteAllBytes(truncatedPaint, File.ReadAllBytes(repairedPaint)[..^1]);
try { RocketSwapRedirect.EncryptedPackageLayout.Validate(migrated.AuxiliaryFiles.Single().BaseBackupPath, truncatedPaint, keys);
    throw new Exception("Truncated paint package was accepted.");
} catch (InvalidDataException) { }
Console.WriteLine("PASS: painted Affluenter and Sparkles coexist through donor redirects; both original target packages stay untouched.");
Console.WriteLine("PASS: generated Affluenter and Sparkles retain installed chunk formats and every block decompresses within its declared bounds.");

var paintedHashes = current.LoadState().AuxiliaryFiles.ToDictionary(a => a.RelativePath, a => Hash(Path.Combine(cooked, a.RelativePath)));
current.PrepareLocalTitles(cooked);
string titleHash = current.LoadState().CurrentHash;
current.PrepareLocalTitles(cooked);
if (current.LoadState().CurrentHash != titleHash || current.LoadState().Active.Count(RocketSwapRedirect.RedirectEngine.IsTitleRuntime) != 1)
    throw new Exception("Repeated title preparation changed bytes or duplicated the session rule.");
current.Apply(cooked, Item(4292), Item(7598), false, blue);
if (!current.LoadState().Active.Any(RocketSwapRedirect.RedirectEngine.IsTitleRuntime))
    throw new Exception("An item rebuild discarded the title session.");
foreach (var entry in paintedHashes)
    if (Hash(Path.Combine(cooked, entry.Key)) != entry.Value) throw new Exception("Title session changed painted donor: " + entry.Key);
Console.WriteLine("PASS: title session survives item rebuilds, remains idempotent, and preserves both painted donor packages.");

// A second target cannot silently repaint a donor already used by another swap.
try {
    current.Apply(cooked, Item(44), Item(62), false, blue);
    throw new Exception("Conflicting donor paint was accepted.");
} catch (InvalidOperationException error) when (error.Message.Contains("cannot be shared")) { }
if (current.LoadState().Active.Count(m => !RocketSwapRedirect.RedirectEngine.IsTitleRuntime(m)) != 2 || !current.LoadState().Active.Any(RocketSwapRedirect.RedirectEngine.IsTitleRuntime)) throw new Exception("Failed apply changed committed state.");
current.RestoreAll();
foreach (var entry in originals)
    if (Hash(Path.Combine(cooked, entry.Key!)) != entry.Value) throw new Exception("Restore differed: " + entry.Key);
Console.WriteLine("PASS: donor conflicts are rejected without a commit; all six originals restore byte-for-byte.");
