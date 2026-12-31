using System.Text.Json;
using System.Security.Cryptography;
using System.Diagnostics;
using RocketRedirect;
using RedirectEngine = RocketSwapRedirect.RedirectEngine;

static string SupportFile(string name) => Path.Combine(AppContext.BaseDirectory, name);

static IReadOnlyList<CatalogItem> LoadSharedCatalog()
{
    string path = SupportFile("items.json");
    if (!File.Exists(path)) throw new FileNotFoundException("The shared swap catalog is missing.", path);
    using JsonDocument document = JsonDocument.Parse(File.ReadAllText(path));
    JsonElement items = document.RootElement;
    if (items.ValueKind == JsonValueKind.Object &&
        (items.TryGetProperty("Items", out JsonElement upper) || items.TryGetProperty("items", out upper)))
        items = upper;
    return (items.Deserialize<List<CatalogItem>>(EmbeddedData.JsonOptions()) ?? new List<CatalogItem>())
        .Where(item => !string.IsNullOrWhiteSpace(item.Product) && !string.IsNullOrWhiteSpace(item.AssetPackage))
        // Product variants can legitimately share one ProductAsset path (for
        // example the S13 reward decals). They are distinct catalog products
        // and must remain addressable by ID/name instead of being collapsed.
        .GroupBy(item => item.Slot + "\0" + item.Id, StringComparer.OrdinalIgnoreCase)
        .Select(group => group.First())
        .OrderBy(item => item.Slot).ThenBy(item => item.Product)
        .ToList();
}

static IReadOnlyList<byte[]> LoadSharedKeys()
{
    string path = SupportFile("keys.txt");
    if (!File.Exists(path)) throw new FileNotFoundException("The shared swap keys are missing.", path);
    var keys = new List<byte[]>();
    foreach (string line in File.ReadLines(path)) {
        try {
            byte[] key = Convert.FromBase64String(line.Trim());
            if (key.Length is 16 or 24 or 32) keys.Add(key);
        } catch (FormatException) { }
    }
    return keys;
}

static int Fail(string message)
{
    Console.Error.WriteLine(message);
    return 1;
}

static string HashFile(string path)
{
    using FileStream stream = File.OpenRead(path);
    return Convert.ToHexString(SHA256.HashData(stream));
}

static void SetGoldRushColor(string cookedDirectory, string dataRoot, string colorHex, bool restore)
{
    string root = Path.Combine(dataRoot, "GoldRushColor");
    // Most sessions never recolor this boost. A stale redirect journal must
    // not depend on starting an unrelated texture helper just to do nothing.
    // Keep pending recovery mandatory, including malformed records.
    if (restore && !File.Exists(Path.Combine(root, "Active", "gold_rush_color_ranges.json")))
        return;
    string textureRoot = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "custom-textures"));
    string runtime = Path.Combine(textureRoot, "runtime", "rocketswap_custom_texture_injector.exe");
    if (!File.Exists(runtime))
        throw new FileNotFoundException("The Alpha Boost color engine is missing.", runtime);

    string configs = Path.Combine(root, "Configs");
    Directory.CreateDirectory(configs);
    var config = new
    {
        action = restore ? "restore_gold_rush_color" : "apply_gold_rush_color",
        cookedDir = cookedDirectory,
        backupDir = Path.Combine(root, "Active"),
        vanillaBackupDir = Path.Combine(root, "Vanilla"),
        workDir = Path.Combine(root, "Work"),
        keysPath = Path.Combine(textureRoot, "keys.txt"),
        texconvPath = Path.Combine(textureRoot, "texconv.exe"),
        packageName = "Boost_AlphaReward_SF.upk",
        colorHex = string.IsNullOrWhiteSpace(colorHex) ? "#F7A829" : colorHex
    };
    string configPath = Path.Combine(configs, restore ? "restore.json" : "apply.json");
    File.WriteAllText(configPath, JsonSerializer.Serialize(config));

    var start = new ProcessStartInfo(runtime)
    {
        UseShellExecute = false,
        CreateNoWindow = true,
        RedirectStandardOutput = true,
        RedirectStandardError = true,
        WorkingDirectory = Path.GetDirectoryName(runtime) ?? textureRoot
    };
    start.ArgumentList.Add("--config");
    start.ArgumentList.Add(configPath);
    using Process process = Process.Start(start) ?? throw new InvalidOperationException("The Alpha Boost color engine could not start.");
    string output = process.StandardOutput.ReadToEnd();
    string error = process.StandardError.ReadToEnd();
    if (!process.WaitForExit(180000))
    {
        try { process.Kill(entireProcessTree: true); } catch { }
        throw new TimeoutException("The Alpha Boost color operation timed out safely.");
    }
    if (process.ExitCode != 0)
    {
        string message = string.IsNullOrWhiteSpace(output) ? error : output;
        try
        {
            using JsonDocument result = JsonDocument.Parse(output);
            if (result.RootElement.TryGetProperty("message", out JsonElement value))
                message = value.GetString() ?? message;
        }
        catch { }
        throw new InvalidOperationException(string.IsNullOrWhiteSpace(message)
            ? "The Alpha Boost color engine rejected the change."
            : message.Trim());
    }
}

