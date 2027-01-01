using Newtonsoft.Json;
using Newtonsoft.Json.Linq;
using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Collections.Specialized;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;

namespace Rocket_Swap;

internal sealed partial class ProductDeliveryRelay
{
    internal const string LocalDropInstancePrefix = "525344524f500001";
    private readonly object dropUnlockGate = new();
    private readonly ConcurrentDictionary<int, List<JObject>> cachedContainerDrops = new();

    internal static bool IsFakeDropProduct(int productId) => productId >= 5298 && productId <= 5303;

    internal static bool HasLocalDropInstancePrefix(string instanceId)
    {
        string normalized = (instanceId ?? "").Trim().Replace("-", "").ToLowerInvariant();
        return normalized.Length == 32 && normalized.StartsWith(LocalDropInstancePrefix, StringComparison.Ordinal);
    }

    internal static string CreateLocalDropInstanceId() =>
        LocalDropInstancePrefix + Guid.NewGuid().ToString("N").Substring(16);

    internal static bool MigrateLegacyDropIds(JArray registry)
    {
        if (registry == null || registry.Count == 0) return false;
        var used = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (JObject item in registry.OfType<JObject>())
        {
            string iid = (item.Value<string>("InstanceID") ?? "").Trim().Replace("-", "").ToLowerInvariant();
            if (iid.Length > 0) used.Add(iid);
        }

        bool changed = false;
        foreach (JObject item in registry.OfType<JObject>())
        {
            int pid = item.Value<int?>("ProductID") ?? 0;
            if (!IsFakeDropProduct(pid)) continue;
            string current = (item.Value<string>("InstanceID") ?? "").Trim().Replace("-", "").ToLowerInvariant();
            if (current.Length != 32 || !current.All(Uri.IsHexDigit)) continue;
            if (current.StartsWith(LocalDropInstancePrefix, StringComparison.Ordinal)) continue;

            string migrated = LocalDropInstancePrefix + current.Substring(16);
            while (!used.Add(migrated))
                migrated = CreateLocalDropInstanceId();
            item["InstanceID"] = migrated;
            changed = true;
        }
        return changed;
    }

    private static JArray NormalizeDropAttributesForStorage(JArray? source)
    {
        var attrs = new JArray();
        if (source == null) return attrs;
        foreach (JObject attr in source.OfType<JObject>())
        {
            var copy = (JObject)attr.DeepClone();
            if (string.Equals(copy.Value<string>("Key"), "Painted", StringComparison.OrdinalIgnoreCase))
            {
                var val = copy["Value"];
                if (val != null && val.Type != JTokenType.Integer && int.TryParse(val.ToString(), out int paintId))
                    copy["Value"] = paintId;
            }
            attrs.Add(copy);
        }
        return attrs;
    }

    private bool HasValidDropToken(NameValueCollection headers)
    {
        string expected = InventoryCapability();
        string provided = headers?["PsyInventoryToken"] ?? "";
        if (expected.Length < 16 || provided.Length != expected.Length) return false;
        return CryptographicOperations.FixedTimeEquals(
            Encoding.ASCII.GetBytes(expected),
            Encoding.ASCII.GetBytes(provided));
    }

    private void CacheContainerDropTableResponse(byte[] responseBody)
    {
        try
        {
            var doc = JObject.Parse(Encoding.UTF8.GetString(responseBody));
            if (doc["Result"] is not JObject result || result["ContainerDrops"] is not JArray tables) return;
            int count = 0;
            foreach (JObject entry in tables.OfType<JObject>())
            {
                int containerProductId = entry.Value<int?>("ProductID") ?? entry.Value<int?>("ProductId") ?? 0;
                if (containerProductId <= 0 || entry["Drops"] is not JArray dropArray) continue;
                var drops = new List<JObject>();
                foreach (JObject drop in dropArray.OfType<JObject>())
                {
                    int pid = drop.Value<int?>("ProductID") ?? drop.Value<int?>("ProductId") ?? 0;
                    if (pid <= 0 || pid == containerProductId) continue;
                    var attrs = NormalizeDropAttributesForStorage(drop["Attributes"] as JArray);
                    var item = new JObject { ["ProductID"] = pid, ["Attributes"] = attrs };
                    if (drop["SeriesID"]?.Type == JTokenType.Integer)
                        item["SeriesID"] = drop.Value<int>("SeriesID");
                    drops.Add(item);
                }
                if (drops.Count > 0)
                {
                    cachedContainerDrops[containerProductId] = drops;
                    count++;
                }
            }
            if (count > 0)
                log?.Invoke($"Drops: cached {count} container drop table(s).", false);
        }
        catch { }
    }

