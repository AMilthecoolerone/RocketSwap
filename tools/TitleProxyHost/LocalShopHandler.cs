using Newtonsoft.Json;
using Newtonsoft.Json.Linq;
using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Collections.Specialized;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Net.WebSockets;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace Rocket_Swap;

internal sealed partial class ProductDeliveryRelay
{
    private const int CreditsCurrencyId = 13;
    private const int EsportsCurrencyId = 10;

    private readonly object shopWalletGate = new();
    private readonly ConcurrentDictionary<(int ShopId, int CostId), CachedShopOffer> cachedShopOffers = new();
    private readonly ConcurrentDictionary<int, CachedShopOffer> cachedOffersByCostId = new();
    private readonly ConcurrentDictionary<int, int> cachedCrateShopIds = new();
    private readonly ConcurrentDictionary<int, int> inGameBalanceByCurrency = new();
    private volatile int learnedTournamentCurrencyId = 0;

    // Latched once per game session so locking/editing/toggling settings.json
    // mid-session can never cause a purchase to fall through to Psyonix.
    private bool sessionWalletLatched = false;
    private bool sessionCreditsEnabled = false;
    private bool sessionTourEnabled = false;
    private int sessionCreditsAmount = 0;
    private int sessionTourAmount = 0;
    private int sessionCreditsBase = 0;
    private int sessionTourBase = 0;
    private long sessionWalletRevision = 0;
    private int latchedGamePid = 0;

    internal Func<int> CurrentGamePid = () =>
    {
        try
        {
            var procs = System.Diagnostics.Process.GetProcessesByName("RocketLeague");
            int pid = procs.Length > 0 ? procs[0].Id : 0;
            foreach (var p in procs) p.Dispose();
            return pid;
        }
        catch { return 0; }
    };

