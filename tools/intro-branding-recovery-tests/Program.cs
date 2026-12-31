using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

// Restores fixture files in a temporary folder. Never touches the real game cache.
string root = Path.Combine(Path.GetTempPath(), "RocketSwap-intro-recovery-test-" + Guid.NewGuid().ToString("N"));
string cache = Path.Combine(root, "TAGame", "Cache", "WebCache"), intro = Path.Combine(root, "IntroLogo");
string backups = Path.Combine(intro, "TransactionOriginal"), marker = Path.Combine(intro, "installed.json");
string Hash(string text) => Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(text))).ToLowerInvariant();
string Live(string name) => Path.Combine(cache, name);
void Assert(bool value, string message) { if (!value) throw new Exception(message); }
void Begin(params string[] names)
{
    if (Directory.Exists(root)) Directory.Delete(root, true);
    Directory.CreateDirectory(cache); Directory.CreateDirectory(backups);
    foreach (string name in names)
    {
        File.WriteAllText(Live(name), "branded " + name);
        File.WriteAllText(Path.Combine(backups, name), "original " + name);
    }
    File.WriteAllText(marker, JsonSerializer.Serialize(new { webCache = cache, files = names.Select(name => new {
        name, originalSha256 = Hash("original " + name), installedSha256 = Hash("branded " + name) }) }));
}
void MustFail(string message)
{
    bool failed = false;
    try { IntroBrandingRecovery.Restore(intro); }
    catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException) { failed = true; }
    Assert(failed && File.Exists(marker), message);
}

try
{
    // Issues 219 and 221: the game downloaded a newer picture over one branded file.
    Begin("logo", "event");
    File.WriteAllText(Live("logo"), "new season picture");
    IntroBrandingRecovery.Restore(intro);
    Assert(File.ReadAllText(Live("logo")) == "new season picture", "The game's newer picture was overwritten.");
    Assert(File.ReadAllText(Live("event")) == "original event", "The other branded picture was not restored.");
    Assert(!File.Exists(marker) && !Directory.Exists(backups), "A finished recovery was left behind.");

    Begin("logo"); File.Delete(Live("logo"));
    IntroBrandingRecovery.Restore(intro);
    Assert(!File.Exists(Live("logo")) && !File.Exists(marker), "A deleted cache entry was not treated as clean.");

    Begin("logo"); File.WriteAllText(Path.Combine(backups, "logo"), "damaged");
    MustFail("A damaged backup was accepted.");
    Assert(File.ReadAllText(Live("logo")) == "branded logo", "A damaged backup replaced the live file.");

    Begin("logo");
    using (new FileStream(Live("logo"), FileMode.Open, FileAccess.Read, FileShare.None))
        MustFail("An unreadable file was treated as the game's own.");
    IntroBrandingRecovery.Restore(intro);
    Assert(File.ReadAllText(Live("logo")) == "original logo" && !File.Exists(marker), "Recovery did not finish on retry.");

    Console.WriteLine("PASS: start-screen recovery keeps newer game pictures, restores branded ones, and keeps unfinished recoveries.");
}
finally { if (Directory.Exists(root)) Directory.Delete(root, true); }