    private bool TryHandleLocalContainerUnlock(
        string service,
        NameValueCollection headers,
        byte[] requestBody,
        out int statusCode,
        out string psyTime,
        out string psySig,
        out byte[] responseBody)
    {
        statusCode = 200;
        psyTime = "";
        psySig = "";
        responseBody = Array.Empty<byte>();

        if (string.IsNullOrWhiteSpace(service)) return false;
        string svc = service.Split(' ', 2)[0];
        if (!svc.Equals("Products/UnlockContainer", StringComparison.OrdinalIgnoreCase)) return false;
        if (!HasValidDropToken(headers)) return false;

        JObject req;
        try { req = JObject.Parse(Encoding.UTF8.GetString(requestBody)); }
        catch { return false; }

        var requestedIds = (req["InstanceIDs"] as JArray)?
            .Select(t => (t?.ToString() ?? "").Trim().Replace("-", ""))
            .Where(s => s.Length > 0)
            .ToList() ?? new List<string>();
        if (requestedIds.Count == 0) return false;

        lock (dropUnlockGate)
        {
            var registry = !string.IsNullOrWhiteSpace(registryPath)
                ? LocalProductRegistry.Read(registryPath)
                : new JArray();

            var byInstance = new Dictionary<string, JObject>(StringComparer.OrdinalIgnoreCase);
            foreach (JObject item in registry.OfType<JObject>())
            {
                string iid = (item.Value<string>("InstanceID") ?? "").Trim().Replace("-", "");
                if (iid.Length > 0) byInstance[iid] = item;
            }

            // Only unlock containers that actually belong to RocketSwap's local spawned inventory.
            var matched = new List<(string InstanceId, int ProductId, int SeriesId)>();
            foreach (string id in requestedIds)
            {
                if (byInstance.TryGetValue(id, out JObject container))
                    matched.Add((id, container.Value<int?>("ProductID") ?? 0, container.Value<int?>("SeriesID") ?? 1));
            }
            if (matched.Count == 0) return false;

            long now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
            psyTime = now.ToString(CultureInfo.InvariantCulture);

            var drops = new List<JObject>();
            var consumedIds = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var catalog = LoadDropEquipableCatalog();
            foreach (var entry in matched)
            {
                List<JObject> pool = null;
                if (entry.ProductId > 0 && cachedContainerDrops.TryGetValue(entry.ProductId, out var cached))
                {
                    // Filter out any non-equipable items (e.g., Crates/Drops/mystery previews) from cached tables.
                    pool = cached.Where(d => catalog.EquipableIds.Contains(d.Value<int?>("ProductID") ?? 0)).ToList();
                }

                JObject chosen = null;
                bool canPaint = false;
                if (pool != null && pool.Count > 0)
                {
                    chosen = pool[RandomNumberGenerator.GetInt32(pool.Count)];
                    canPaint = catalog.PaintableIds.Contains(chosen.Value<int?>("ProductID") ?? 0);
                }
                else
                {
                    string containerQuality = catalog.QualityById.TryGetValue(entry.ProductId, out string q) ? q : "";
                    var rolled = RollCatalogItemForDrop(catalog, containerQuality);
                    if (rolled != null)
                    {
                        chosen = new JObject { ["ProductID"] = rolled.Value.ProductId, ["Attributes"] = new JArray() };
                        canPaint = rolled.Value.Paintable;
                    }
                }
                if (chosen == null) continue;

                int pid = chosen.Value<int?>("ProductID") ?? 0;
                if (pid <= 0) continue;
                var attrs = NormalizeDropAttributesForStorage(chosen["Attributes"] as JArray);
                if (attrs.Count == 0 && canPaint && RandomNumberGenerator.GetInt32(4) == 0)
                    attrs.Add(new JObject { ["Key"] = "Painted", ["Value"] = RandomNumberGenerator.GetInt32(1, 14) });
                drops.Add(new JObject
                {
                    ["ProductID"] = pid,
                    ["InstanceID"] = Guid.NewGuid().ToString("N"),
                    ["SeriesID"] = chosen.Value<int?>("SeriesID") ?? entry.SeriesId,
                    ["AddedTimestamp"] = now,
                    ["UpdatedTimestamp"] = now,
                    ["Attributes"] = attrs
                });
                consumedIds.Add(entry.InstanceId);
            }

            if (drops.Count == 0)
            {
                var errorDoc = new JObject
                {
                    ["Error"] = new JObject
                    {
                        ["Type"] = "ContainerUnlockFailed",
                        ["Message"] = "Could not load the drop item catalog; drop was preserved."
                    }
                };
                responseBody = Encoding.UTF8.GetBytes(errorDoc.ToString(Formatting.None));
                psySig = Sign(psyTime, responseBody);
                log?.Invoke($"Drops: failed to roll any item for {matched.Count} spawned drop(s); drop(s) preserved.", true);
                return true;
            }

            // Consume the opened drop(s) and persist the unboxed item(s) in RocketSwap's registry.
            if (!string.IsNullOrWhiteSpace(registryPath))
            {
                try
                {
                    LocalProductRegistry.Update(registryPath, items =>
                    {
                        for (int i = items.Count - 1; i >= 0; i--)
                        {
                            if (items[i] is JObject obj)
                            {
                                string iid = (obj.Value<string>("InstanceID") ?? "").Trim().Replace("-", "");
                                if (consumedIds.Contains(iid)) items.RemoveAt(i);
                            }
                        }
                        foreach (var drop in drops) items.Add(drop.DeepClone());
                    });
                    LocalProductRegistry.RecordSession(registryPath, drops);
                    lock (liveGate)
                    {
                        if (liveSession != null)
                            foreach (var drop in drops)
                                liveSession.Delivered.Add(drop.Value<string>("InstanceID") ?? "");
                    }
                }
                catch (Exception ex)
                {
                    log?.Invoke("Drops: failed to persist opened drop items: " + ex.Message, true);
                }
            }

            var resultDoc = new JObject
            {
                ["Result"] = new JObject
                {
                    ["Drops"] = new JArray(drops)
                }
            };
            responseBody = Encoding.UTF8.GetBytes(resultDoc.ToString(Formatting.None));
            psySig = Sign(psyTime, responseBody);
            log?.Invoke($"Drops: opened {matched.Count} spawned drop(s) -> granted {drops.Count} item(s).", false);
            return true;
        }
    }

