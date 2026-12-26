using System.Text.Json;
using System.Text.Json.Nodes;
using System.Diagnostics;
using System.Security.Cryptography;
using RocketSwap.Textures;

static int Fail(string message) { Console.WriteLine(JsonSerializer.Serialize(new { success = false, message })); return 1; }
static bool Ok(Dictionary<string, object> result, out string message)
{
    bool ok = result.TryGetValue("ok", out object? value) && value is bool flag && flag;
    message = result.TryGetValue(ok ? "message" : "error", out object? text) ? text?.ToString() ?? "" : "";
    if (message.Length == 0) message = ok ? "Texture operation completed." : "RocketSwap rejected the texture operation.";
    return ok;
}

static bool SameFile(string left, string right)
{
    if (!File.Exists(left) || !File.Exists(right)) return false;
    var a = new FileInfo(left);
    var b = new FileInfo(right);
    if (a.Length != b.Length) return false;
    using var first = File.OpenRead(left);
    using var second = File.OpenRead(right);
    return SHA256.HashData(first).AsSpan().SequenceEqual(SHA256.HashData(second));
}

static void RouteNoDecal(JsonElement root, string action)
{
    var job = JsonNode.Parse(root.GetRawText())!;
    job["action"] = action;
    job["bodyId"] = 4284;
    string folder = root.GetProperty("backupDir").GetString()!;
    Directory.CreateDirectory(folder);
    string path = Path.Combine(folder, "no-decal-job.json");
    string helper = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory,
        "..", "custom-textures", "runtime", "rocketswap_custom_texture_injector.exe"));
    try {
        File.WriteAllText(path, job.ToJsonString());
        var start = new ProcessStartInfo(helper) { UseShellExecute = false, CreateNoWindow = true,
            RedirectStandardOutput = true, RedirectStandardError = true };
        start.ArgumentList.Add("--config");
        start.ArgumentList.Add(path);
        using var process = Process.Start(start) ?? throw new IOException("No Decal helper could not start.");
        var output = process.StandardOutput.ReadToEndAsync();
        var errors = process.StandardError.ReadToEndAsync();
        process.WaitForExit();
        Task.WaitAll(output, errors);
        if (process.ExitCode != 0) throw new IOException("No Decal routing failed: " + output.Result + errors.Result);
    } finally { if (File.Exists(path)) File.Delete(path); }
}

static Dictionary<string, object> RunNoDecalSlot(JsonNode job, string backup)
{
    Directory.CreateDirectory(backup);
    string textures = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "custom-textures"));
    job["workDir"] ??= Path.Combine(backup, "no-decal-work");
    job["keysPath"] ??= Path.Combine(textures, "keys.txt");
    job["texconvPath"] ??= Path.Combine(textures, "texconv.exe");
    string path = Path.Combine(backup, "no-decal-slot-job.json");
    string helper = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory,
        "..", "custom-textures", "runtime", "rocketswap_custom_texture_injector.exe"));
    try {
        File.WriteAllText(path, job.ToJsonString());
        var start = new ProcessStartInfo(helper) { UseShellExecute = false, CreateNoWindow = true,
            RedirectStandardOutput = true, RedirectStandardError = true };
        start.ArgumentList.Add("--config"); start.ArgumentList.Add(path);
        using var process = Process.Start(start) ?? throw new IOException("No Decal material helper could not start.");
        var output = process.StandardOutput.ReadToEndAsync(); var errors = process.StandardError.ReadToEndAsync();
        process.WaitForExit(); Task.WaitAll(output, errors);
        using var response = JsonDocument.Parse(output.Result);
        bool success = response.RootElement.TryGetProperty("success", out var ok) && ok.ValueKind == JsonValueKind.True;
        string message = response.RootElement.TryGetProperty("message", out var detail) ? detail.GetString() ?? "" : "";
        return new() { ["ok"] = success && process.ExitCode == 0, [success ? "message" : "error"] = message };
    } finally { if (File.Exists(path)) File.Delete(path); }
}

