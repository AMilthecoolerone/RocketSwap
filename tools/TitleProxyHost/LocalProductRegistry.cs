using System;
using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Linq;
using Newtonsoft.Json.Linq;

namespace Rocket_Swap;

internal static class LocalProductRegistry
{
    internal static void RecordSession(string path, System.Collections.Generic.IEnumerable<JObject> products)
    {
        string lockPath = Path.Combine(Path.GetDirectoryName(Path.GetFullPath(path))!, "session-cleanup.lock");
        string identity = string.Concat(lockPath.Select(c => c >= 'a' && c <= 'z' ? (char)(c - 32) : c));
        using var sessionGate = new Mutex(false, "Local\\RocketSwapInventory-" +
            Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(identity))));
        bool held = false;
        try {
        try { held = sessionGate.WaitOne(TimeSpan.FromSeconds(30)); } catch (AbandonedMutexException) { held = true; }
        if (!held) throw new IOException("Inventory session cleanup is still running. Retry after it finishes.");
        string ledger = Path.Combine(Path.GetDirectoryName(Path.GetFullPath(path))!, "local-product-session.json");
        JObject[] delivered = products.Where(item => item.Value<int>("ProductID") > 0 &&
            Guid.TryParseExact(item.Value<string>("InstanceID"), "N", out _)).ToArray();
        if (delivered.Length == 0) return;
        var existing = Read(ledger).OfType<JObject>().Select(item => item.Value<string>("InstanceID"))
            .ToHashSet(StringComparer.OrdinalIgnoreCase);
        if (delivered.All(item => existing.Contains(item.Value<string>("InstanceID")))) return;
        Update(ledger, records => {
            var known = records.OfType<JObject>().Select(item => item.Value<string>("InstanceID"))
                .ToHashSet(StringComparer.OrdinalIgnoreCase);
            foreach (var item in delivered)
                if (known.Add(item.Value<string>("InstanceID"))) records.Add(item.DeepClone());
        });
        } finally { if (held) sessionGate.ReleaseMutex(); }
    }

    internal static JArray Read(string path) => Update(path, null);

    internal static JArray Update(string path, Action<JArray> edit)
    {
        string identity = string.Concat(Path.GetFullPath(path).Select(c => c >= 'a' && c <= 'z' ? (char)(c - 32) : c));
        using var gate = new Mutex(false, "Local\\RocketSwapInventory-" +
            Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(identity))));
        bool acquired = false;
        try {
            try { acquired = gate.WaitOne(TimeSpan.FromSeconds(30)); }
            catch (AbandonedMutexException) { acquired = true; }
            if (!acquired) throw new IOException("Local inventory is busy. Please retry.");
            JArray items = null;
            Exception invalid = null;
            foreach (string candidate in new[] { path, path + ".bak" }) {
                if (!File.Exists(candidate)) continue;
                try { items = JArray.Parse(File.ReadAllText(candidate)); break; }
                catch (Exception error) when (error is IOException || error is Newtonsoft.Json.JsonException) { invalid = error; }
            }
            if (items == null && invalid != null)
                throw new IOException("Local inventory could not be read. Its files were preserved for recovery.", invalid);
            items ??= new JArray();
            if (edit == null) {
                if (File.Exists(path) && !File.Exists(path + ".bak")) File.Copy(path, path + ".bak");
                return items;
            }
            edit(items);
            Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(path))!);
            string stage = path + ".write-" + Guid.NewGuid().ToString("N");
            try {
                using (var stream = new FileStream(stage, FileMode.CreateNew, FileAccess.Write, FileShare.None)) {
                    byte[] data = Encoding.UTF8.GetBytes(items.ToString(Newtonsoft.Json.Formatting.None));
                    stream.Write(data); stream.Flush(true);
                }
                // Store a valid recovery copy even when upgrading a registry
                // whose current file was damaged. Never back up damaged JSON.
                if (File.Exists(path)) {
                    try { JArray.Parse(File.ReadAllText(path)); File.Copy(path, path + ".bak", true); }
                    catch (Newtonsoft.Json.JsonException) { }
                }
                File.Move(stage, path, true);
                string backupStage = stage + ".bak";
                try { File.Copy(path, backupStage); File.Move(backupStage, path + ".bak", true); }
                finally { if (File.Exists(backupStage)) File.Delete(backupStage); }
            } finally { if (File.Exists(stage)) File.Delete(stage); }
            return items;
        } finally { if (acquired) gate.ReleaseMutex(); }
    }
}