static bool IntroCacheFileIsConfirmedMissing(string file)
{
    var cache = Directory.GetParent(file);
    if (cache is null || !cache.Name.Equals("WebCache", StringComparison.OrdinalIgnoreCase) ||
        !string.Equals(cache.Parent?.Name, "Cache", StringComparison.OrdinalIgnoreCase))
        return false;
    try {
        var attributes = File.GetAttributes(cache.FullName);
        if ((attributes & (FileAttributes.Directory | FileAttributes.ReparsePoint)) != FileAttributes.Directory)
            return false;
    } catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { return false; }
    try { File.GetAttributes(file); return false; }
    catch (FileNotFoundException) { return true; }
    catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { return false; }
}

static void RestoreIntroBrandingAfterGame(string root)
{
    string marker = Path.Combine(root, "installed.json");
    if (!File.Exists(marker)) return;
    using JsonDocument document = JsonDocument.Parse(File.ReadAllText(marker));
    string webCache = document.RootElement.GetProperty("webCache").GetString() ?? "";
    foreach (JsonElement entry in document.RootElement.GetProperty("files").EnumerateArray())
    {
        string name = entry.GetProperty("name").GetString() ?? "";
        if (string.IsNullOrWhiteSpace(name) || name != Path.GetFileName(name))
            throw new InvalidDataException("The intro-branding recovery journal contains an unsafe name.");
        string live = Path.Combine(webCache, name);
        string backup = Path.Combine(root, "TransactionOriginal", name);
        string originalHash = entry.GetProperty("originalSha256").GetString() ?? "";
        string installedHash = entry.GetProperty("installedSha256").GetString() ?? "";
        string liveHash = File.Exists(live) ? HashFile(live) : "";
        if (liveHash.Equals(originalHash, StringComparison.OrdinalIgnoreCase)) continue;
        if (liveHash.Length == 0 && IntroCacheFileIsConfirmedMissing(live)) continue;
        if (!liveHash.Equals(installedHash, StringComparison.OrdinalIgnoreCase) || !File.Exists(backup) ||
            !HashFile(backup).Equals(originalHash, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("A Rocket League start-screen cache file changed unexpectedly; recovery was preserved.");
        string stage = live + ".rocketswap-intro-restore";
        File.Copy(backup, stage, overwrite: true);
        if (!HashFile(stage).Equals(originalHash, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("The staged start-screen recovery file failed verification.");
        File.Move(stage, live, overwrite: true);
    }
    File.Delete(marker);
    string transaction = Path.Combine(root, "TransactionOriginal");
    if (Directory.Exists(transaction)) Directory.Delete(transaction, recursive: true);
}

static CatalogItem CloneCatalogItem(CatalogItem value) => new()
{
    Id=value.Id,Product=value.Product,Slot=value.Slot,Quality=value.Quality,
    AssetPackage=value.AssetPackage,AssetPath=value.AssetPath
};

static string PackageOnlyAccent(CatalogItem donor) => donor.Product.ToLowerInvariant() switch {
    string value when value.Contains("bronze") => "Brown_00",
    string value when value.Contains("silver") => "Grey_00",
    string value when value.Contains("gold") => "Yellow_00",
    string value when value.Contains("platinum") => "Blue_00",
    string value when value.Contains("diamond") => "Blue_01",
    string value when value.Contains("grand champion") => "Red_00",
    string value when value.Contains("champion") => "Purple_00",
    _ => "White_00"
};

static string PackageOnlyDonorPath(CatalogItem item)
{
    // The eight S13 rank rewards share skin_metz_SF.upk, but each rank is a
    // separate export. The public catalogue only records the package root,
    // which is not specific enough for the isolated visual builder.
    if (item.Slot.Equals("Decal", StringComparison.OrdinalIgnoreCase) &&
        item.AssetPackage.Equals("skin_metz_SF.upk", StringComparison.OrdinalIgnoreCase) &&
        item.Id is >= 7634 and <= 7641)
        return $"skin_metz.skin_metz_{item.Id - 7633:00}";
    return "";
}

// Psyonix occasionally moves an unchanged ProductAsset to a different object
// path/package.  Product ID and label still select the right catalog record,
// so learn the authoritative path reported by the installed TAGame before
// rejecting a user's selection as stale.
static bool RepairInstalledCatalogPackage(CatalogItem item,
    CatalogValidationResult validation,string cookedDirectory)
{
    bool changed=false;
    foreach(string rejection in validation.RejectionExamples)
    {
        if(!rejection.StartsWith(item.Product+": ",StringComparison.OrdinalIgnoreCase))continue;
        const string packageMarker="catalog package is stale (game uses ";
        int package=rejection.IndexOf(packageMarker,StringComparison.OrdinalIgnoreCase);
        if(package>=0&&rejection.EndsWith(')'))
        {
            string actual=rejection.Substring(package+packageMarker.Length,
                rejection.Length-(package+packageMarker.Length)-1).Trim();
            string[] candidates={actual+".upk",actual+"_SF.upk"};
            string? installed=candidates.FirstOrDefault(name=>File.Exists(Path.Combine(cookedDirectory,name)));
            if(installed is not null){item.AssetPackage=installed;changed=true;}
        }
    }
    return changed;
}

static bool ContainsOnlyInstalledMetadataChanges(CatalogValidationResult validation,
    int selectionCount)
{
    if(validation.Supported.Count+validation.RejectionExamples.Count<selectionCount)return false;
    return validation.RejectionExamples.All(value=>
        value.Contains("catalog path is stale (game uses ",StringComparison.OrdinalIgnoreCase)||
        value.Contains("catalog package is stale (game uses ",StringComparison.OrdinalIgnoreCase));
}

// Painted auxiliary packages are independent of TAGame.upk. Restore their
// pristine copies before adopting a new game base, otherwise replaying a
// selection could treat an old painted package as its new original.
static void RestorePristineAuxiliaries(RedirectState stale, string cookedDirectory)
{
    foreach (AuxiliaryFileState auxiliary in stale.AuxiliaryFiles ?? new List<AuxiliaryFileState>())
    {
        string live = Path.Combine(cookedDirectory, Path.GetFileName(auxiliary.RelativePath));
        if (!File.Exists(live) || !File.Exists(auxiliary.BaseBackupPath)) continue;
        string liveHash = HashFile(live);
        string backupHash = HashFile(auxiliary.BaseBackupPath);
        if (liveHash.Equals(auxiliary.CurrentHash, StringComparison.OrdinalIgnoreCase) &&
            backupHash.Equals(auxiliary.BaseHash, StringComparison.OrdinalIgnoreCase))
            File.Copy(auxiliary.BaseBackupPath, live, overwrite: true);
    }
}

// Unmodified TAGame.upk revisions verified for Rocket League 10897 and its
// later updates. Only the game itself produces these, so redirects recorded
// against an older TAGame.upk no longer exist in the game. The Python helpers
// keep the same list; test_stock_tagame_lists.py fails when they differ.
static bool IsVerifiedStockTagame(string cookedDirectory)
{
    string live = Path.Combine(cookedDirectory, "TAGame.upk");
    if (!File.Exists(live)) return false;
    string hash = HashFile(live);
    return new[] {
        "ceda0affb4986cfa6600d35276f6663cbedfc4d18212474b45e3a335d0e44972",
        "6294bbe9ed83f7590e68dfde6a2b4ce7a3dd4268966ef89a0c4f69ac639bccb9",
        "599bbd96ae751d7700484c287a94906b090ecd4c1e4c77493e5c9628cce34215",
        "b233261704826de92b5b58332152e3ec986da1febbac712629681a9a7adea0a1",
        "a2ddd009f8d6266ae39199375f8646466714d8bb9127187d90e306b52ec04eea",
    }.Contains(hash, StringComparer.OrdinalIgnoreCase);
}

// Reports 25/26: a game update replaced TAGame.upk under active redirects.
// Restoring the old immutable base would put the pre-update file back, so
// adopt the verified new stock file with no redirects active instead.
// Equipped swaps are applied again later in the launch.
static string ClearRedirectsAfterGameUpdate(RedirectEngine engine, string cookedDirectory,
    IReadOnlyList<CatalogItem> catalog)
{
    RestorePristineAuxiliaries(engine.LoadState(), cookedDirectory);
    return engine.AdoptVerifiedGameUpdate(cookedDirectory, catalog).Message;
}

static void RecoverGameUpdate(RedirectEngine engine, string cookedDirectory,
    IReadOnlyList<CatalogItem> catalog)
{
    RedirectState stale = engine.LoadState();
    List<RedirectMapping> selections = stale.Active.ToList();
    RestorePristineAuxiliaries(stale, cookedDirectory);

    engine.AdoptVerifiedGameUpdate(cookedDirectory, catalog);
    var skipped = new List<string>();
    foreach (RedirectMapping selection in selections)
    {
        try
        {
            CatalogItem? target = catalog.FirstOrDefault(item =>
                item.Id == selection.TargetId &&
                item.Slot.Equals(selection.TargetSlot, StringComparison.OrdinalIgnoreCase));
            CatalogItem? donor = catalog.FirstOrDefault(item =>
                item.Id == selection.DonorId &&
                item.Slot.Equals(selection.TargetSlot, StringComparison.OrdinalIgnoreCase));
            if (target is null || donor is null)
                throw new InvalidDataException("catalog entry is no longer available");
            CatalogValidationResult validation = engine.GetValidatedCatalog(cookedDirectory, new[] { target, donor });
            if (validation.Supported.Count != 2)
                throw new InvalidDataException("ProductAssets no longer validate");
            PaintOption? paint = string.IsNullOrWhiteSpace(selection.PaintInternal) ? null :
                engine.GetPaints(cookedDirectory).FirstOrDefault(value =>
                    value.Internal.Equals(selection.PaintInternal, StringComparison.OrdinalIgnoreCase));
            if (!string.IsNullOrWhiteSpace(selection.PaintInternal) && paint is null)
                throw new InvalidDataException("paint is no longer available");
            engine.Apply(cookedDirectory, target, donor, useDonorThumbnail: false, paint);
        }
        catch (Exception error)
        {
            skipped.Add($"{selection.TargetLabel} -> {selection.DonorLabel}: {error.Message}");
        }
    }
    if (skipped.Count > 0)
        Console.Error.WriteLine("Game update recovery skipped incompatible swap(s): " + string.Join("; ", skipped));
}

try
{
    if (args.Length == 0) return Fail("Missing command.");
    string command = args[0].ToLowerInvariant();
    string Value(string name)
    {
        int index = Array.FindIndex(args, value =>
            value.Equals(name, StringComparison.OrdinalIgnoreCase));
        return index >= 0 && index + 1 < args.Length ? args[index + 1] : "";
    }

    string requestedDataRoot = Value("--data-root");
    string dataRoot = string.IsNullOrWhiteSpace(requestedDataRoot)
        ? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData),
            "RocketSwapRS", "ItemRedirectEngine")
        : Path.GetFullPath(requestedDataRoot);
    if (command == "restore-after-game")
    {
        // Do not hold the transaction gate while the game is running. Acquire
        // it after exit, before opening or recovering any shared swap state.
        DateTime deadline = DateTime.UtcNow.AddHours(12);
        while (System.Diagnostics.Process.GetProcessesByName("RocketLeague").Length > 0)
        {
            if (DateTime.UtcNow >= deadline)
                return Fail("Timed out waiting for Rocket League to close; reopen RocketSwap to restore swaps.");
            Thread.Sleep(1000);
        }
        command = "restore-all";
    }
    using var operationGate = new SwapperOperationGate(dataRoot);
    IReadOnlyList<CatalogItem> catalog = LoadSharedCatalog();
    var engine = new RedirectEngine(LoadSharedKeys(), dataRoot, enforceGameClosed: true);
    var bodySwaps = new BodySwapStore(dataRoot, AppContext.BaseDirectory);

    if (command == "verify")
    {
        int.TryParse(Value("--target-id"), out int expectedTarget);
        int.TryParse(Value("--donor-id"), out int expectedDonor);
        string expectedPaint = Value("--paint");
        if (expectedPaint.Equals("none", StringComparison.OrdinalIgnoreCase)) expectedPaint = "";
        if (expectedTarget <= 0 || expectedDonor <= 0)
            return Fail("Swap verification requires exact target and replacement IDs.");
        bool MatchesHash(string path, string hash) => File.Exists(path) &&
            !string.IsNullOrWhiteSpace(hash) && HashFile(path).Equals(hash, StringComparison.OrdinalIgnoreCase);
        BodySwapRecord? body = bodySwaps.Active.FirstOrDefault(item => item.TargetId == expectedTarget);
        if (body is not null)
        {
            if (body.DonorId != expectedDonor ||
                !body.PaintInternal.Equals(expectedPaint, StringComparison.OrdinalIgnoreCase) ||
                !MatchesHash(body.LivePath, body.CurrentHash))
                return Fail("The installed body swap does not match the selected item and paint. Apply it again before launching.");
        }
        else
        {
            RedirectState state = engine.LoadState();
            RedirectMapping? mapping = state.Active.FirstOrDefault(item => item.TargetId == expectedTarget);
            // Fixed-finish S13 rewards use a canonical internal accent even
            // when the saved selection requests their normal unpainted finish.
            CatalogItem? expectedCatalogDonor = catalog.FirstOrDefault(item => item.Id == expectedDonor);
            if (expectedPaint.Length == 0 && mapping?.PaintInternal.Length > 0 && expectedDonor is >= 7634 and <= 7641 &&
                expectedCatalogDonor?.AssetPackage.Equals("skin_metz_SF.upk", StringComparison.OrdinalIgnoreCase) == true)
                expectedPaint = PackageOnlyAccent(expectedCatalogDonor);
            if (mapping is null || mapping.DonorId != expectedDonor ||
                !mapping.PaintInternal.Equals(expectedPaint, StringComparison.OrdinalIgnoreCase))
                return Fail("The selected item and paint are not the installed swap. Apply it again before launching.");
            if (!MatchesHash(Path.Combine(state.CookedDirectory, "TAGame.upk"), state.CurrentHash))
                return Fail("The installed item redirects changed after preparation. Restore and apply the swap again.");
            foreach (AuxiliaryFileState auxiliary in state.AuxiliaryFiles)
            {
                string cookedPrefix = Path.GetFullPath(state.CookedDirectory).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
                string path = Path.GetFullPath(Path.Combine(state.CookedDirectory, auxiliary.RelativePath));
                if (!path.StartsWith(cookedPrefix, StringComparison.OrdinalIgnoreCase) ||
                    !MatchesHash(path, auxiliary.CurrentHash))
                    return Fail("A prepared painted-item package changed after the swap. Restore and apply the swap again.");
                if (auxiliary.Kind == "paint")
                {
                    if (!MatchesHash(auxiliary.BaseBackupPath, auxiliary.BaseHash))
                        return Fail("The painted-item recovery backup failed verification.");
                    RocketSwapRedirect.EncryptedPackageLayout.Validate(auxiliary.BaseBackupPath, path, LoadSharedKeys());
                }
            }
        }
        Console.WriteLine("Verified the selected item, paint, installed hashes and painted package formats.");
        return 0;
    }

    if(command=="audit-file")
    {
        string file=Value("--file"),auditCooked=Value("--cooked");
        if(!File.Exists(file)||!Directory.Exists(auditCooked))return Fail("Audit-file requires an existing --file and --cooked folder.");
        int.TryParse(Value("--target-id"),out int auditTargetId);int.TryParse(Value("--donor-id"),out int auditDonorId);
        IReadOnlyList<CatalogItem> auditCatalog=auditTargetId>0&&auditDonorId>0
            ? catalog.Where(item=>item.Id==auditTargetId||item.Id==auditDonorId).ToList()
            : catalog;
        CatalogValidationResult audit=TagameProductPatcher.ValidateCatalog(File.ReadAllBytes(file),auditCatalog,auditCooked,LoadSharedKeys());
        Console.WriteLine(JsonSerializer.Serialize(new{file,supported=audit.Supported.Count,rejected=audit.RejectedCount,examples=audit.RejectionExamples.Take(8)}));
        return 0;
    }
    if(command=="repair-baseline")
    {
        string file=Value("--file"),repairCooked=Value("--cooked");
        if(!File.Exists(file)||!Directory.Exists(repairCooked))return Fail("Repair-baseline requires an existing --file and --cooked folder.");
        if(System.Diagnostics.Process.GetProcessesByName("RocketLeague").Length>0)
            return Fail("Close Rocket League before repairing the clean swap baseline.");
        CatalogValidationResult audit=TagameProductPatcher.ValidateCatalog(File.ReadAllBytes(file),catalog,repairCooked,LoadSharedKeys());
        if(audit.Supported.Count<Math.Max(1,catalog.Count*4/5))
            return Fail("The selected recovery backup did not pass full catalog validation.");
        bodySwaps.RestoreAll();
        if(File.Exists(Path.Combine(dataRoot,"transaction.json")))
            return Fail("A swap transaction is still pending; restart RocketSwap before baseline repair.");
        string live=Path.Combine(repairCooked,"TAGame.upk");
        string recovery=Path.Combine(dataRoot,"Recovery");Directory.CreateDirectory(recovery);
        string preserved=Path.Combine(recovery,$"TAGame.before-baseline-repair.{DateTime.UtcNow:yyyyMMddHHmmss}.upk");
        File.Copy(live,preserved,overwrite:false);
        string stage=live+".rsbaseline";string rollback=live+".rsbaseline.rollback";
        try
        {
            File.Copy(file,stage,overwrite:true);
            string expected=HashFile(file);
            if(!HashFile(stage).Equals(expected,StringComparison.OrdinalIgnoreCase))
                return Fail("The staged clean baseline failed verification.");
            File.Replace(stage,live,rollback,ignoreMetadataErrors:true);
            if(!HashFile(live).Equals(expected,StringComparison.OrdinalIgnoreCase))
                throw new IOException("The installed clean baseline failed verification.");
            File.Delete(Path.Combine(dataRoot,"state.json"));
            Console.WriteLine($"Installed and verified clean TAGame baseline {expected[..16]}. The previous file was preserved in Recovery.");
            return 0;
        }
        catch
        {
            if(File.Exists(rollback))File.Copy(rollback,live,overwrite:true);
            throw;
        }
        finally
        {
            try{File.Delete(stage);}catch{}
            try{File.Delete(rollback);}catch{}
        }
    }

    if (command == "verify-local-titles") {
        var titleState = engine.LoadState();
        if (!titleState.Active.Any(RedirectEngine.IsTitleRuntime)) return Fail("Local match title preparation is missing.");
        string titlePackage = Path.Combine(titleState.CookedDirectory, "TAGame.upk");
        if (!File.Exists(titlePackage) || !HashFile(titlePackage).Equals(titleState.CurrentHash, StringComparison.OrdinalIgnoreCase)) return Fail("The prepared local title package changed before launch.");
        byte[] installedTitleBytes = File.ReadAllBytes(titlePackage);
        if (!ReferenceEquals(installedTitleBytes, RocketSwapRedirect.EncryptedPackageLayout.RestoreTitleNameUpdate(installedTitleBytes, LoadSharedKeys())))
            return Fail("The prepared scoreboard title correction is missing.");
        Console.WriteLine("Verified local scoreboard title correction and installed package hash.");
        return 0;
    }
    if (command == "prepare-local-titles") {
        string titleCookedDirectory = Value("--cooked");
        if (!string.IsNullOrWhiteSpace(titleCookedDirectory) &&
            engine.NeedsGameUpdateRecovery(titleCookedDirectory) && IsVerifiedStockTagame(titleCookedDirectory))
            Console.WriteLine(ClearRedirectsAfterGameUpdate(engine, titleCookedDirectory, catalog));
        try { Console.WriteLine(engine.PrepareLocalTitles(titleCookedDirectory).Message); }
        catch (Exception error) when (error is InvalidDataException or InvalidOperationException or IOException)
        {
            // Report 29: say which TAGame.upk could not be prepared. The app skips
            // local titles for this launch; no file was changed.
            string live = Path.Combine(titleCookedDirectory, "TAGame.upk");
            string observed = File.Exists(live) ? HashFile(live).ToLowerInvariant() : "missing";
            return Fail(error.Message + " stage=local_titles package=TAGame.upk observed_sha256=" + observed +
                "\nTechnical cause:\n" + error);
        }
        return 0;
    }
    if (command == "status")
    {
        RedirectState state = engine.LoadState();
        Console.WriteLine(JsonSerializer.Serialize(new {
            ok = true, active = state.Active.Count + bodySwaps.Active.Count,
            cooked = state.CookedDirectory
        }));
        return 0;
    }
    if (command == "list")
    {
        foreach (RedirectMapping mapping in engine.LoadState().Active.Where(m => !RedirectEngine.IsTitleRuntime(m)))
        {
            static string Clean(string value) => (value ?? "").Replace('\t', ' ').Replace('\r', ' ').Replace('\n', ' ');
            Console.WriteLine(string.Join('\t', Clean(mapping.TargetLabel), Clean(mapping.DonorLabel),
                Clean(mapping.TargetSlot), Clean(mapping.PaintLabel)));
        }
        foreach (BodySwapRecord mapping in bodySwaps.Active)
        {
            static string CleanBody(string value) => (value ?? "").Replace('\t', ' ').Replace('\r', ' ').Replace('\n', ' ');
            Console.WriteLine(string.Join('\t', CleanBody(mapping.TargetLabel), CleanBody(mapping.DonorLabel),
                "Body", CleanBody(mapping.PaintLabel)));
        }
        return 0;
    }
    if (command == "paints")
    {
        string paletteCooked = Value("--cooked");
        if (string.IsNullOrWhiteSpace(paletteCooked)) return Fail("Paints requires --cooked.");
        foreach (PaintOption paletteEntry in engine.GetPaints(paletteCooked))
        {
            float[] linear = paletteEntry.Colors.FirstOrDefault() ?? Array.Empty<float>();
            static int Srgb(float value)
            {
                double channel = Math.Clamp(value, 0F, 1F);
                double encoded = channel <= 0.0031308
                    ? channel * 12.92
                    : 1.055 * Math.Pow(channel, 1.0 / 2.4) - 0.055;
                return Math.Clamp((int)Math.Round(encoded * 255.0), 0, 255);
            }
            string rgb = linear.Length >= 3
                ? $"{Srgb(linear[0]):X2}{Srgb(linear[1]):X2}{Srgb(linear[2]):X2}"
                : "000000";
            Console.WriteLine($"{paletteEntry.Internal}\t{paletteEntry.Label}\t{rgb}");
        }
        return 0;
    }
    if (command == "restore-all")
    {
        RedirectState state = engine.LoadState();
        bool restoredCentral = state.Active.Count > 0;
        string message="No central redirects were active.";
        if(restoredCentral)
        {
            // Session cleanup, another app build or game verification can put
            // an auxiliary decal back to stock while TAGame still matches.
            // Preserve changed files, verify immutable backups and restore
            // them through the same recovery transaction as TAGame drift.
            bool auxiliaryDrift = state.AuxiliaryFiles.Any(item => {
                string path = Path.GetFullPath(Path.Combine(state.CookedDirectory, item.RelativePath));
                string prefix = Path.GetFullPath(state.CookedDirectory).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
                if (!path.StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
                    throw new InvalidDataException("The swap recovery journal contains an unsafe package path.");
                return File.Exists(path) && !HashFile(path).Equals(item.CurrentHash, StringComparison.OrdinalIgnoreCase);
            });
            bool gameUpdated=!string.IsNullOrWhiteSpace(state.CookedDirectory)&&
                engine.NeedsGameUpdateRecovery(state.CookedDirectory)&&IsVerifiedStockTagame(state.CookedDirectory);
            if(gameUpdated)
                message=ClearRedirectsAfterGameUpdate(engine,state.CookedDirectory,catalog);
            else
            {
                OperationResult result=!string.IsNullOrWhiteSpace(state.CookedDirectory)&&
                    (auxiliaryDrift || engine.NeedsGameUpdateRecovery(state.CookedDirectory))
                    ? engine.PreserveUnexpectedChangesAndRestoreAll()
                    : engine.RestoreAll();
                message=result.Message;
            }
        }
        RedirectState verified=engine.LoadState();
        // An inactive journal's baseline can contain a lower session layer
        // (underglow or colors) that has since been restored. It no longer owns
        // TAGame. Only verify a central package we restored in this operation,
        // before launching any other cleanup helpers.
        if(restoredCentral && !string.IsNullOrWhiteSpace(verified.CookedDirectory)&&
           !string.IsNullOrWhiteSpace(verified.BaseHash))
        {
            string live=Path.Combine(verified.CookedDirectory,"TAGame.upk");
            if(!File.Exists(live)||!HashFile(live).Equals(verified.BaseHash,StringComparison.OrdinalIgnoreCase))
                return Fail("Restore verification failed: TAGame.upk does not match the immutable pre-swap backup.");
        }
        bodySwaps.RestoreAll();
        if (!string.IsNullOrWhiteSpace(state.CookedDirectory))
            SetGoldRushColor(state.CookedDirectory, dataRoot, "", restore: true);
        if(verified.Active.Count!=0||bodySwaps.Active.Count!=0)
            return Fail("Restore verification failed: one or more swaps are still recorded as active.");
        RestoreIntroBrandingAfterGame(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
            "RocketSwapRS", "IntroLogo"));
        Console.WriteLine(message+" Restored and verified all rebuilt body packages and launch branding.");
        return 0;
    }
    if (command == "restore-one")
    {
        string targetLabel = Value("--target");
        if (string.IsNullOrWhiteSpace(targetLabel)) return Fail("Restore-one requires --target.");
        RedirectState beforeRestore = engine.LoadState();
        bool restoresGoldRush = beforeRestore.Active.Any(mapping =>
            mapping.TargetLabel.Equals(targetLabel, StringComparison.OrdinalIgnoreCase) &&
            mapping.DonorLabel.Contains("Gold Rush", StringComparison.OrdinalIgnoreCase));
        if (bodySwaps.RestoreOne(targetLabel)) {
            RedirectState remaining = engine.LoadState();
            if (remaining.Active.Count > 0)
            {
                engine.RebuildActive();
                bodySwaps.ComposeActiveBodyPaintIntoDecals(engine, remaining.CookedDirectory);
            }
            Console.WriteLine($"Restored the original {targetLabel} body package and rebuilt its active decals.");
            return 0;
        }
        RedirectState state = engine.LoadState();
        if (!string.IsNullOrWhiteSpace(state.CookedDirectory) &&
            engine.NeedsGameUpdateRecovery(state.CookedDirectory))
        {
            RecoverGameUpdate(engine, state.CookedDirectory, catalog);
            state = engine.LoadState();
        }
        var keep = state.Active.Where(mapping =>
            !mapping.TargetLabel.Equals(targetLabel, StringComparison.OrdinalIgnoreCase)).ToList();
        // Restore-one is also used to remove a saved next-launch selection.
        // RocketSwap may already have restored all physical packages when the
        // previous game session ended. Treat that state as a successful,
        // idempotent restore instead of turning an already-safe UPK into an
        // error that leaves a stale row in the UI.
        if (keep.Count == state.Active.Count) {
            Console.WriteLine($"{targetLabel} was already restored; no active package mapping remained.");
            return 0;
        }
        string cookedDirectory = state.CookedDirectory;
        OperationResult restored = engine.RestoreAll();
        if (string.IsNullOrWhiteSpace(cookedDirectory) || keep.Count == 0) {
            if (restoresGoldRush && !string.IsNullOrWhiteSpace(cookedDirectory))
                SetGoldRushColor(cookedDirectory, dataRoot, "", restore: true);
            Console.WriteLine(restored.Message); return 0;
        }
        foreach (RedirectMapping mapping in keep)
        {
            if (RedirectEngine.IsTitleRuntime(mapping)) { engine.PrepareLocalTitles(cookedDirectory); continue; }
            CatalogItem? savedTarget = catalog.FirstOrDefault(item =>
                item.Slot.Equals(mapping.TargetSlot, StringComparison.OrdinalIgnoreCase) &&
                item.Product.Equals(mapping.TargetLabel, StringComparison.OrdinalIgnoreCase));
            CatalogItem? savedDonor = catalog.FirstOrDefault(item =>
                item.Slot.Equals(mapping.TargetSlot, StringComparison.OrdinalIgnoreCase) &&
                item.Product.Equals(mapping.DonorLabel, StringComparison.OrdinalIgnoreCase));
            if (savedTarget is null || savedDonor is null)
                return Fail("Original files were restored, but another saved redirect could not be rebuilt safely.");
            PaintOption? savedPaint = string.IsNullOrWhiteSpace(mapping.PaintLabel) ? null :
                engine.GetPaints(cookedDirectory).FirstOrDefault(value =>
                    value.Label.Equals(mapping.PaintLabel, StringComparison.OrdinalIgnoreCase));
            engine.Apply(cookedDirectory, savedTarget, savedDonor, useDonorThumbnail: false, savedPaint);
        }
        bodySwaps.ComposeActiveBodyPaintIntoDecals(engine, cookedDirectory);
        if (restoresGoldRush)
            SetGoldRushColor(cookedDirectory, dataRoot, "", restore: true);
        Console.WriteLine("The selected swap was reverted and the remaining redirects were rebuilt.");
        return 0;
    }
    if (command != "apply" && command != "validate") return Fail("Unknown command.");

    string cooked = Value("--cooked");
    string slot = Value("--slot");
    slot = slot.ToLowerInvariant() switch {
        "bodies" => "Body",
        "boosts" or "rocket boosts" => "Rocket Boost",
        "decals" => "Decal",
        "toppers" => "Topper",
        "antennas" => "Antenna",
        "trails" => "Trail",
        "goal explosions" or "explosions" => "Goal Explosion",
        "banners" or "player banners" => "Player Banner",
        "player anthems" => "Player Anthem",
        "engine audios" => "Engine Audio",
        "avatar borders" => "Avatar Border",
        "paint finishes" => "Paint Finish",
        "crates" => "Crate",
        "blueprints" => "Blueprint",
        "boost audios" => "Boost Audio",
        "player titles" => "Player Title",
        "currencies" => "Currency",
        _ => slot
    };
    string targetName = Value("--target");
    string donorName = Value("--donor");
    int.TryParse(Value("--target-id"), out int targetId);
    int.TryParse(Value("--donor-id"), out int donorId);
    string paintName = Value("--paint");
    string boostColor = Value("--boost-color");
    if (string.IsNullOrWhiteSpace(cooked) || string.IsNullOrWhiteSpace(slot) ||
        string.IsNullOrWhiteSpace(targetName) || string.IsNullOrWhiteSpace(donorName))
        return Fail("Apply requires --cooked, --slot, --target and --donor.");

    // TAGame.upk is also edited by Car Colours and can be replaced by a game
    // update/Verify.  The old bridge kept reporting stale redirects as active
    // even when their installed hash was gone.  Validate and adopt the new
    // live file as the immutable base before applying the requested redirect.
    if (command == "apply" && !slot.Equals("Body", StringComparison.OrdinalIgnoreCase) &&
        engine.NeedsGameUpdateRecovery(cooked))
        RecoverGameUpdate(engine, cooked, catalog);
    CatalogItem? Find(int id, string name) => catalog.FirstOrDefault(item =>
        item.Id == id && item.Slot.Equals(slot, StringComparison.OrdinalIgnoreCase)) ??
        catalog.FirstOrDefault(item => item.Slot.Equals(slot, StringComparison.OrdinalIgnoreCase) &&
                                       item.Product.Equals(name, StringComparison.OrdinalIgnoreCase));
    CatalogItem? targetSource = Find(targetId, targetName);
    CatalogItem? donorSource = Find(donorId, donorName);
    CatalogItem? target = targetSource is null ? null : CloneCatalogItem(targetSource);
    CatalogItem? donor = donorSource is null ? null : CloneCatalogItem(donorSource);
    if (target is null) return Fail($"{targetName} was not found in the verified {slot} catalog.");
    if (donor is null) return Fail($"{donorName} was not found in the verified {slot} catalog.");

    // Recolouring a body in place uses the same catalog item as its own donor, so
    // the installed catalog only needs to validate that one ProductAsset.
    bool sameItem = target.Id == donor.Id &&
        target.Slot.Equals(donor.Slot, StringComparison.OrdinalIgnoreCase);
    CatalogValidationResult validated = engine.GetValidatedCatalog(cooked, new[] { target, donor });
    bool installedMetadataCompatible = validated.Supported.Count == 2 ||
        (sameItem && validated.Supported.Count >= 1);
    bool packageOnlyDonor = false;
    if(!installedMetadataCompatible&&ContainsOnlyInstalledMetadataChanges(validated,2))
    {
        RepairInstalledCatalogPackage(target,validated,cooked);
        RepairInstalledCatalogPackage(donor,validated,cooked);
        // Build() independently reads the authoritative donor record from this
        // installed TAGame. Leaving this empty opts out of the obsolete path
        // assertion while retaining the verified ProductCode/package identity.
        string donorCode=donor.ProductCode;
        donor.AssetPath="";
        installedMetadataCompatible=donor.ProductCode.Equals(donorCode,StringComparison.OrdinalIgnoreCase);
    }
    if (!installedMetadataCompatible && validated.Supported.Count >= 1)
    {
        string details = string.Join("; ", validated.RejectionExamples);
        string installedDonorPackage = Path.Combine(cooked, Path.GetFileName(donor.AssetPackage));
        bool missingOnlyDonorRecord = details.Contains(donor.Product + ": expected one Product_TA record", StringComparison.OrdinalIgnoreCase) &&
            details.Contains("found 0", StringComparison.OrdinalIgnoreCase);
        if (missingOnlyDonorRecord && File.Exists(installedDonorPackage))
        {
            // Some season-reward visuals live in an installed package but no
            // longer expose a standalone Product_TA row in TAGame.upk. The
            // redirect builder can resolve the unique donor from its verified
            // package; clearing only the stale object-path assertion enables
            // that path without accepting a missing or ambiguous package.
            donor.AssetPath = PackageOnlyDonorPath(donor);
            packageOnlyDonor = true;
            installedMetadataCompatible = true;
        }
    }
    if (!installedMetadataCompatible)
    {
        string details = string.Join("; ", validated.RejectionExamples.Take(2));
        if (details.Contains("found 0", StringComparison.OrdinalIgnoreCase))
            return Fail("The selected item is not present in this installed Rocket League build. " +
                        "Verify the game files or install the content update, then try again. " + details);
        return Fail("The installed Rocket League build did not validate both selected ProductAssets. " + details);
    }
    if (command == "validate" && !packageOnlyDonor) {
        Console.WriteLine(engine.ValidateSelection(cooked,target,donor));
        return 0;
    }

    PaintOption? paint = null;
    if (!string.IsNullOrWhiteSpace(paintName) &&
        !paintName.Equals("Unpainted", StringComparison.OrdinalIgnoreCase) &&
        !paintName.Equals("None", StringComparison.OrdinalIgnoreCase))
    {
        paint = engine.GetPaints(cooked).FirstOrDefault(value =>
            value.Label.Equals(paintName, StringComparison.OrdinalIgnoreCase) ||
            value.Internal.Equals(paintName, StringComparison.OrdinalIgnoreCase));
        if (paint is null) return Fail($"Paint '{paintName}' is unavailable in this Rocket League build.");
    }
    // Several S13 competitive-reward decals are package-only visuals: their
    // package is installed, but modern TAGame builds no longer expose a
    // donor Product_TA row. Route an unpainted request through the isolated
    // package builder with the reward tier's canonical accent so the donor
    // package can still be transplanted and verified safely.
    if (packageOnlyDonor && paint is null && slot.Equals("Decal", StringComparison.OrdinalIgnoreCase))
    {
        string inferred = PackageOnlyAccent(donor);
        paint = engine.GetPaints(cooked).FirstOrDefault(value =>
            value.Internal.Equals(inferred, StringComparison.OrdinalIgnoreCase));
        if (paint is null) return Fail("The installed paint palette cannot build this package-only reward decal.");
    }
    if (command == "validate") {
        Console.WriteLine($"Verified package-only reward decal: {target.ProductCode} → {donor.AssetPackage}.");
        return 0;
    }
    if (slot.Equals("Body", StringComparison.OrdinalIgnoreCase))
    {
        string message = bodySwaps.Apply(cooked, target, donor, paint);
        int composed = bodySwaps.ComposeActiveBodyPaintIntoDecals(engine, cooked);
        Console.WriteLine(message + (composed > 0 ? $" Preserved that body paint through {composed} active decal(s)." : ""));
        return 0;
    }
    bool goldRushDonor = donor.Id == 32 ||
        donor.AssetPackage.Equals("Boost_AlphaReward_SF.upk", StringComparison.OrdinalIgnoreCase);
    if (!string.IsNullOrWhiteSpace(boostColor) && !goldRushDonor)
        return Fail("A custom boost color can only be used with (Alpha Reward) Gold Rush.");

    OperationResult applied;
    try
    {
        applied = engine.Apply(cooked, target, donor, useDonorThumbnail: false, paint);
        // Apply() may rebuild/restore packages while composing the redirect.
        // Colour Gold Rush only after that transaction so the freshly patched
        // material is the final version left on disk.
        if (goldRushDonor)
            SetGoldRushColor(cooked, dataRoot, boostColor, restore: string.IsNullOrWhiteSpace(boostColor));
    }
    catch
    {
        if (goldRushDonor)
        {
            try { SetGoldRushColor(cooked, dataRoot, "", restore: true); } catch { }
        }
        throw;
    }
    int compositedDecals = bodySwaps.ComposeActiveBodyPaintIntoDecals(engine, cooked);
    Console.WriteLine(applied.Message + (compositedDecals > 0
        ? $" Preserved the active painted body through {compositedDecals} decal(s)."
        : ""));
    return 0;
}
catch (Exception exception)
{
    return Fail(exception.Message + "\nTechnical cause:\n" + exception);
}