    internal string AppearanceSettingsPath = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
        "RocketSwapRS", "Appearance", "settings.json");

    internal string LocalWalletBalancePath = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
        "RocketSwapRS", "Appearance", "fake-wallet-balance.json");

    private sealed class CachedShopOffer
    {
        public int ShopId;
        public int CostId;
        public int CurrencyId;
        public int UnitPrice;
        public bool IsCrate;
        public List<JObject> DeliverableProducts = new();
    }

    private bool HasValidShopToken(NameValueCollection headers)
    {
        string expected = InventoryCapability();
        string provided = headers?["PsyInventoryToken"] ?? "";
        if (expected.Length < 16 || provided.Length != expected.Length) return false;
        return CryptographicOperations.FixedTimeEquals(
            Encoding.ASCII.GetBytes(expected),
            Encoding.ASCII.GetBytes(provided));
    }

    internal void ResetSessionWalletLatch()
    {
        lock (shopWalletGate)
        {
            sessionWalletLatched = false;
            sessionCreditsEnabled = false;
            sessionTourEnabled = false;
            sessionCreditsAmount = 0;
            sessionTourAmount = 0;
            sessionCreditsBase = 0;
            sessionTourBase = 0;
            sessionWalletRevision = 0;
            latchedGamePid = 0;
        }
        inGameBalanceByCurrency.Clear();
    }

    internal void ResetSessionWalletLatchIfNewGame()
    {
        int currentPid = CurrentGamePid();
        lock (shopWalletGate)
        {
            if (sessionWalletLatched && latchedGamePid > 0 && currentPid == latchedGamePid)
                return;
        }
        ResetSessionWalletLatch();
    }

    private void EnsureSessionWalletLatched()
    {
        if (sessionWalletLatched) return;
        sessionWalletLatched = true;
        latchedGamePid = CurrentGamePid();
        var settings = ReadLocalWalletSettings();
        sessionCreditsEnabled = settings.CreditsEnabled;
        sessionTourEnabled = settings.TourEnabled;
        sessionCreditsBase = settings.CreditsAmount;
        sessionTourBase = settings.TourAmount;
        sessionWalletRevision = settings.Revision;
        sessionCreditsAmount = settings.CreditsAmount;
        sessionTourAmount = settings.TourAmount;

        // Restore remaining balance from our dedicated balance file only when the user
        // has not changed or refilled their configured credits since the balance was saved.
        try
        {
            if (!string.IsNullOrEmpty(LocalWalletBalancePath) && File.Exists(LocalWalletBalancePath))
            {
                var bal = JObject.Parse(File.ReadAllText(LocalWalletBalancePath));
                long? balRev = bal.Value<long?>("revision");
                if (balRev == sessionWalletRevision)
                {
                    if (bal.Value<int?>("creditsBase") == sessionCreditsBase && bal["creditsAmount"]?.Type == JTokenType.Integer)
                        sessionCreditsAmount = Math.Clamp(bal.Value<int>("creditsAmount"), 0, 2000000000);
                    if (bal.Value<int?>("tournamentCreditsBase") == sessionTourBase && bal["tournamentCreditsAmount"]?.Type == JTokenType.Integer)
                        sessionTourAmount = Math.Clamp(bal.Value<int>("tournamentCreditsAmount"), 0, 2000000000);
                }
            }
        }
        catch { }
    }

    private (bool CreditsEnabled, int CreditsAmount, bool TourEnabled, int TourAmount, long Revision) ReadLocalWalletSettings()
    {
        try
        {
            if (string.IsNullOrEmpty(AppearanceSettingsPath) || !File.Exists(AppearanceSettingsPath))
                return (false, 0, false, 0, 0);
            var obj = JObject.Parse(File.ReadAllText(AppearanceSettingsPath));
            if (obj.Value<bool?>("fakeCreditsDisclaimerAccepted") != true)
                return (false, 0, false, 0, 0);
            bool ce = obj.Value<bool?>("creditsEnabled") == true;
            int ca = Math.Clamp(obj.Value<int?>("creditsAmount") ?? 0, 0, 2000000000);
            bool te = obj.Value<bool?>("tournamentCreditsEnabled") == true;
            int ta = Math.Clamp(obj.Value<int?>("tournamentCreditsAmount") ?? 0, 0, 2000000000);
            long rev = obj.Value<long?>("fakeWalletRevision") ?? 0;
            return (ce, ca, te, ta, rev);
        }
        catch
        {
            return (false, 0, false, 0, 0);
        }
    }

    private void SaveLocalWalletBalance()
    {
        try
        {
            if (string.IsNullOrEmpty(LocalWalletBalancePath)) return;
            string dir = Path.GetDirectoryName(LocalWalletBalancePath)!;
            Directory.CreateDirectory(dir);
            var doc = new JObject
            {
                ["revision"] = sessionWalletRevision,
                ["creditsBase"] = sessionCreditsBase,
                ["creditsAmount"] = sessionCreditsAmount,
                ["tournamentCreditsBase"] = sessionTourBase,
                ["tournamentCreditsAmount"] = sessionTourAmount
            };
            string tmp = LocalWalletBalancePath + ".tmp-" + Guid.NewGuid().ToString("N");
            File.WriteAllText(tmp, doc.ToString(Formatting.Indented));
            File.Move(tmp, LocalWalletBalancePath, true);
        }
        catch (Exception ex)
        {
            log?.Invoke("Shop: failed to persist local wallet balance: " + ex.Message, true);
        }
    }

    internal bool IsTournamentCurrencyId(int currencyId, int shopId = 0)
    {
        if (currencyId <= 0 || currencyId == CreditsCurrencyId || currencyId == EsportsCurrencyId) return false;
        if (learnedTournamentCurrencyId > 0 && currencyId == learnedTournamentCurrencyId) return true;
        if (shopId > 0 && cachedCrateShopIds.ContainsKey(shopId)) return true;
        return false;
    }

    private bool ObserveAndMutateShopResponse(
        string service,
        NameValueCollection headers,
        byte[] requestBody,
        string psyTime,
        ref byte[] responseBody,
        ref string psySig)
    {
        if (string.IsNullOrWhiteSpace(service)) return false;
        string svc = service.Split(' ', 2)[0];

        if (svc.Equals("Shops/GetShopCatalogue", StringComparison.OrdinalIgnoreCase))
        {
            CacheShopCatalogueResponse(responseBody);
            return false;
        }
        if (svc.Equals("Shops/GetCrateShop", StringComparison.OrdinalIgnoreCase))
        {
            CacheCrateShopResponse(responseBody);
            return false;
        }
        if (!svc.Equals("Shops/GetPlayerWallet", StringComparison.OrdinalIgnoreCase))
            return false;

        if (!HasValidShopToken(headers)) return false;

        JObject doc;
        try { doc = JObject.Parse(Encoding.UTF8.GetString(responseBody)); }
        catch { return false; }

        if (doc["Error"] != null && doc["Error"].Type != JTokenType.Null) return false;
        if (doc["Result"] is not JObject result || result["Currencies"] is not JArray currencies) return false;

        lock (shopWalletGate)
        {
            EnsureSessionWalletLatched();
            if (!sessionCreditsEnabled && !sessionTourEnabled) return false;

            bool changed = false;
            bool foundCredits = false;
            bool foundTour = false;
            long now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();

            foreach (JObject cur in currencies.OfType<JObject>())
            {
                int cid = cur.Value<int?>("CurrencyID") ?? 0;
                if (cid == CreditsCurrencyId)
                {
                    foundCredits = true;
                    if (sessionCreditsEnabled)
                    {
                        cur["Amount"] = sessionCreditsAmount;
                        changed = true;
                    }
                }
                else if (cid > 0 && cid != EsportsCurrencyId)
                {
                    if (learnedTournamentCurrencyId == 0) learnedTournamentCurrencyId = cid;
                    if (cid == learnedTournamentCurrencyId)
                    {
                        foundTour = true;
                        if (sessionTourEnabled)
                        {
                            cur["Amount"] = sessionTourAmount;
                            changed = true;
                        }
                    }
                }
            }

            if (sessionCreditsEnabled && !foundCredits)
            {
                currencies.Add(new JObject
                {
                    ["CurrencyID"] = CreditsCurrencyId,
                    ["Amount"] = sessionCreditsAmount,
                    ["UpdatedTimestamp"] = now
                });
                changed = true;
            }
            if (sessionTourEnabled && !foundTour && learnedTournamentCurrencyId > 0)
            {
                currencies.Add(new JObject
                {
                    ["CurrencyID"] = learnedTournamentCurrencyId,
                    ["Amount"] = sessionTourAmount,
                    ["UpdatedTimestamp"] = now
                });
                changed = true;
            }

            if (!changed) return false;
            responseBody = Encoding.UTF8.GetBytes(doc.ToString(Formatting.None));
            psySig = Sign(psyTime, responseBody);
            log?.Invoke($"Shop: applied local wallet balance (credits={sessionCreditsEnabled}:{sessionCreditsAmount}, tour={sessionTourEnabled}:{sessionTourAmount}, tourId={learnedTournamentCurrencyId}).", false);
            return true;
        }
    }

    private void CacheShopCatalogueResponse(byte[] responseBody)
    {
        try
        {
            var doc = JObject.Parse(Encoding.UTF8.GetString(responseBody));
            if (doc["Result"] is not JObject result) return;
            var catalogues = result["Catalogues"] as JArray;
            if (catalogues == null) return;
            int count = 0;
            foreach (JObject cat in catalogues.OfType<JObject>())
            {
                int shopId = cat.Value<int?>("ShopID") ?? 0;
                if (cat["ShopItems"] is not JArray items) continue;
                foreach (JObject item in items.OfType<JObject>())
                    count += IndexShopItem(shopId, item, isCrate: false);
            }
            if (count > 0)
                log?.Invoke($"Shop: cached {count} item shop offer(s).", false);
        }
        catch { }
    }

    private void CacheCrateShopResponse(byte[] responseBody)
    {
        try
        {
            var doc = JObject.Parse(Encoding.UTF8.GetString(responseBody));
            if (doc["Result"] is not JObject result) return;
            int shopId = result.Value<int?>("ShopID") ?? 0;
            int crateId = result.Value<int?>("CrateID") ?? 0;
            if (shopId > 0) cachedCrateShopIds[shopId] = crateId;
            if (result["ShopItems"] is not JArray items) return;
            int count = 0;
            foreach (JObject item in items.OfType<JObject>())
                count += IndexShopItem(shopId, item, isCrate: true);
            if (count > 0)
                log?.Invoke($"Shop: cached {count} tournament cup offer(s) (shopId={shopId}, crateId={crateId}).", false);
        }
        catch { }
    }

    private void ReapplySessionWalletDeductions(byte[] responseBody)
    {
        try
        {
            var doc = JObject.Parse(Encoding.UTF8.GetString(responseBody));
            if (doc["Result"] is not JObject result) return;

            bool shouldSync = false;
            int tourId = result.Value<int?>("TournamentCurrencyID") ?? 0;
            if (tourId > 0 && tourId != CreditsCurrencyId && tourId != EsportsCurrencyId)
            {
                learnedTournamentCurrencyId = tourId;
                shouldSync = true;
            }

            if (result["Currencies"] is JArray currencies)
            {
                // Update our tracked in-game Wallet_TA balance for every currency that
                // PsyNet actually returned in GetPlayerWallet (since UpdateWalletCurrencies
                // overwrites only the entries present in RPC.Currencies).
                foreach (JObject cur in currencies.OfType<JObject>())
                {
                    int cid = cur.Value<int?>("Id") ?? cur.Value<int?>("ID") ?? cur.Value<int?>("CurrencyID") ?? 0;
                    int amt = cur.Value<int?>("Amount") ?? 0;
                    if (cid > 0)
                    {
                        inGameBalanceByCurrency[cid] = amt;
                        if (cid != CreditsCurrencyId && cid != EsportsCurrencyId && learnedTournamentCurrencyId == 0)
                            learnedTournamentCurrencyId = cid;
                    }
                }
                shouldSync = true;
            }

            if (!shouldSync) return;

            var deltas = new List<(int CurrencyId, int Delta)>();
            lock (shopWalletGate)
            {
                EnsureSessionWalletLatched();
                if (sessionCreditsEnabled)
                {
                    int current = inGameBalanceByCurrency.GetValueOrDefault(CreditsCurrencyId, 0);
                    int delta = sessionCreditsAmount - current;
                    if (delta != 0)
                    {
                        inGameBalanceByCurrency[CreditsCurrencyId] = sessionCreditsAmount;
                        deltas.Add((CreditsCurrencyId, delta));
                    }
                }
                if (sessionTourEnabled && learnedTournamentCurrencyId > 0)
                {
                    int tid = learnedTournamentCurrencyId;
                    int current = inGameBalanceByCurrency.GetValueOrDefault(tid, 0);
                    int delta = sessionTourAmount - current;
                    if (delta != 0)
                    {
                        inGameBalanceByCurrency[tid] = sessionTourAmount;
                        deltas.Add((tid, delta));
                    }
                }
            }

            if (deltas.Count == 0) return;
            _ = Task.Run(async () =>
            {
                try
                {
                    LiveSession session;
                    lock (liveGate) session = liveSession;
                    if (session == null || session.Client.State != WebSocketState.Open || session.Disconnected.IsCancellationRequested) return;
                    foreach (var (cid, delta) in deltas)
                    {
                        string cidMsgId = "RSLocal_" + Interlocked.Increment(ref liveServiceId).ToString(CultureInfo.InvariantCulture);
                        session.Issued[cidMsgId] = 0;
                        byte[] cBody = Encoding.UTF8.GetBytes(new JObject
                        {
                            ["CurrencyID"] = cid,
                            ["Amount"] = delta
                        }.ToString(Formatting.None));
                        string cTime = DateTimeOffset.UtcNow.ToUnixTimeSeconds().ToString(CultureInfo.InvariantCulture);
                        string cHeaders = "PsyService: Currency/Added\r\nPsyServiceVersion: 1\r\nPsyServiceID: " + cidMsgId +
                            "\r\nPsyRequestID: " + cidMsgId + "\r\nPsyTime: " + cTime + "\r\nPsySig: " + Sign(cTime, cBody) + "\r\n\r\n";
                        byte[] cFrame = Encoding.UTF8.GetBytes(cHeaders).Concat(cBody).ToArray();
                        await SendToGameAsync(session, cFrame, WebSocketMessageType.Text, cancellation.Token).ConfigureAwait(false);
                    }
                }
                catch { }
            });
        }
        catch { }
    }

    private int IndexShopItem(int shopId, JObject item, bool isCrate)
    {
        int indexed = 0;
        var deliverables = ExtractDeliverables(item);
        if (item["Costs"] is JArray costs)
        {
            foreach (JObject cost in costs.OfType<JObject>())
            {
                int costId = cost.Value<int?>("ShopItemCostID") ?? cost.Value<int?>("CostID") ?? cost.Value<int?>("ID") ?? 0;
                if (costId <= 0) continue;
                int cid = 0, amt = 0;
                if (cost["Price"] is JArray prices && prices.FirstOrDefault() is JObject p0)
                {
                    cid = p0.Value<int?>("Id") ?? p0.Value<int?>("ID") ?? p0.Value<int?>("CurrencyID") ?? 0;
                    amt = p0.Value<int?>("Amount") ?? 0;
                }
                else
                {
                    cid = cost.Value<int?>("Id") ?? cost.Value<int?>("ID") ?? cost.Value<int?>("CurrencyID") ?? 0;
                    amt = cost.Value<int?>("Amount") ?? 0;
                }
                if (isCrate && cid > 0 && cid != CreditsCurrencyId && cid != EsportsCurrencyId)
                    learnedTournamentCurrencyId = cid;
                var offer = new CachedShopOffer
                {
                    ShopId = shopId,
                    CostId = costId,
                    CurrencyId = cid,
                    UnitPrice = amt,
                    IsCrate = isCrate,
                    DeliverableProducts = deliverables
                };
                if (shopId > 0) cachedShopOffers[(shopId, costId)] = offer;
                cachedOffersByCostId[costId] = offer;
                indexed++;
            }
        }
        else
        {
            int costId = item.Value<int?>("ShopItemCostID") ?? item.Value<int?>("CostID") ?? item.Value<int?>("ID") ?? 0;
            if (costId > 0)
            {
                var offer = new CachedShopOffer
                {
                    ShopId = shopId,
                    CostId = costId,
                    IsCrate = isCrate,
                    DeliverableProducts = deliverables
                };
                if (shopId > 0) cachedShopOffers[(shopId, costId)] = offer;
                cachedOffersByCostId[costId] = offer;
                indexed++;
            }
        }
        return indexed;
    }

    private static JArray NormalizeAttributesForStorage(JArray? source)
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

    private static List<JObject> ExtractDeliverables(JObject item)
    {
        var list = new List<JObject>();
        void CollectFrom(JToken token)
        {
            if (token is JArray arr)
            {
                foreach (var child in arr) CollectFrom(child);
            }
            else if (token is JObject obj)
            {
                int pid = obj.Value<int?>("ProductID") ?? obj.Value<int?>("ProductId") ?? 0;
                if (pid > 0)
                {
                    var attrs = NormalizeAttributesForStorage(obj["Attributes"] as JArray);
                    var entry = new JObject
                    {
                        ["ProductID"] = pid,
                        ["Attributes"] = attrs
                    };
                    if (obj["SeriesID"]?.Type == JTokenType.Integer)
                        entry["SeriesID"] = obj.Value<int>("SeriesID");
                    list.Add(entry);
                    return;
                }
                foreach (string key in new[] { "DeliverableProducts", "Product", "OnlineProduct", "Products", "ProductData", "OnlineProducts", "Items", "Rewards", "Drops" })
                    if (obj[key] != null) CollectFrom(obj[key]);
            }
        }
        CollectFrom(item);
        return list;
    }

    internal bool ShouldIncludeLocalProduct(JObject product)
    {
        if (product == null) return false;
        if (product.Value<bool?>("FakeShopPurchase") != true) return true;
        lock (shopWalletGate)
        {
            EnsureSessionWalletLatched();
            return sessionCreditsEnabled || sessionTourEnabled;
        }
    }

    internal static bool IsPurchaseOrSpendService(string service)
    {
        if (string.IsNullOrWhiteSpace(service)) return false;
        string svc = service.Split(' ', 2)[0];
        return svc.Contains("Purchase", StringComparison.OrdinalIgnoreCase) ||
               svc.Contains("BuildBlueprint", StringComparison.OrdinalIgnoreCase);
    }

    internal bool ShouldBlockClientWebSocketPurchase(byte[] payload)
    {
        if (payload == null || payload.Length == 0) return false;
        lock (shopWalletGate)
        {
            EnsureSessionWalletLatched();
            if (!sessionCreditsEnabled && !sessionTourEnabled) return false;
        }
        try
        {
            int headerEnd = Encoding.ASCII.GetString(payload, 0, Math.Min(payload.Length, 4096)).IndexOf("\r\n\r\n", StringComparison.Ordinal);
            string head = Encoding.ASCII.GetString(payload, 0, headerEnd >= 0 ? headerEnd : Math.Min(payload.Length, 4096));
            foreach (string line in head.Split("\r\n"))
            {
                if (!line.StartsWith("PsyService:", StringComparison.OrdinalIgnoreCase)) continue;
                string svc = line.Substring("PsyService:".Length).Trim();
                if (IsPurchaseOrSpendService(svc))
                {
                    log?.Invoke("Shop: blocked WebSocket purchase RPC while Fake Credits mode is active: " + svc, true);
                    return true;
                }
            }
        }
        catch { }
        return false;
    }

    internal bool TryHandleLocalShopPurchase(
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

        if (!IsPurchaseOrSpendService(service)) return false;
        string svc = service.Split(' ', 2)[0];

        lock (shopWalletGate)
        {
            EnsureSessionWalletLatched();
            bool hasTokenHeader = !string.IsNullOrWhiteSpace(headers?["PsyInventoryToken"]);
            bool validToken = HasValidShopToken(headers);

            // The shop hook is only injected when fake credits were enabled at launch.
            // Any purchase arriving with a PsyInventoryToken header (even if RocketSwap
            // cannot verify the token) must NEVER be forwarded to Psyonix.
            if (!hasTokenHeader && !validToken && !sessionCreditsEnabled && !sessionTourEnabled) return false;

            long now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
            string timeText = now.ToString(CultureInfo.InvariantCulture);
            psyTime = timeText;

            bool CancelLocal(string errorType, string message, out byte[] outBody, out string outSig)
            {
                var errDoc = new JObject
                {
                    ["Error"] = new JObject
                    {
                        ["Type"] = errorType,
                        ["Message"] = message
                    }
                };
                outBody = Encoding.UTF8.GetBytes(errDoc.ToString(Formatting.None));
                outSig = Sign(timeText, outBody);
                log?.Invoke("Shop: cancelled purchase locally (" + errorType + "): " + message, true);
                return true;
            }

            if (!validToken)
                return CancelLocal("ShopPurchaseBlocked", "Fake credits purchase cancelled locally (missing or invalid session token).", out responseBody, out psySig);

            if (!sessionCreditsEnabled && !sessionTourEnabled)
                return CancelLocal("ShopPurchaseBlocked", "Fake credits are disabled or settings could not be verified; purchase cancelled locally.", out responseBody, out psySig);

            if (!svc.Equals("Shops/PurchaseItemFromShop", StringComparison.OrdinalIgnoreCase))
                return CancelLocal("ShopPurchaseBlocked", "Real-currency purchases (Blueprints, Rocket Pass, MTX) are blocked while Fake Credits mode is active.", out responseBody, out psySig);

            JObject req;
            try { req = JObject.Parse(Encoding.UTF8.GetString(requestBody)); }
            catch
            {
                return CancelLocal("ShopPurchaseBlocked", "Fake credits purchase cancelled locally (unreadable request).", out responseBody, out psySig);
            }

            int shopId = req.Value<int?>("ShopID") ?? 0;
            int costId = req.Value<int?>("ShopItemCostID") ?? 0;
            int count = Math.Clamp(req.Value<int?>("Count") ?? 1, 1, 100);

            cachedShopOffers.TryGetValue((shopId, costId), out CachedShopOffer offer);
            if (offer == null) cachedOffersByCostId.TryGetValue(costId, out offer);

            int currencyId = 0;
            int unitPrice = 0;
            if (req["ExpectedPrice"] is JArray expectedPrices && expectedPrices.FirstOrDefault() is JObject ep)
            {
                currencyId = ep.Value<int?>("Id") ?? ep.Value<int?>("ID") ?? ep.Value<int?>("CurrencyID") ?? 0;
                unitPrice = Math.Max(0, ep.Value<int?>("Amount") ?? 0);
            }
            if (currencyId == 0 && offer != null) currencyId = offer.CurrencyId;
            if (unitPrice == 0 && offer != null) unitPrice = offer.UnitPrice;

            if (currencyId <= 0)
                return CancelLocal("ShopPurchaseBlocked", "Fake credits purchase cancelled locally (currency could not be identified).", out responseBody, out psySig);

            bool useCredits = currencyId == CreditsCurrencyId && sessionCreditsEnabled;
            bool useTour = !useCredits && sessionTourEnabled && IsTournamentCurrencyId(currencyId, shopId);
            if (!useCredits && !useTour)
                return CancelLocal("ShopPurchaseBlocked", "Purchases for this currency are blocked while Fake Credits mode is active.", out responseBody, out psySig);

            // For normal Item Shop purchases, refuse unknown items instead of charging
            // credits and falling back to a random or empty reward.
            if (useCredits && (offer == null || offer.IsCrate || offer.DeliverableProducts.Count == 0))
                return CancelLocal("ShopItemUnknown", "Shop item was not found in the cached shop catalogue; purchase cancelled locally.", out responseBody, out psySig);

            long totalCost = (long)unitPrice * count;
            int currentBalance = useCredits ? sessionCreditsAmount : sessionTourAmount;
            if (totalCost > currentBalance)
                return CancelLocal("ShopNotEnoughCurrency", "Not enough currency", out responseBody, out psySig);

            var purchased = BuildPurchasedProducts(offer, count, now);
            if (purchased.Count == 0)
                return CancelLocal("ShopItemUnknown", "Could not resolve any item for this purchase; purchase cancelled locally.", out responseBody, out psySig);

            int newBalance = (int)(currentBalance - totalCost);
            if (useCredits) sessionCreditsAmount = newBalance;
            else sessionTourAmount = newBalance;
            SaveLocalWalletBalance();
            inGameBalanceByCurrency[currencyId] = newBalance;

            // Persist in RocketSwap's local spawned inventory registry so items stay in the garage!
            if (purchased.Count > 0 && !string.IsNullOrWhiteSpace(registryPath))
            {
                try
                {
                    LocalProductRegistry.Update(registryPath, items =>
                    {
                        foreach (var prod in purchased)
                        {
                            var stored = (JObject)prod.DeepClone();
                            stored["FakeShopPurchase"] = true;
                            items.Add(stored);
                        }
                    });
                    LocalProductRegistry.RecordSession(registryPath, purchased);
                }
                catch (Exception ex)
                {
                    log?.Invoke("Shop: failed to save purchased items to local registry: " + ex.Message, true);
                }
            }

            // Deliver purchased products to OnlineProductSet so the shop marks them Owned.
            // Do NOT push Currency/Added(-totalCost) here: Rocket League's own
            // PurchaseItemFromShop handler already deducts totalCost from Wallet_TA
            // (and ReapplySessionWalletDeductions keeps Wallet_TA synced on GetPlayerWallet).
            var purchasedCopy = purchased.Select(p => (JObject)p.DeepClone()).ToArray();
            if (purchasedCopy.Length > 0)
            {
                _ = Task.Run(async () =>
                {
                    try
                    {
                        LiveSession session;
                        lock (liveGate) session = liveSession;
                        if (session != null && session.Client.State == WebSocketState.Open && !session.Disconnected.IsCancellationRequested)
                        {
                            await DeliverBatchAsync(purchasedCopy).ConfigureAwait(false);
                        }
                    }
                    catch (Exception ex)
                    {
                        log?.Invoke("Shop: live ownership sync error: " + ex.Message, true);
                    }
                });
            }

            // CurrencyData in PurchaseItemFromShop is for purchased currency packs, NOT
            // remaining wallet balance; leave it empty so the game does not pop up
            // "NEW ITEM: CREDITS" and instead deducts the price cleanly.
            var resultDoc = new JObject
            {
                ["Result"] = new JObject
                {
                    ["ProductData"] = new JArray(purchased),
                    ["CurrencyData"] = new JArray()
                }
            };
            responseBody = Encoding.UTF8.GetBytes(resultDoc.ToString(Formatting.None));
            psySig = Sign(psyTime, responseBody);
            log?.Invoke($"Shop: local purchase completed (shopId={shopId}, costId={costId}, currencyId={currencyId}, cost={totalCost}, remaining={newBalance}, items={purchased.Count}).", false);
            return true;
        }
    }

    private List<JObject> BuildPurchasedProducts(CachedShopOffer offer, int count, long now)
    {
        var result = new List<JObject>();
        if (offer != null && !offer.IsCrate && offer.DeliverableProducts.Count > 0)
        {
            for (int c = 0; c < count; c++)
            {
                foreach (var item in offer.DeliverableProducts)
                {
                    int pid = item.Value<int?>("ProductID") ?? 0;
                    if (pid <= 0) continue;
                    var attrs = NormalizeAttributesForStorage(item["Attributes"] as JArray);
                    int seriesId = item.Value<int?>("SeriesID") ?? 1;
                    result.Add(new JObject
                    {
                        ["ProductID"] = pid,
                        ["InstanceID"] = Guid.NewGuid().ToString("N"),
                        ["SeriesID"] = seriesId,
                        ["TradeHold"] = -2,
                        ["AddedTimestamp"] = now,
                        ["UpdatedTimestamp"] = now,
                        ["Attributes"] = attrs
                    });
                }
            }
            return result;
        }

        // Tournament Cup / Crate purchase: pick random item(s) from crate deliverables or bundled catalog.
        var pool = (offer != null && offer.DeliverableProducts.Count > 0)
            ? offer.DeliverableProducts
            : LoadFallbackTournamentPool();
        if (pool.Count == 0) return result;

        for (int c = 0; c < count; c++)
        {
            var chosen = pool[RandomNumberGenerator.GetInt32(pool.Count)];
            int pid = chosen.Value<int?>("ProductID") ?? 0;
            if (pid <= 0) continue;
            var attrs = NormalizeAttributesForStorage(chosen["Attributes"] as JArray);
            if (attrs.Count == 0 && RandomNumberGenerator.GetInt32(4) == 0)
                attrs.Add(new JObject { ["Key"] = "Painted", ["Value"] = RandomNumberGenerator.GetInt32(1, 14) });
            result.Add(new JObject
            {
                ["ProductID"] = pid,
                ["InstanceID"] = Guid.NewGuid().ToString("N"),
                ["SeriesID"] = 1,
                ["AddedTimestamp"] = now,
                ["UpdatedTimestamp"] = now,
                ["Attributes"] = attrs
            });
        }
        return result;
    }

    private sealed class EquipableCatalog
    {
        public Dictionary<string, List<(int ProductId, bool Paintable)>> ByQuality = new(StringComparer.OrdinalIgnoreCase);
        public List<(int ProductId, bool Paintable)> All = new();
        public HashSet<int> EquipableIds = new();
        public HashSet<int> PaintableIds = new();
        public Dictionary<int, string> QualityById = new();
    }

    private static EquipableCatalog cachedCatalog;
    private static readonly object catalogGate = new();

    private static readonly HashSet<string> EquipableSlots = new(StringComparer.OrdinalIgnoreCase)
    {
        "Body", "Decal", "Wheels", "Rocket Boost", "Topper", "Antenna",
        "Goal Explosion", "Trail", "Paint Finish", "Player Banner", "Avatar Border", "Engine Audio"
    };

    private static readonly HashSet<string> PaintableSlots = new(StringComparer.OrdinalIgnoreCase)
    {
        "Body", "Decal", "Wheels", "Rocket Boost", "Topper", "Antenna", "Goal Explosion", "Trail"
    };

    private static EquipableCatalog LoadEquipableCatalog()
    {
        lock (catalogGate)
        {
            if (cachedCatalog != null && cachedCatalog.All.Count > 0) return cachedCatalog;
            var cat = new EquipableCatalog();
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
                        if (!EquipableSlots.Contains(slot)) continue;
                        if (assetPkg.Contains("genericmystery", StringComparison.OrdinalIgnoreCase) ||
                            assetPkg.Contains("Giftbox", StringComparison.OrdinalIgnoreCase) ||
                            name.EndsWith(" Drop", StringComparison.OrdinalIgnoreCase) ||
                            (pid >= 5298 && pid <= 5303) || (pid >= 5364 && pid <= 5369))
                            continue;
                        bool paintable = PaintableSlots.Contains(slot);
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
            cachedCatalog = cat;
            return cat;
        }
    }

    private static List<JObject> LoadFallbackTournamentPool()
    {
        var cat = LoadEquipableCatalog();
        return cat.All.Select(x => new JObject { ["ProductID"] = x.ProductId, ["Attributes"] = new JArray() }).ToList();
    }
}
