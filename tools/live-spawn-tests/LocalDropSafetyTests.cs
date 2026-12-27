using System;
using System.Collections.Specialized;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;
using Newtonsoft.Json.Linq;
using Rocket_Swap;

internal static class LocalDropSafetyTests
{
    private static void Check(bool condition, string message)
    {
        if (!condition) throw new Exception(message);
    }

    public static void Run()
    {
        string folder = Path.Combine(Path.GetTempPath(), "rs-drop-test-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(folder);
        try
        {
            // 1. Prefix helper & legacy migration checks.
            string generated = ProductDeliveryRelay.CreateLocalDropInstanceId();
            Check(ProductDeliveryRelay.HasLocalDropInstancePrefix(generated),
                "Generated local drop instance ID must carry RocketSwap's drop prefix.");
            Check(Guid.TryParseExact(generated, "N", out _),
                "Generated local drop instance ID must be a valid 32-hex GUID.");

            const string regularId = "a1b2c3d4e5f607089988776655443322";
            const string legacyDropA = "1111222233334444aabbccddeeff0011";
            const string legacyDropB = "5555666677778888aabbccddeeff0011"; // same low 64 bits
            var migrationInput = new JArray(
                new JObject { ["ProductID"] = 5301, ["InstanceID"] = legacyDropA },
                new JObject { ["ProductID"] = 5298, ["InstanceID"] = legacyDropB },
                new JObject { ["ProductID"] = 23, ["InstanceID"] = regularId }
            );
            Check(ProductDeliveryRelay.MigrateLegacyDropIds(migrationInput),
                "Expected legacy drop IDs to be migrated.");
            string migratedA = migrationInput[0].Value<string>("InstanceID")!;
            string migratedB = migrationInput[1].Value<string>("InstanceID")!;
            Check(ProductDeliveryRelay.HasLocalDropInstancePrefix(migratedA), "Legacy drop A was not prefixed.");
            Check(ProductDeliveryRelay.HasLocalDropInstancePrefix(migratedB), "Legacy drop B was not prefixed.");
            Check(!migratedA.Equals(migratedB, StringComparison.OrdinalIgnoreCase),
                "Colliding low 64 bits must still produce distinct migrated drop IDs.");
            Check(migrationInput[2].Value<string>("InstanceID") == regularId,
                "Non-drop item instance ID must not be altered by drop migration.");
            Check(!ProductDeliveryRelay.MigrateLegacyDropIds(migrationInput),
                "Drop ID migration must be idempotent.");

            string registry = Path.Combine(folder, "registry.json");
            string dropInstanceId = ProductDeliveryRelay.CreateLocalDropInstanceId();
            LocalProductRegistry.Update(registry, items => items.Add(new JObject
            {
                ["ProductID"] = 5301,
                ["InstanceID"] = dropInstanceId,
                ["SeriesID"] = 1,
                ["Attributes"] = new JArray()
            }));

            using var relay = new ProductDeliveryRelay(Path.Combine(folder, "pending.json"), registry, (_, _) => { });

            // Force an empty catalog to simulate missing/unreadable items.json.
            var catalogField = typeof(ProductDeliveryRelay).GetField("cachedDropCatalog", BindingFlags.NonPublic | BindingFlags.Static)!;
            var catalogType = typeof(ProductDeliveryRelay).GetNestedType("DropEquipableCatalog", BindingFlags.NonPublic)!;
            catalogField.SetValue(null, Activator.CreateInstance(catalogType));

            const string token = "0123456789abcdef0123456789abcdef";
            relay.InventoryCapability = () => token;
            var headers = new NameValueCollection { ["PsyInventoryToken"] = token };

            var unlockMethod = typeof(ProductDeliveryRelay).GetMethod("TryHandleLocalContainerUnlock", BindingFlags.NonPublic | BindingFlags.Instance)!;

            // 2. Real Psyonix drop with modern non-zero UpperBits (not in local registry) must NOT be handled locally.
            byte[] realReq = Encoding.UTF8.GetBytes(new JObject { ["InstanceIDs"] = new JArray("a5d29c71e8404b129f33123456789abc") }.ToString());
            object[] realArgs = { "Products/UnlockContainer v2", headers, realReq, 0, "", "", Array.Empty<byte>() };
            bool realHandled = (bool)unlockMethod.Invoke(relay, realArgs)!;
            Check(!realHandled, "Real Psyonix drop with non-zero UpperBits must not be intercepted locally.");

            // 3. Spawned drop with missing catalog preserves the drop and returns an Error.
            byte[] req = Encoding.UTF8.GetBytes(new JObject { ["InstanceIDs"] = new JArray(dropInstanceId) }.ToString());
            object[] args = { "Products/UnlockContainer v2", headers, req, 0, "", "", Array.Empty<byte>() };
            bool handled = (bool)unlockMethod.Invoke(relay, args)!;
            Check(handled, "Expected spawned drop unlock to be handled locally.");

            var response = JObject.Parse(Encoding.UTF8.GetString((byte[])args[6]));
            Check(response["Error"] is JObject, "Expected an Error response when drop catalog is unavailable.");
            Check(response["Result"] == null, "Must not return an empty Result when no item could be rolled.");

            var remaining = LocalProductRegistry.Read(registry);
            Check(remaining.OfType<JObject>().Any(i => i.Value<string>("InstanceID") == dropInstanceId),
                "Drop was consumed even though no item was granted.");

            Console.WriteLine("PASS: local drop tagging, migration, real-drop passthrough, and missing-catalog preservation verified.");
        }
        finally
        {
            try { Directory.Delete(folder, true); } catch { }
        }
    }
}