    private sealed class DropEquipableCatalog
    {
        public Dictionary<string, List<(int ProductId, bool Paintable)>> ByQuality = new(StringComparer.OrdinalIgnoreCase);
        public List<(int ProductId, bool Paintable)> All = new();
        public HashSet<int> EquipableIds = new();
        public HashSet<int> PaintableIds = new();
        public Dictionary<int, string> QualityById = new();
    }

    private static DropEquipableCatalog cachedDropCatalog;
    private static readonly object dropCatalogGate = new();

    private static readonly HashSet<string> DropEquipableSlots = new(StringComparer.OrdinalIgnoreCase)
    {
        "Body", "Decal", "Wheels", "Rocket Boost", "Topper", "Antenna",
        "Goal Explosion", "Trail", "Paint Finish", "Player Banner", "Avatar Border", "Engine Audio"
    };

    private static readonly HashSet<string> DropPaintableSlots = new(StringComparer.OrdinalIgnoreCase)
    {
        "Body", "Decal", "Wheels", "Rocket Boost", "Topper", "Antenna", "Goal Explosion", "Trail"
    };

    private static DropEquipableCatalog LoadDropEquipableCatalog()
    {
        lock (dropCatalogGate)
        {
            if (cachedDropCatalog != null && cachedDropCatalog.All.Count > 0) return cachedDropCatalog;
            var cat = new DropEquipableCatalog();
            try
            {
                string baseDir = AppContext.BaseDirectory;
                string[] candidates = {
                    Path.GetFullPath(Path.Combine(baseDir, "..", "swapper", "items.json")),
                    Path.GetFullPath(Path.Combine(baseDir, "..", "swapper", "Resources", "items.json")),
                    Path.GetFullPath(Path.Combine(baseDir, "..", "custom-textures", "items.json")),
                };
                foreach (string path in candidates)
                {
                    if (!File.Exists(path)) continue;
                    var root = JToken.Parse(File.ReadAllText(path));
                    var arr = root is JObject obj ? obj["Items"] as JArray : root as JArray;
                    if (arr == null) continue;
                    foreach (JObject item in arr.OfType<JObject>())
                    {
                        int pid = item.Value<int?>("ID") ?? item.Value<int?>("ProductID") ?? item.Value<int?>("productId") ?? 0;
                        if (pid <= 0) continue;
                        string slot = item.Value<string>("Slot") ?? item.Value<string>("slot") ?? "";
                        string quality = item.Value<string>("Quality") ?? item.Value<string>("quality") ?? "";
                        string assetPkg = item.Value<string>("AssetPackage") ?? "";
                        string name = item.Value<string>("Product") ?? "";
                        if (quality.Length > 0) cat.QualityById[pid] = quality;
                        if (!DropEquipableSlots.Contains(slot)) continue;
                        if (assetPkg.Contains("genericmystery", StringComparison.OrdinalIgnoreCase) ||
                            assetPkg.Contains("Giftbox", StringComparison.OrdinalIgnoreCase) ||
                            name.EndsWith(" Drop", StringComparison.OrdinalIgnoreCase) ||
                            (pid >= 5298 && pid <= 5303) || (pid >= 5364 && pid <= 5369))
                            continue;
                        bool paintable = DropPaintableSlots.Contains(slot);
                        cat.EquipableIds.Add(pid);
                        if (paintable) cat.PaintableIds.Add(pid);
                        cat.All.Add((pid, paintable));
                        if (quality.Length > 0)
                        {
                            if (!cat.ByQuality.TryGetValue(quality, out var list))
                            {
                                list = new List<(int, bool)>();
                                cat.ByQuality[quality] = list;
                            }
                            list.Add((pid, paintable));
                        }
                    }
                    if (cat.All.Count > 0) break;
                }
            }
            catch { }
            cachedDropCatalog = cat;
            return cat;
        }
    }

