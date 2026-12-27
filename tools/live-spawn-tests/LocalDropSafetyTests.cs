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
            string registry = Path.Combine(folder, "registry.json");
            string dropInstanceId = Guid.NewGuid().ToString("N");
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

            Console.WriteLine("PASS: local drop unlock preserves the drop and returns an error when catalog is unavailable.");
        }
        finally
        {
            try { Directory.Delete(folder, true); } catch { }
        }
    }
}