static Dictionary<string, object> ApplyBoostSafely(
    Dictionary<string, byte[]> textures, string cooked, string backup)
{
    string live = Path.Combine(cooked, "GFX_Hud_SF.upk");
    if (!File.Exists(live))
        return new() { ["ok"] = false, ["error"] = "GFX_Hud_SF.upk was not found." };

    Directory.CreateDirectory(backup);
    string vanilla = Path.Combine(backup, "GFX_Hud_SF.upk");
    string previousPatch = vanilla + ".patched";
    if (!File.Exists(vanilla))
        File.Copy(live, vanilla, false);
    else if (!SameFile(live, vanilla) && !SameFile(live, previousPatch))
    {
        // Rocket League changed build (or repaired its files). Never feed an old
        // package to the patcher: promote the current clean package to backup.
        File.Copy(live, vanilla, true);
        try { File.Delete(previousPatch); } catch { }
    }

    string stageRoot = Path.Combine(Path.GetTempPath(), "RocketSwap-Boost-" + Guid.NewGuid().ToString("N"));
    string stageCooked = Path.Combine(stageRoot, "CookedPCConsole");
    string stageBackup = Path.Combine(stageRoot, "Backup");
    Directory.CreateDirectory(stageCooked);
    Directory.CreateDirectory(stageBackup);
    string staged = Path.Combine(stageCooked, "GFX_Hud_SF.upk");
    File.Copy(vanilla, staged, false);
    try
    {
        Dictionary<string, object> result = BoostPatcher.ApplyBoost(textures, stageCooked, stageBackup);
        if (!Ok(result, out string error)) return result;
        if (!File.Exists(staged) || new FileInfo(staged).Length < 1024)
            return new() { ["ok"] = false, ["error"] = "The patched HUD package failed validation; the live game file was not changed." };

        // Commit only the completed package. A failure before this point cannot
        // corrupt Rocket League's live GFX_Hud_SF.upk.
        string commit = live + ".rocketswap-new";
        File.Copy(staged, commit, true);
        File.Move(commit, live, true);
        GamePaths.SaveEchoBytes(File.ReadAllBytes(live), vanilla);
        return new() { ["ok"] = true, ["message"] = "Custom boost HUD applied safely." };
    }
    finally
    {
        try { Directory.Delete(stageRoot, true); } catch { }
    }
}

