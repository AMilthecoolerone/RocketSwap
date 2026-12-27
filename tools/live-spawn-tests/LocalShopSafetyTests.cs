using System.Collections.Specialized;
using System.Reflection;
using System.Text;
using Newtonsoft.Json.Linq;
using Rocket_Swap;

internal static class LocalShopSafetyTests
{
    private static void Check(bool condition, string message)
    {
        if (!condition) throw new Exception("LocalShopSafetyTests: " + message);
    }

    internal static void Run()
    {
        string root = Path.Combine(Path.GetTempPath(), "rs-shop-safety-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(root);
        try
        {
            string settingsPath = Path.Combine(root, "settings.json");
            string balancePath = Path.Combine(root, "fake-wallet-balance.json");
            string registryPath = Path.Combine(root, "products.json");
            string pendingPath = Path.Combine(root, "pending.json");
            string token = "0123456789abcdef0123456789abcdef";

            NameValueCollection ValidHeaders() => new() { ["PsyInventoryToken"] = token };

            byte[] MakePurchaseBody(int currencyId, int amount, int shopId = 10, int costId = 20) =>
                Encoding.UTF8.GetBytes(new JObject
                {
                    ["ShopID"] = shopId,
                    ["ShopItemCostID"] = costId,
                    ["Count"] = 1,
                    ["ExpectedPrice"] = new JArray(new JObject { ["Id"] = currencyId, ["Amount"] = amount })
                }.ToString());

            var cacheCatalogueMethod = typeof(ProductDeliveryRelay).GetMethod(
                "CacheShopCatalogueResponse", BindingFlags.NonPublic | BindingFlags.Instance)!;

            void SeedShopOffer(ProductDeliveryRelay relay, int shopId = 10, int costId = 20, int price = 500, int productId = 23)
            {
                var catalogue = new JObject
                {
                    ["Result"] = new JObject
                    {
                        ["Catalogues"] = new JArray(new JObject
                        {
                            ["ShopID"] = shopId,
                            ["ShopItems"] = new JArray(new JObject
                            {
                                ["Costs"] = new JArray(new JObject
                                {
                                    ["ID"] = costId,
                                    ["Price"] = new JArray(new JObject { ["Id"] = 13, ["Amount"] = price })
                                }),
                                ["DeliverableProducts"] = new JArray(new JObject
                                {
                                    ["ProductID"] = productId,
                                    ["Attributes"] = new JArray()
                                })
                            })
                        })
                    }
                };
                cacheCatalogueMethod.Invoke(relay, new object[] { Encoding.UTF8.GetBytes(catalogue.ToString()) });
            }

            // 1a. Disabled at launch + NO valid shop token: does not intercept.
            File.WriteAllText(settingsPath, "{\"creditsEnabled\":false,\"creditsAmount\":0,\"tournamentCreditsEnabled\":false,\"tournamentCreditsAmount\":0}");
            using (var relay = new ProductDeliveryRelay(pendingPath, registryPath, (_, _) => { }))
            {
                relay.InventoryCapability = () => token;
                relay.AppearanceSettingsPath = settingsPath;
                relay.LocalWalletBalancePath = balancePath;
                bool handled = relay.TryHandleLocalShopPurchase(
                    "Shops/PurchaseItemFromShop 2", new NameValueCollection(), MakePurchaseBody(13, 500),
                    out _, out _, out _, out _);
                Check(!handled, "Disabled fake credits without a valid shop token should not intercept.");
            }

            // 1b. RocketSwap reopened while game still has shop hook (valid PsyInventoryToken) after fake credits were turned off:
            //     MUST cancel locally with Error, NEVER forward to Psyonix!
            File.WriteAllText(settingsPath, "{\"creditsEnabled\":false,\"creditsAmount\":0,\"tournamentCreditsEnabled\":false,\"tournamentCreditsAmount\":0,\"fakeCreditsDisclaimerAccepted\":true}");
            using (var relay = new ProductDeliveryRelay(pendingPath, registryPath, (_, _) => { }))
            {
                relay.InventoryCapability = () => token;
                relay.AppearanceSettingsPath = settingsPath;
                relay.LocalWalletBalancePath = balancePath;
                bool handled = relay.TryHandleLocalShopPurchase(
                    "Shops/PurchaseItemFromShop 2", ValidHeaders(), MakePurchaseBody(13, 500),
                    out int status, out _, out _, out byte[] resp);
                Check(handled && status == 200, "Valid PsyInventoryToken purchase when fake credits are off fell through to Psyonix.");
                Check(JObject.Parse(Encoding.UTF8.GetString(resp))["Error"] != null, "Expected local Error cancellation when fake credits are off.");
            }

            // 1c. settings.json damaged/corrupted at first check with valid PsyInventoryToken:
            //     MUST cancel locally with Error, NEVER forward to Psyonix!
            File.WriteAllText(settingsPath, "{corrupted-json");
            using (var relay = new ProductDeliveryRelay(pendingPath, registryPath, (_, _) => { }))
            {
                relay.InventoryCapability = () => token;
                relay.AppearanceSettingsPath = settingsPath;
                relay.LocalWalletBalancePath = balancePath;
                bool handled = relay.TryHandleLocalShopPurchase(
                    "Shops/PurchaseItemFromShop 2", ValidHeaders(), MakePurchaseBody(13, 500),
                    out int status, out _, out _, out byte[] resp);
                Check(handled && status == 200, "Valid PsyInventoryToken purchase with damaged settings.json fell through to Psyonix.");
                Check(JObject.Parse(Encoding.UTF8.GetString(resp))["Error"] != null, "Expected local Error cancellation when settings.json is damaged.");
            }

            // 1d. Legacy v2.8.5 settings with creditsEnabled=true but fakeCreditsDisclaimerAccepted missing/false:
            //     MUST treat as disabled and cancel purchase locally!
            File.WriteAllText(settingsPath, "{\"creditsEnabled\":true,\"creditsAmount\":2000,\"tournamentCreditsEnabled\":false,\"tournamentCreditsAmount\":0}");
            using (var relay = new ProductDeliveryRelay(pendingPath, registryPath, (_, _) => { }))
            {
                relay.InventoryCapability = () => token;
                relay.AppearanceSettingsPath = settingsPath;
                relay.LocalWalletBalancePath = balancePath;
                SeedShopOffer(relay);
                bool handled = relay.TryHandleLocalShopPurchase(
                    "Shops/PurchaseItemFromShop 2", ValidHeaders(), MakePurchaseBody(13, 500),
                    out int status, out _, out _, out byte[] resp);
                Check(handled && status == 200, "Purchase without accepted disclaimer fell through to Psyonix.");
                Check(JObject.Parse(Encoding.UTF8.GetString(resp))["Error"] != null, "Expected cancellation when fakeCreditsDisclaimerAccepted is not true.");
            }

            // 1e. ANY PsyInventoryToken header present when RocketSwap cannot verify the token (empty capability):
            //     MUST STILL cancel locally with Error, NEVER forward to Psyonix!
            File.WriteAllText(settingsPath, "{\"creditsEnabled\":false,\"creditsAmount\":0,\"tournamentCreditsEnabled\":false,\"tournamentCreditsAmount\":0,\"fakeCreditsDisclaimerAccepted\":true}");
            using (var relay = new ProductDeliveryRelay(pendingPath, registryPath, (_, _) => { }))
            {
                relay.InventoryCapability = () => ""; // simulate unreadable/missing session capability
                relay.AppearanceSettingsPath = settingsPath;
                relay.LocalWalletBalancePath = balancePath;
                bool handled = relay.TryHandleLocalShopPurchase(
                    "Shops/PurchaseItemFromShop 2", new NameValueCollection { ["PsyInventoryToken"] = "unverifiable-token" },
                    MakePurchaseBody(13, 500), out int status, out _, out _, out byte[] resp);
                Check(handled && status == 200, "Purchase with unverifiable PsyInventoryToken header fell through to Psyonix.");
                Check(JObject.Parse(Encoding.UTF8.GetString(resp))["Error"] != null, "Expected local Error cancellation for unverifiable PsyInventoryToken.");
            }

            // 2. Enabled + disclaimer accepted -> stays latched even if settings.json is toggled off or damaged mid-session.
            string initialSettings = "{\"creditsEnabled\":true,\"creditsAmount\":2000,\"tournamentCreditsEnabled\":false,\"tournamentCreditsAmount\":0,\"fakeCreditsDisclaimerAccepted\":true,\"fakeWalletRevision\":1,\"headlightsColor\":\"112233\"}";
            File.WriteAllText(settingsPath, initialSettings);
            using (var relay = new ProductDeliveryRelay(pendingPath, registryPath, (_, _) => { }))
            {
                relay.InventoryCapability = () => token;
                relay.AppearanceSettingsPath = settingsPath;
                relay.LocalWalletBalancePath = balancePath;
                SeedShopOffer(relay, shopId: 10, costId: 20, price: 500, productId: 23);

                // First purchase latches the session and writes balance only to fake-wallet-balance.json.
                bool handled = relay.TryHandleLocalShopPurchase(
                    "Shops/PurchaseItemFromShop 2", ValidHeaders(), MakePurchaseBody(13, 500, 10, 20),
                    out int status, out _, out _, out byte[] resp);
                Check(handled && status == 200, "Initial local purchase failed.");
                var doc = JObject.Parse(Encoding.UTF8.GetString(resp));
                Check(doc["Error"] == null, "Initial local purchase returned unexpected error: " + doc);

                // Appearance/settings.json must NOT have been rewritten by TitleProxyHost.
                Check(File.ReadAllText(settingsPath) == initialSettings, "TitleProxyHost overwrote Appearance/settings.json.");
                Check(File.Exists(balancePath), "fake-wallet-balance.json was not written.");
                var balDoc = JObject.Parse(File.ReadAllText(balancePath));
                Check(balDoc.Value<int>("creditsAmount") == 1500, "Balance file did not persist remaining credits (expected 1500).");

                // Unknown shop item (costId 999 not in cached shop catalogue): MUST cancel locally and NOT deduct credits!
                handled = relay.TryHandleLocalShopPurchase(
                    "Shops/PurchaseItemFromShop 2", ValidHeaders(), MakePurchaseBody(13, 500, 10, 999),
                    out status, out _, out _, out resp);
                Check(handled && status == 200, "Unknown shop item fell through to Psyonix.");
                Check(JObject.Parse(Encoding.UTF8.GetString(resp))["Error"] != null, "Unknown shop item did not return an Error payload.");
                balDoc = JObject.Parse(File.ReadAllText(balancePath));
                Check(balDoc.Value<int>("creditsAmount") == 1500, "Unknown shop item deducted credits (expected 1500).");

                // Mid-session toggle OFF in settings.json: must STILL stay local and never forward to Psyonix!
                File.WriteAllText(settingsPath, "{\"creditsEnabled\":false,\"creditsAmount\":0,\"tournamentCreditsEnabled\":false,\"tournamentCreditsAmount\":0}");
                handled = relay.TryHandleLocalShopPurchase(
                    "Shops/PurchaseItemFromShop 2", ValidHeaders(), MakePurchaseBody(13, 400, 10, 20),
                    out status, out _, out _, out resp);
                Check(handled && status == 200, "Toggling settings.json off mid-session allowed purchase to fall through to Psyonix.");
                doc = JObject.Parse(Encoding.UTF8.GetString(resp));
                Check(doc["Error"] == null, "Latched mid-session purchase returned unexpected error.");

                // Mid-session corrupt settings.json: must STILL stay local!
                File.WriteAllText(settingsPath, "{not-valid-json");
                handled = relay.TryHandleLocalShopPurchase(
                    "Shops/PurchaseItemFromShop 2", ValidHeaders(), MakePurchaseBody(13, 100, 10, 20),
                    out status, out _, out _, out resp);
                Check(handled && status == 200, "Corrupted settings.json mid-session allowed purchase to fall through.");

                // Unreadable request body while fake credits are active: MUST cancel locally with Error, never return false!
                handled = relay.TryHandleLocalShopPurchase(
                    "Shops/PurchaseItemFromShop 2", ValidHeaders(), Encoding.UTF8.GetBytes("not-json"),
                    out status, out _, out _, out resp);
                Check(handled, "Unreadable purchase body fell through to Psyonix while fake credits were active.");
                Check(JObject.Parse(Encoding.UTF8.GetString(resp))["Error"] != null, "Unreadable purchase body did not return an Error payload.");

                // Missing/unidentified currency while fake credits are active: MUST cancel locally with Error!
                handled = relay.TryHandleLocalShopPurchase(
                    "Shops/PurchaseItemFromShop 2", ValidHeaders(), Encoding.UTF8.GetBytes("{\"ShopID\":10,\"ShopItemCostID\":999}"),
                    out status, out _, out _, out resp);
                Check(handled, "Unidentified currency fell through to Psyonix while fake credits were active.");
                Check(JObject.Parse(Encoding.UTF8.GetString(resp))["Error"] != null, "Unidentified currency did not return an Error payload.");

                // Missing token while fake credits are active: MUST cancel locally with Error!
                handled = relay.TryHandleLocalShopPurchase(
                    "Shops/PurchaseItemFromShop 2", new NameValueCollection(), MakePurchaseBody(13, 100, 10, 20),
                    out status, out _, out _, out resp);
                Check(handled, "Missing token fell through to Psyonix while fake credits were active.");
                Check(JObject.Parse(Encoding.UTF8.GetString(resp))["Error"] != null, "Missing token did not return an Error payload.");

                // Esports tokens / unknown currency while fake credits are active: MUST cancel locally with Error!
                handled = relay.TryHandleLocalShopPurchase(
                    "Shops/PurchaseItemFromShop 2", ValidHeaders(), MakePurchaseBody(10, 300, 10, 20),
                    out status, out _, out _, out resp);
                Check(handled, "Esports token purchase fell through to Psyonix while fake credits were active.");
                Check(JObject.Parse(Encoding.UTF8.GetString(resp))["Error"] != null, "Esports token purchase did not return an Error payload.");

                // All other real-currency purchase RPCs (Rocket Pass, Blueprints, MTX) MUST be blocked locally
                // whether they arrive with PsyInventoryToken (hooked WS->HTTP) or without (direct HTTP)!
                string[] otherPurchaseServices = {
                    "RocketPass/PurchasePremium 1",
                    "RocketPass/PurchaseTiers 1",
                    "Products/Blueprint/BuildBlueprint 1",
                    "Microtransaction/StartPurchase 1",
                    "Microtransaction/FinalizePurchase 1"
                };
                foreach (string otherSvc in otherPurchaseServices)
                {
                    handled = relay.TryHandleLocalShopPurchase(
                        otherSvc, ValidHeaders(), Encoding.UTF8.GetBytes("{}"),
                        out status, out _, out _, out resp);
                    Check(handled && status == 200, otherSvc + " (with token) fell through to Psyonix.");
                    Check(JObject.Parse(Encoding.UTF8.GetString(resp))["Error"] != null, otherSvc + " (with token) did not return an Error payload.");

                    handled = relay.TryHandleLocalShopPurchase(
                        otherSvc, new NameValueCollection(), Encoding.UTF8.GetBytes("{}"),
                        out status, out _, out _, out resp);
                    Check(handled && status == 200, otherSvc + " (direct HTTP) fell through to Psyonix.");
                    Check(JObject.Parse(Encoding.UTF8.GetString(resp))["Error"] != null, otherSvc + " (direct HTTP) did not return an Error payload.");

                    byte[] wsFrame = Encoding.ASCII.GetBytes("PsyService: " + otherSvc + "\r\nPsyRequestID: 1\r\n\r\n{}");
                    Check(relay.ShouldBlockClientWebSocketPurchase(wsFrame), otherSvc + " WebSocket frame was not blocked.");
                }
                Check(!relay.ShouldBlockClientWebSocketPurchase(Encoding.ASCII.GetBytes("PsyService: Shops/GetPlayerWallet 1\r\n\r\n{}")),
                    "Read-only Shops/GetPlayerWallet WebSocket frame was falsely blocked.");

                // 3. IsTournamentCurrencyId must NOT accept arbitrary unknown currency IDs.
                Check(!relay.IsTournamentCurrencyId(999), "Unknown currency ID 999 was falsely treated as tournament currency.");
                Check(!relay.IsTournamentCurrencyId(13), "Credits ID 13 was falsely treated as tournament currency.");
                Check(!relay.IsTournamentCurrencyId(10), "Esports ID 10 was falsely treated as tournament currency.");
            }

            // 4. Fake-shop-purchased items must NOT be injected (so they don't appear Owned in the shop) when fake credits are OFF,
            //    while normal spawned items continue to load normally.
            var savedItems = LocalProductRegistry.Read(registryPath);
            var shopItem = savedItems.OfType<JObject>().FirstOrDefault(p => p.Value<bool?>("FakeShopPurchase") == true);
            Check(shopItem != null, "Purchased fake-shop item was not tagged with FakeShopPurchase=true.");
            var normalSpawned = new JObject
            {
                ["ProductID"] = 4284,
                ["InstanceID"] = Guid.NewGuid().ToString("N"),
                ["SeriesID"] = 1,
                ["Attributes"] = new JArray()
            };
            LocalProductRegistry.Update(registryPath, items => items.Add(normalSpawned));

            File.WriteAllText(settingsPath, "{\"creditsEnabled\":false,\"creditsAmount\":0,\"tournamentCreditsEnabled\":false,\"tournamentCreditsAmount\":0,\"fakeCreditsDisclaimerAccepted\":true}");
            using (var relayOff = new ProductDeliveryRelay(pendingPath, registryPath, (_, _) => { }))
            {
                relayOff.AppearanceSettingsPath = settingsPath;
                relayOff.LocalWalletBalancePath = balancePath;
                Check(!relayOff.ShouldIncludeLocalProduct(shopItem!), "Fake-shop item was included while fake credits are OFF.");
                Check(relayOff.ShouldIncludeLocalProduct(normalSpawned), "Normal spawned item was excluded while fake credits are OFF.");

                var injector = typeof(ProductDeliveryRelay).GetField("injector", BindingFlags.NonPublic | BindingFlags.Instance)!.GetValue(relayOff)!;
                var tryMutate = injector.GetType().GetMethod("TryMutate", BindingFlags.NonPublic | BindingFlags.Instance)!;
                object[] invArgs = { "Products/GetPlayerProducts v2", "shop-off-check", "12345",
                    Encoding.UTF8.GetBytes("{\"Result\":{\"ProductData\":[]}}"), null!, null! };
                bool mutated = (bool)tryMutate.Invoke(injector, invArgs)!;
                Check(mutated, "Normal spawned item was not injected when fake credits are OFF.");
                var visibleIds = JObject.Parse(Encoding.UTF8.GetString((byte[])invArgs[4]))["Result"]!["ProductData"]!
                    .OfType<JObject>().Select(p => p.Value<string>("InstanceID")).ToHashSet(StringComparer.OrdinalIgnoreCase);
                Check(!visibleIds.Contains(shopItem!.Value<string>("InstanceID")!), "Fake-shop item appeared in GetPlayerProducts when fake credits are OFF.");
                Check(visibleIds.Contains(normalSpawned.Value<string>("InstanceID")!), "Normal spawned item missing from GetPlayerProducts when fake credits are OFF.");

                // 5. Refilling while game is open (bumping fakeWalletRevision) then buying in the still-open game
                //    must NOT lose the refill on the next launch (ResetSessionWalletLatch).
                File.WriteAllText(settingsPath, "{\"creditsEnabled\":true,\"creditsAmount\":2000,\"tournamentCreditsEnabled\":false,\"tournamentCreditsAmount\":0,\"fakeCreditsDisclaimerAccepted\":true,\"fakeWalletRevision\":5}");
                File.Delete(balancePath);
                relayOff.ResetSessionWalletLatch();
                relayOff.InventoryCapability = () => token;
                SeedShopOffer(relayOff, shopId: 10, costId: 20, price: 500, productId: 23);
                // First purchase latches revision 5 and saves balance 1500 (revision 5).
                Check(relayOff.TryHandleLocalShopPurchase("Shops/PurchaseItemFromShop 2", ValidHeaders(), MakePurchaseBody(13, 500, 10, 20), out _, out _, out _, out _), "Refill test initial purchase failed.");
                // User refills to 2000 while game is still open -> fakeWalletRevision bumps to 6 and balance file is deleted.
                File.WriteAllText(settingsPath, "{\"creditsEnabled\":true,\"creditsAmount\":2000,\"tournamentCreditsEnabled\":false,\"tournamentCreditsAmount\":0,\"fakeCreditsDisclaimerAccepted\":true,\"fakeWalletRevision\":6}");
                File.Delete(balancePath);
                // User makes another purchase in the still-open game -> writes balance file with old session revision 5 (balance 1000).
                Check(relayOff.TryHandleLocalShopPurchase("Shops/PurchaseItemFromShop 2", ValidHeaders(), MakePurchaseBody(13, 500, 10, 20), out _, out _, out _, out _), "Refill test second purchase failed.");
                // Next game launch resets latch -> sees revision 6 != balance revision 5 -> starts fresh at 2000!
                relayOff.ResetSessionWalletLatch();
                Check(relayOff.TryHandleLocalShopPurchase("Shops/PurchaseItemFromShop 2", ValidHeaders(), MakePurchaseBody(13, 1800, 10, 20), out _, out _, out _, out byte[] nextResp), "Next launch purchase failed.");
                Check(JObject.Parse(Encoding.UTF8.GetString(nextResp))["Error"] == null, "Refill was lost on next launch (expected 2000 available, enough for 1800).");

                // 6. Re-authenticating within the SAME Rocket League process after turning fake credits OFF
                //    must keep ShouldBlockClientWebSocketPurchase active until the game closes (new PID).
                int fakeGamePid = 4242;
                relayOff.CurrentGamePid = () => fakeGamePid;
                relayOff.ResetSessionWalletLatch();
                byte[] wsPurchase = Encoding.ASCII.GetBytes("PsyService: Shops/PurchaseItemFromShop 2\r\n\r\n{}");
                Check(relayOff.ShouldBlockClientWebSocketPurchase(wsPurchase), "Expected WebSocket backup block to latch for PID 4242.");
                File.WriteAllText(settingsPath, "{\"creditsEnabled\":false,\"creditsAmount\":0,\"tournamentCreditsEnabled\":false,\"tournamentCreditsAmount\":0,\"fakeCreditsDisclaimerAccepted\":true}");
                relayOff.ResetSessionWalletLatchIfNewGame(); // same PID re-auth
                Check(relayOff.ShouldBlockClientWebSocketPurchase(wsPurchase), "Re-auth in same game process disabled WebSocket backup purchase block.");
                fakeGamePid = 9999; // game closed and restarted with new PID
                relayOff.ResetSessionWalletLatchIfNewGame();
                Check(!relayOff.ShouldBlockClientWebSocketPurchase(wsPurchase), "New game process did not pick up disabled fake credits setting.");
            }

            // 7. Buying a painted item whose shop catalogue has text paint ("12") and an extra Quality attribute:
            //    - LocalShopHandler stores Painted as integer 12
            //    - Save cleanup (matching) recognizes the item and removes it
            //    - Relaunching with fake credits OFF hides the bought item from GetPlayerProducts
            string paintedRegPath = Path.Combine(root, "painted-products.json");
            string paintedBalPath = Path.Combine(root, "painted-balance.json");
            File.WriteAllText(settingsPath, "{\"creditsEnabled\":true,\"creditsAmount\":2000,\"tournamentCreditsEnabled\":false,\"tournamentCreditsAmount\":0,\"fakeCreditsDisclaimerAccepted\":true,\"fakeWalletRevision\":7}");
            using (var relayPainted = new ProductDeliveryRelay(pendingPath, paintedRegPath, (_, _) => { }))
            {
                relayPainted.InventoryCapability = () => token;
                relayPainted.AppearanceSettingsPath = settingsPath;
                relayPainted.LocalWalletBalancePath = paintedBalPath;
                var paintedCatalogue = new JObject
                {
                    ["Result"] = new JObject
                    {
                        ["Catalogues"] = new JArray(new JObject
                        {
                            ["ShopID"] = 55,
                            ["ShopItems"] = new JArray(new JObject
                            {
                                ["Costs"] = new JArray(new JObject
                                {
                                    ["ID"] = 77,
                                    ["Price"] = new JArray(new JObject { ["Id"] = 13, ["Amount"] = 700 })
                                }),
                                ["DeliverableProducts"] = new JArray(new JObject
                                {
                                    ["ProductID"] = 23,
                                    ["Attributes"] = new JArray(
                                        new JObject { ["Key"] = "Painted", ["Value"] = "12" },
                                        new JObject { ["Key"] = "Quality", ["Value"] = "4" })
                                })
                            })
                        })
                    }
                };
                cacheCatalogueMethod.Invoke(relayPainted, new object[] { Encoding.UTF8.GetBytes(paintedCatalogue.ToString()) });
                bool ok = relayPainted.TryHandleLocalShopPurchase(
                    "Shops/PurchaseItemFromShop 2", ValidHeaders(), MakePurchaseBody(13, 700, 55, 77),
                    out int status, out _, out _, out byte[] resp);
                Check(ok && status == 200 && JObject.Parse(Encoding.UTF8.GetString(resp))["Error"] == null,
                    "Painted shop purchase with text paint + Quality failed.");

                var stored = LocalProductRegistry.Read(paintedRegPath).OfType<JObject>()
                    .FirstOrDefault(p => p.Value<bool?>("FakeShopPurchase") == true);
                Check(stored != null, "Painted shop item was not saved to registry.");
                var paintAttr = (stored!["Attributes"] as JArray)?.OfType<JObject>()
                    .FirstOrDefault(a => string.Equals(a.Value<string>("Key"), "Painted", StringComparison.OrdinalIgnoreCase));
                Check(paintAttr != null && paintAttr["Value"]!.Type == JTokenType.Integer && paintAttr.Value<int>("Value") == 12,
                    "Painted attribute was not normalized to integer 12: " + stored);
            }

            // Launch again with fake credits OFF -> painted shop item must stay hidden from GetPlayerProducts.
            File.WriteAllText(settingsPath, "{\"creditsEnabled\":false,\"creditsAmount\":0,\"tournamentCreditsEnabled\":false,\"tournamentCreditsAmount\":0,\"fakeCreditsDisclaimerAccepted\":true,\"fakeWalletRevision\":7}");
            using (var relayAfterOff = new ProductDeliveryRelay(pendingPath, paintedRegPath, (_, _) => { }))
            {
                relayAfterOff.AppearanceSettingsPath = settingsPath;
                relayAfterOff.LocalWalletBalancePath = paintedBalPath;
                var injector = typeof(ProductDeliveryRelay).GetField("injector", BindingFlags.NonPublic | BindingFlags.Instance)!.GetValue(relayAfterOff)!;
                var tryMutate = injector.GetType().GetMethod("TryMutate", BindingFlags.NonPublic | BindingFlags.Instance)!;
                object[] invArgs = { "Products/GetPlayerProducts v2", "painted-off-check", "12345",
                    Encoding.UTF8.GetBytes("{\"Result\":{\"ProductData\":[]}}"), null!, null! };
                bool mutated = (bool)tryMutate.Invoke(injector, invArgs)!;
                if (mutated)
                {
                    var visible = JObject.Parse(Encoding.UTF8.GetString((byte[])invArgs[4]))["Result"]!["ProductData"]!
                        .OfType<JObject>().ToList();
                    Check(visible.Count == 0, "Painted fake-shop item appeared in GetPlayerProducts when fake credits are OFF.");
                }
            }

            Console.WriteLine("PASS: LocalShopSafetyTests (fail-closed token gate, disclaimer gate, unknown item cancel, hidden when off, refill revision, latched session, painted text+Quality cleanup, separate balance file).");
        }
        finally
        {
            try { Directory.Delete(root, true); } catch { }
        }
    }
}