    private static (int ProductId, bool Paintable)? RollCatalogItemForDrop(DropEquipableCatalog cat, string containerQuality)
    {
        if (cat.All.Count == 0) return null;
        // Official Rocket League Drop tier probabilities (Psyonix drop odds):
        (string Quality, int Weight)[] table = (containerQuality ?? "").ToLowerInvariant() switch
        {
            "blackmarket" => new[] { ("BlackMarket", 100) },
            "exotic"      => new[] { ("Exotic", 80), ("BlackMarket", 20) },
            "import"      => new[] { ("Import", 60), ("Exotic", 28), ("BlackMarket", 12) },
            "veryrare"    => new[] { ("VeryRare", 55), ("Import", 28), ("Exotic", 12), ("BlackMarket", 5) },
            "rare"        => new[] { ("Rare", 55), ("VeryRare", 28), ("Import", 12), ("Exotic", 4), ("BlackMarket", 1) },
            "uncommon"    => new[] { ("Uncommon", 55), ("Rare", 28), ("VeryRare", 12), ("Import", 4), ("Exotic", 1) },
            _             => new[] { ("Rare", 55), ("VeryRare", 28), ("Import", 12), ("Exotic", 4), ("BlackMarket", 1) }
        };

        int totalWeight = table.Sum(t => t.Weight);
        int roll = RandomNumberGenerator.GetInt32(totalWeight);
        int acc = 0;
        string pickedQuality = table[0].Quality;
        foreach (var tier in table)
        {
            acc += tier.Weight;
            if (roll < acc) { pickedQuality = tier.Quality; break; }
        }

        if (cat.ByQuality.TryGetValue(pickedQuality, out var list) && list.Count > 0)
            return list[RandomNumberGenerator.GetInt32(list.Count)];
        return cat.All[RandomNumberGenerator.GetInt32(cat.All.Count)];
    }
}