try
{
    if (args.Length != 2 || args[0] != "--config") return Fail("Usage: --config <job.json>");
    using JsonDocument document = JsonDocument.Parse(File.ReadAllText(args[1]));
    JsonElement root = document.RootElement;
    string action = root.GetProperty("action").GetString() ?? "";
    if (action == "prepare_garage")
    {
        Console.WriteLine(JsonSerializer.Serialize(GarageExport.Prepare(root)));
        return 0;
    }
    if (action == "prepare_garage_package")
    {
        DecalPatcher.PrepareGaragePackage(root.GetProperty("packagePath").GetString()!, root.GetProperty("outputPath").GetString()!);
        Console.WriteLine(JsonSerializer.Serialize(new { success = true, message = "Garage package prepared." }));
        return 0;
    }
    if (action == "export_garage_textures")
    {
        var images = DecalPatcher.ExportGarageTextures(root.GetProperty("packagePath").GetString()!,
            root.GetProperty("cookedDir").GetString()!, root.GetProperty("outputDir").GetString()!,
            root.TryGetProperty("textureNames", out var names) ? names.EnumerateArray().Select(x => x.GetString()!).ToArray() : null);
        Console.WriteLine(JsonSerializer.Serialize(new { success = images.Count > 0, textures = images,
            message = images.Count > 0 ? "Garage textures prepared." : "Garage textures unavailable. [RS-G02]" }));
        return images.Count > 0 ? 0 : 1;
    }
    if (action == "inspect_decal_target")
    {
        var inspection = DecalPatcher.InspectNamedSkinArtwork(
            root.GetProperty("skinId").GetInt32(), root.GetProperty("cookedDir").GetString()!);
        Console.WriteLine(JsonSerializer.Serialize(inspection));
        return inspection.TryGetValue("ok", out object? ok) && ok is true ? 0 : 1;
    }
    if (action == "inspect_car_decals")
    {
        var ids = root.GetProperty("skinIds").EnumerateArray().Select(e => e.GetInt32()).ToList();
        var valid = DecalPatcher.FilterUsableNamedSkins(ids, root.GetProperty("cookedDir").GetString()!);
        Console.WriteLine(JsonSerializer.Serialize(new { ok = true, validSkinIds = valid }));
        return 0;
    }
    if (action == "inspect_decal")
    {
        string archive = root.GetProperty("archivePath").GetString() ?? "";
        if (!File.Exists(archive)) return Fail("The uploaded decal archive was not found.");
        var variants = DecalPatcher.ParseZipAll(File.ReadAllBytes(archive));
        Console.WriteLine(JsonSerializer.Serialize(new {
            success = variants.Count != 0,
            message = variants.Count == 0 ? "No valid decal variants were found." :
                $"Validated {variants.Count} decal variant(s).",
            variants = variants.Select(entry => {
                var target = DecalPatcher.ResolveDecalDisplayTarget(entry.BodyId, entry.SkinId);
                return new { entry.ManifestKey, entry.BodyId, entry.SkinId,
                    label = DecalPatcher.BuildVariantLabel(entry),
                    car = target.CarName, skin = target.SkinName,
                    fields = entry.Fields.Keys.ToArray() };
            }).ToArray()
        }));
        return variants.Count == 0 ? 1 : 0;
    }
    if (action == "extract_decal")
    {
        string archive = root.GetProperty("archivePath").GetString() ?? "";
        string manifestKey = root.GetProperty("manifestKey").GetString() ?? "";
        string outputDirectory = root.GetProperty("outputDir").GetString() ?? "";
        if (!File.Exists(archive)) return Fail("The uploaded decal archive was not found.");
        if (string.IsNullOrWhiteSpace(outputDirectory)) return Fail("The decal extraction folder is missing.");
        var entry = DecalPatcher.ParseZipAll(File.ReadAllBytes(archive)).FirstOrDefault(value =>
            value.ManifestKey.Equals(manifestKey, StringComparison.Ordinal));
        if (entry is null) return Fail("The selected decal variant was not found in the uploaded pack.");
        Directory.CreateDirectory(outputDirectory);
        static string SafeTextureName(string value)
        {
            var invalid = Path.GetInvalidFileNameChars().ToHashSet();
            string safe = new string(value.Select(ch => invalid.Contains(ch) ? '_' : ch).ToArray());
            return string.IsNullOrWhiteSpace(safe) ? "texture" : safe;
        }
        var paths = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        int index = 0;
        foreach (var field in entry.Fields)
        {
            string path = Path.Combine(outputDirectory,
                $"{index++:D2}-{SafeTextureName(field.Key)}.png");
            File.WriteAllBytes(path, field.Value);
            paths[field.Key] = Path.GetFullPath(path);
        }
        string? primaryKey = entry.Fields.Keys.FirstOrDefault(key =>
            key.Contains("diffuse", StringComparison.OrdinalIgnoreCase) &&
            !key.Contains("mask", StringComparison.OrdinalIgnoreCase)) ?? entry.Fields.Keys.FirstOrDefault();
        if (primaryKey is null || !paths.TryGetValue(primaryKey, out string? primaryPath))
            return Fail("The selected decal variant contains no usable PNG texture.");
        Console.WriteLine(JsonSerializer.Serialize(new {
            success = true,
            message = $"Extracted {paths.Count} decal texture(s).",
            primaryPath,
            fields = paths
        }));
        return 0;
    }
    string cooked = root.GetProperty("cookedDir").GetString() ?? "";
    string backup = root.GetProperty("backupDir").GetString() ?? "";
    if (!Directory.Exists(cooked)) return Fail("CookedPCConsole was not found.");
    GamePaths.CookedPcConsole = cooked;
    Dictionary<string, object> result;
    if (action == "apply_ball")
        result = BallPatcher.ApplyBall(File.ReadAllBytes(root.GetProperty("diffusePath").GetString()!), cooked, backup);
    else if (action == "restore_ball") result = BallPatcher.RestoreBall(cooked, backup);
    else if (action == "apply_boost_meter")
    {
        var textures = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        foreach (JsonProperty property in root.GetProperty("textures").EnumerateObject())
        {
            string? path = property.Value.GetString();
            if (!string.IsNullOrWhiteSpace(path) && File.Exists(path))
            {
                string key = property.Name.Equals("Tintable", StringComparison.OrdinalIgnoreCase)
                    ? "FillTintablePortion"
                    : property.Name;
                textures[key] = File.ReadAllBytes(path);
            }
        }
        if (textures.Count == 0) return Fail("The boost meter pack contains no usable PNG files.");
        result = ApplyBoostSafely(textures, cooked, backup);
    }
    else if (action == "restore_boost_meter") result = BoostPatcher.RestoreBoost(cooked, backup);
    else if (action == "apply")
    {
        (string JsonKey, string Field)[] fields = {
            ("diffusePath", "diffuse"), ("skinPath", "1_diffuse_skin"),
            ("maskPath", "mask"), ("trimSheetPath", "trimsheet"),
            ("chassisDiffusePath", "chassisdiffuse")
        };
        static string CanonicalFieldKey(string source)
        {
            string key = source.Trim().ToLowerInvariant()
                .Replace('.', '_').Replace('-', '_').Replace(' ', '_');
            while (key.Contains("__")) key = key.Replace("__", "_");
            return key switch
            {
                "d" or "body_d" or "basecolor" or "body_basecolor" => "diffuse",
                "diffuse_skin" => "1_diffuse_skin",
                "skin" or "blankskin" or "body_blankskin" => "1_diffuse_skin",
                "diffuse_skin_mask" or "skin_mask" => "2_diffuse_skin_mask",
                "trim_sheet" or "trim" or "logo" => "trimsheet",
                "chassis_diffuse" or "chassisdiffuse" or "chassis" => "chassisdiffuse",
                _ => key
            };
        }
        DecalPatcher.DecalZipEntry BuildEntry(int bodyId, int? skinId, string name)
        {
            var entry = new DecalPatcher.DecalZipEntry {
                PackName = "RocketSwap custom decal", BodyId = bodyId, SkinId = skinId,
                ManifestKey = "rocketswap-" + bodyId
            };
            if (root.TryGetProperty("decalFields", out JsonElement exactFields) &&
                exactFields.ValueKind == JsonValueKind.Object)
            {
                foreach (JsonProperty field in exactFields.EnumerateObject())
                {
                    string? path = field.Value.GetString();
                    if (string.IsNullOrWhiteSpace(path) || !File.Exists(path)) continue;
                    string key = CanonicalFieldKey(field.Name);
                    // Prefer the explicit 1_Diffuse_Skin export when a pack
                    // also contains a generic Skin alias for the same target.
                    bool genericSkinAlias = key == "1_diffuse_skin" &&
                        field.Name.Equals("skin", StringComparison.OrdinalIgnoreCase);
                    if (genericSkinAlias && entry.Fields.ContainsKey(key)) continue;
                    entry.Fields[key] = File.ReadAllBytes(path);
                    entry.FieldLabels[key] = "Body." + field.Name;
                }
                if (entry.Fields.Count != 0) return entry;
            }
            // Preserve image semantics for loose imports. A diffuse is color
            // artwork; a Skin image is a shader mask.
            if (skinId.GetValueOrDefault() == 0)
            {
                foreach (string jsonKey in new[] { "diffusePath", "skinPath", "skinPackageTexturePath" })
                    if (root.TryGetProperty(jsonKey, out JsonElement path) &&
                        !string.IsNullOrWhiteSpace(path.GetString()) && File.Exists(path.GetString()))
                    {
                        string field = jsonKey == "diffusePath" ? "diffuse" : "1_diffuse_skin";
                        entry.Fields[field] = File.ReadAllBytes(path.GetString()!);
                        entry.FieldLabels[field] = name + ".NoDecal";
                        break;
                    }
                if(root.TryGetProperty("chassisDiffusePath",out JsonElement chassisPath)&&!string.IsNullOrWhiteSpace(chassisPath.GetString())&&File.Exists(chassisPath.GetString())){
                    entry.Fields["chassisdiffuse"]=File.ReadAllBytes(chassisPath.GetString()!);entry.FieldLabels["chassisdiffuse"]="Chassis.Diffuse";
                }
                return entry;
            }
            foreach (var field in fields)
                if (root.TryGetProperty(field.JsonKey, out JsonElement path) &&
                    !string.IsNullOrWhiteSpace(path.GetString()) && File.Exists(path.GetString()))
                {
                    string sourcePath = path.GetString()!;
                    string stem = Path.GetFileNameWithoutExtension(sourcePath).ToLowerInvariant();
                    string exactKey = new[] { "2_diffuse_skin_mask", "1_diffuse_skin",
                        "bodymasks", "masks", "trimsheet", "chassisdiffuse",
                        "curvaturepack", "normal", "detail_emissive" }
                        .FirstOrDefault(token => stem.Contains(token, StringComparison.OrdinalIgnoreCase))
                        ?? field.Field;
                    entry.Fields[exactKey] = File.ReadAllBytes(sourcePath);
                    entry.FieldLabels[exactKey] = name + "." + exactKey;
                }
            if (entry.Fields.Count == 0 &&
                root.TryGetProperty("skinPackageTexturePath", out JsonElement skinPackage) &&
                !string.IsNullOrWhiteSpace(skinPackage.GetString()) &&
                File.Exists(skinPackage.GetString()))
            {
                entry.Fields["1_diffuse_skin"] = File.ReadAllBytes(skinPackage.GetString()!);
                entry.FieldLabels["1_diffuse_skin"] = name + ".skinPackageTexturePath";
            }
            return entry;
        }

        bool routeThroughNoDecal = root.TryGetProperty("routeThroughNoDecal", out JsonElement routeNode) &&
            routeNode.ValueKind == JsonValueKind.True;
        var targets = new List<(int BodyId, int? SkinId, string Name)>();
        if (root.TryGetProperty("decalTargets", out JsonElement targetArray) && targetArray.ValueKind == JsonValueKind.Array)
            foreach (JsonElement target in targetArray.EnumerateArray())
                targets.Add((target.GetProperty("bodyId").GetInt32(),
                    target.TryGetProperty("skinId", out JsonElement targetSkin) ? targetSkin.GetInt32() : null,
                    target.TryGetProperty("carBody", out JsonElement car) ? car.GetString() ?? "Car" : "Car"));
        else
            targets.Add((root.GetProperty("bodyId").GetInt32(),
                root.TryGetProperty("skinId", out JsonElement skin) ? skin.GetInt32() : null,
                root.TryGetProperty("carBody", out JsonElement car) ? car.GetString() ?? "Car" : "Car"));

        var applied = new List<string>();
        var equipTargets = new List<string>();
        result = new Dictionary<string, object> { ["ok"] = false, ["error"] = "No decal target was supplied." };
        DecalPatcher.DecalZipEntry? archivedEntry = null;
        if (root.TryGetProperty("archivePath", out JsonElement archiveNode) &&
            !string.IsNullOrWhiteSpace(archiveNode.GetString()) && File.Exists(archiveNode.GetString()))
        {
            string requestedKey = root.TryGetProperty("manifestKey", out JsonElement keyNode)
                ? keyNode.GetString() ?? "" : "";
            var parsed = DecalPatcher.ParseZipAll(File.ReadAllBytes(archiveNode.GetString()!));
            archivedEntry = string.IsNullOrWhiteSpace(requestedKey)
                ? parsed.FirstOrDefault()
                : parsed.FirstOrDefault(item => item.ManifestKey.Equals(requestedKey, StringComparison.Ordinal));
            if (archivedEntry is null)
                return Fail("The selected decal variant was not found in the uploaded pack.");
        }
        if (routeThroughNoDecal)
        {
            // The embedded material variant crashes the current Rocket League
            // build during startup. Do not write it to the live game again.
            if (targets.Count != 1 || targets[0].BodyId != 4284 ||
                targets[0].SkinId != 8913 || archivedEntry?.SkinId != 8913 || archivedEntry.BodyId != 4284)
                return Fail("Isolated No Decal currently supports Fennec Shinjuku packs only. Other packs were not applied.");
            return Fail("This No Decal method failed live launch testing and has been disabled to protect your game. Your original car file is unchanged.");
        }
        if (targets.Count == 0 || targets.Any(target => target.BodyId < 0))
            return Fail("Choose a compatible car body before applying this pack.");
        if (targets.Count != 1) return Fail("Apply one No Decal car material at a time.");
        if (archivedEntry is not null && archivedEntry.BodyId >= 0 && archivedEntry.BodyId != targets[0].BodyId)
            return Fail("This pack was authored for a different car body. Its shader and UV layout were not changed.");
        if (File.Exists(Path.Combine(backup, "no_decal_slot.json"))) {
            var restoreJob = JsonNode.Parse(root.GetRawText())!;
            restoreJob["action"] = "restore_no_decal_slot";
            var prior = RunNoDecalSlot(restoreJob, backup);
            if (!Ok(prior, out string error)) return Fail(error);
        }
        if (Directory.Exists(backup) && (Directory.EnumerateFiles(backup, "*.bin").Any(path =>
                !path.EndsWith(".patched.bin", StringComparison.OrdinalIgnoreCase)) ||
                Directory.EnumerateFiles(backup, "*.full-package").Any()))
        {
            var previous = DecalPatcher.RestoreDecal(cooked, backup);
            if (!Ok(previous, out string restoreError))
                return Fail("The previously applied decal could not be restored: " + restoreError);
        }
        foreach (var target in targets)
        {
            int? effectiveSkinId = target.SkinId.GetValueOrDefault() > 0
                ? target.SkinId.GetValueOrDefault()
                : 0;
            var entry = archivedEntry is null
                ? BuildEntry(target.BodyId, effectiveSkinId, target.Name)
                : new DecalPatcher.DecalZipEntry {
                    PackName = archivedEntry.PackName,
                    BodyId = target.BodyId,
                    SkinId = effectiveSkinId,
                    ManifestKey = archivedEntry.ManifestKey,
                    Fields = new Dictionary<string, byte[]>(archivedEntry.Fields,
                        StringComparer.OrdinalIgnoreCase),
                    FieldLabels = new Dictionary<string, string>(archivedEntry.FieldLabels,
                        StringComparer.OrdinalIgnoreCase)
                };
            if (entry.Fields.Count == 0) return Fail("The decal contains no usable PNG fields.");
            if (effectiveSkinId.GetValueOrDefault() > 0)
            {
                result = DecalPatcher.ApplyDecal(entry, cooked, backup);
                if (!Ok(result, out string targetMessage))
                {
                    DecalPatcher.RestoreDecal(cooked, backup);
                    return Fail(target.Name + ": " + targetMessage);
                }
            }
            else
            {
                int sourceSkinId = archivedEntry?.SkinId ??
                    (root.TryGetProperty("sourceSkinId", out var sourceSkin) ? sourceSkin.GetInt32() : 0);
                var materialJob = JsonNode.Parse(root.GetRawText())!;
                materialJob["action"] = "apply_no_decal_slot";
                materialJob["bodyId"] = target.BodyId; materialJob["skinId"] = 0;
                materialJob["sourceSkinId"] = sourceSkinId;
                materialJob["bodyPackage"] = DecalPatcher.ResolveDecalTargetUpk(target.BodyId, null)
                    ?? throw new InvalidDataException("The car body package is unavailable.");
                if (sourceSkinId > 0)
                {
                    string? sourcePkg = DecalPatcher.ResolveDecalTargetUpk(target.BodyId, sourceSkinId);
                    if (!string.IsNullOrWhiteSpace(sourcePkg))
                        materialJob["sourcePackage"] = sourcePkg;
                }
                string inputs = Path.Combine(backup, "no-decal-inputs"); Directory.CreateDirectory(inputs);
                var exact = new JsonObject(); int number = 0;
                foreach (var field in entry.Fields) {
                    string image = Path.Combine(inputs, $"{number++:D2}.png");
                    File.WriteAllBytes(image, field.Value); exact[field.Key] = image;
                }
                materialJob["decalFields"] = exact;
                result = RunNoDecalSlot(materialJob, backup);
                if (!Ok(result, out string targetMessage))
                {
                    DecalPatcher.RestoreDecal(cooked, backup);
                    return Fail(target.Name + ": " + targetMessage);
                }
            }
            applied.Add(target.Name);
            var displayTarget = DecalPatcher.ResolveDecalDisplayTarget(entry.BodyId, entry.SkinId);
            string carName = displayTarget.CarName ?? target.Name;
            string skinName = displayTarget.SkinName ?? "No Decal";
            equipTargets.Add(carName + " -> " + skinName);
        }
        result = new Dictionary<string, object> {
            ["ok"] = true,
            ["message"] = routeThroughNoDecal
                ? "Custom decal applied to the No Decal slot. No inventory item was created."
                : "Custom decal applied. Equip " + string.Join(" and ", equipTargets) +
                    " in Rocket League to display it."
        };
    }
    else if (action == "restore") {
        if (File.Exists(Path.Combine(backup, "no_decal_slot.json"))) {
            var job = JsonNode.Parse(root.GetRawText())!; job["action"] = "restore_no_decal_slot";
            var isolated = RunNoDecalSlot(job, backup);
            if (!Ok(isolated, out string error)) return Fail(error);
        }
        if (File.Exists(Path.Combine(backup, "fennec_none_material.json")))
            RouteNoDecal(root, "restore_fennec_none_decal_material");
        result = DecalPatcher.RestoreDecal(cooked, backup);
    }
    else return Fail("Unsupported RocketSwap texture action: " + action);

    bool success = Ok(result, out string message);
    Console.WriteLine(JsonSerializer.Serialize(new { success, message }));
    return success ? 0 : 1;
}
catch (Exception ex) { return Fail(ex.Message); }
