using System.Diagnostics;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Nodes;
using RocketRedirect;
using RedirectEngine = RocketSwapRedirect.RedirectEngine;

internal sealed class BodySwapRecord
{
    public int TargetId { get; set; }
    public string TargetLabel { get; set; } = "";
    public string TargetFile { get; set; } = "";
    public int DonorId { get; set; }
    public string DonorLabel { get; set; } = "";
    public string PaintInternal { get; set; } = "";
    public string PaintLabel { get; set; } = "";
    public string LivePath { get; set; } = "";
    public string BackupPath { get; set; } = "";
    public string BaseHash { get; set; } = "";
    public string CurrentHash { get; set; } = "";
    public DateTimeOffset AppliedAt { get; set; }
}

internal sealed class BodySwapState
{
    public int Version { get; set; } = 1;
    public List<BodySwapRecord> Active { get; set; } = new();
}

internal sealed class CompositePaintTransaction
{
    public string LivePath { get; set; } = "";
    public string RelativePath { get; set; } = "";
    public string OwnerTargetCode { get; set; } = "";
    public string OldHash { get; set; } = "";
    public string NewHash { get; set; } = "";
}

internal sealed class BodySwapStore
{
    private readonly string root;
    private readonly string statePath;
    private readonly string redirectStatePath;
    private readonly string compositeTransactionPath;
    private readonly string sidecarRoot;
    private readonly string patcherPath;
    private readonly string trimPatcherPath;
    private readonly string keysPath;
    private static readonly JsonSerializerOptions JsonOptions = new() { WriteIndented = true };

    internal BodySwapStore(string dataRoot, string bridgeDirectory)
    {
        root = Path.Combine(dataRoot, "BodyPackages");
        statePath = Path.Combine(root, "state.json");
        redirectStatePath = Path.Combine(dataRoot, "state.json");
        compositeTransactionPath = Path.Combine(root, "composite-transaction.json");
        sidecarRoot = Path.Combine(dataRoot, "Backups", "Sidecars");
        patcherPath = Path.Combine(AppContext.BaseDirectory, "BackendCompiled",
            "rocketswap_painted_items_patcher.dist", "rocketswap_painted_items_patcher.exe");
        trimPatcherPath = Path.Combine(AppContext.BaseDirectory, "BackendCompiled",
            "rocketswap_trim_patcher.dist", "rocketswap_trim_patcher.exe");
        keysPath = Path.Combine(AppContext.BaseDirectory, "keys.txt");
        RecoverCompositeTransaction();
    }

    internal IReadOnlyList<BodySwapRecord> Active => Load().Active;

    // Animated/isolated decals carry both their visible PaintColor and a live
    // TrimColor binding. Equipping the skin resolves TrimColor again from the
    // inventory body and replaces a package-baked body paint. Preserve the
    // decal's PaintColor, bake the body trim, and lock that one material binding
    // so combinations such as Black Fennec + Sky Blue Affluenter stay independent.
    // The redirect engine's auxiliary hash is advanced with the file, allowing
    // its normal rebuild/restore transaction to continue owning the decal.
    internal int ComposeActiveBodyPaintIntoDecals(RedirectEngine engine, string cookedDirectory)
    {
        EnsureGameClosed();
        RecoverCompositeTransaction();

        List<BodySwapRecord> paintedBodies = Load().Active
            .Where(item => !string.IsNullOrWhiteSpace(item.PaintInternal))
            .ToList();
        if (paintedBodies.Count == 0) return 0;
        if (!File.Exists(trimPatcherPath))
            throw new FileNotFoundException("The verified decal paint-isolation builder is missing.", trimPatcherPath);

        RedirectState redirectState = engine.LoadState();
        if (redirectState.Active.Count == 0) return 0;
        string cooked = Path.GetFullPath(cookedDirectory).TrimEnd(Path.DirectorySeparatorChar);
        if (!Path.GetFullPath(redirectState.CookedDirectory).TrimEnd(Path.DirectorySeparatorChar)
                .Equals(cooked, StringComparison.OrdinalIgnoreCase))
            throw new InvalidOperationException("The painted body and decal swaps belong to different Rocket League installations.");

        IReadOnlyList<PaintOption> paints = engine.GetPaints(cooked);
        int composed = 0;
        foreach (RedirectMapping mapping in redirectState.Active.Where(item =>
                     item.TargetSlot.Equals("Decal", StringComparison.OrdinalIgnoreCase) &&
                     !string.IsNullOrWhiteSpace(item.PaintInternal)))
        {
            BodySwapRecord? body = paintedBodies.FirstOrDefault(item => DecalBelongsToBody(mapping, item));
            if (body is null) continue;
            PaintOption? paint = paints.FirstOrDefault(item =>
                item.Internal.Equals(body.PaintInternal, StringComparison.OrdinalIgnoreCase));
            if (paint is null)
                throw new InvalidDataException($"The saved {body.PaintLabel} body paint is unavailable in this Rocket League build.");

            AuxiliaryFileState? auxiliary = redirectState.AuxiliaryFiles.SingleOrDefault(item =>
                item.OwnerTargetCode.Equals(mapping.TargetCode, StringComparison.OrdinalIgnoreCase) &&
                item.RelativePath.Equals(mapping.TargetFile, StringComparison.OrdinalIgnoreCase));
            if (auxiliary is null || !auxiliary.Kind.Equals("isolated-paint", StringComparison.OrdinalIgnoreCase))
                continue;

            string live = SafeCookedFile(cooked, auxiliary.RelativePath);
            if (!File.Exists(live) || !HashFile(live).Equals(auxiliary.CurrentHash, StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException(
                    $"Cannot preserve {body.PaintLabel} on {mapping.TargetLabel}: the rebuilt decal changed unexpectedly.");

            string stageDirectory = Path.Combine(root, "CompositeStages", Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(stageDirectory);
            string stage = Path.Combine(stageDirectory, Path.GetFileName(live));
            try
            {
                File.Copy(live, stage, overwrite: false);
                string trimOutput = stage + ".trimmed";
                RunTrimPatcher(new[] {
                    "--package", stage,
                    "--output", trimOutput,
                    "--keys", keysPath,
                    "--color", PaintHex(paint),
                    "--work-dir", Path.Combine(stageDirectory, "PaintWork")
                });
                File.Move(trimOutput, stage, overwrite: true);
                string newHash = HashFile(stage);
                if (newHash.Equals(auxiliary.CurrentHash, StringComparison.OrdinalIgnoreCase)) continue;

                var transaction = new CompositePaintTransaction {
                    LivePath = live,
                    RelativePath = auxiliary.RelativePath,
                    OwnerTargetCode = auxiliary.OwnerTargetCode,
                    OldHash = auxiliary.CurrentHash,
                    NewHash = newHash
                };
                SaveJsonAtomic(compositeTransactionPath, transaction, JsonOptions);
                string nearLive = live + ".rocketswap-composite-" + Guid.NewGuid().ToString("N");
                try
                {
                    File.Copy(stage, nearLive, overwrite: false);
                    if (!HashFile(nearLive).Equals(newHash, StringComparison.OrdinalIgnoreCase))
                        throw new IOException("The composited decal staging check failed.");
                    File.Move(nearLive, live, overwrite: true);
                    if (!HashFile(live).Equals(newHash, StringComparison.OrdinalIgnoreCase))
                        throw new IOException("The installed composited decal failed verification.");
                    auxiliary.CurrentHash = newHash;
                    SaveRedirectStateAndSidecars(redirectState, auxiliary.RelativePath, newHash);
                    File.Delete(compositeTransactionPath);
                    composed++;
                }
                catch
                {
                    try { if (File.Exists(nearLive)) File.Delete(nearLive); } catch { }
                    RecoverCompositeTransaction();
                    throw;
                }
            }
            finally
            {
                try { Directory.Delete(stageDirectory, recursive: true); } catch { }
            }
        }
        return composed;
    }

    internal string Apply(string cookedDirectory, CatalogItem target, CatalogItem donor, PaintOption? paint)
    {
        EnsureGameClosed();
        if (!File.Exists(patcherPath))
            throw new FileNotFoundException("The verified painted-body builder is missing.", patcherPath);
        if (!File.Exists(keysPath))
            throw new FileNotFoundException("The body-package keys are missing.", keysPath);

        string cooked = Path.GetFullPath(cookedDirectory);
        string live = SafeCookedFile(cooked, target.AssetPackage);
        string donorPackage = SafeCookedFile(cooked, donor.AssetPackage);
        if (!File.Exists(live)) throw new FileNotFoundException("The equipped body package is missing.", live);
        if (!File.Exists(donorPackage)) throw new FileNotFoundException("The visual body package is missing.", donorPackage);

        BodySwapState state = Load();
        BodySwapRecord? previous = state.Active.FirstOrDefault(item =>
            item.TargetId == target.Id || item.TargetLabel.Equals(target.Product, StringComparison.OrdinalIgnoreCase));
        if (previous is not null)
        {
            RestoreRecord(previous);
            state.Active.Remove(previous);
            Save(state);
        }

        Directory.CreateDirectory(root);
        string baseHash = HashFile(live);
        string backupDirectory = Path.Combine(root, "Backups");
        Directory.CreateDirectory(backupDirectory);
        string backup = Path.Combine(backupDirectory,
            $"{Path.GetFileNameWithoutExtension(live)}.original.{baseHash[..16]}.upk");
        if (!File.Exists(backup)) File.Copy(live, backup, overwrite: false);
        if (!HashFile(backup).Equals(baseHash, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("The body-package backup failed verification.");

        string stageDirectory = Path.Combine(root, "Stages", Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(stageDirectory);
        string stage = Path.Combine(stageDirectory, Path.GetFileName(live));
        // Same body as its own donor (e.g. Fennec -> Fennec, Black): there is no
        // mesh to transplant, so the body-swap builder (which rejects identical
        // packages) is skipped and the equipped package is recoloured in place.
        bool sameItem = string.Equals(Path.GetFileName(target.AssetPackage),
            Path.GetFileName(donor.AssetPackage), StringComparison.OrdinalIgnoreCase);
        try
        {
            if (sameItem)
            {
                if (paint is null)
                    throw new InvalidOperationException("Recolouring a body in place needs a paint colour.");
                File.Copy(live, stage, overwrite: false);
            }
            else
            {
                RunPatcher(new[] {
                    "--action", "body-swap",
                    "--source-package", donorPackage,
                    "--target-package", live,
                    "--output-package", stage,
                    "--donor-asset-path", donor.AssetPath,
                    "--target-asset-path", target.AssetPath,
                    "--keys", keysPath,
                    "--work-dir", Path.Combine(stageDirectory, "BuildWork")
                });
            }

            if (paint is not null)
            {
                RunPatcher(new[] {
                    "--package", stage,
                    "--keys", keysPath,
                    "--color", PaintHex(paint),
                    "--mode", "body",
                    "--paint-name", paint.Label,
                    "--body-name", donor.Product,
                    "--work-dir", Path.Combine(stageDirectory, "PaintWork")
                });
                string controllerOutput = stage + ".controller";
                RunTrimPatcher(new[] {
                    "--package", stage,
                    "--output", controllerOutput,
                    "--keys", keysPath,
                    "--color", PaintHex(paint),
                    "--work-dir", Path.Combine(stageDirectory, "ControllerWork"),
                    "--mode", "body-controller"
                });
                File.Move(controllerOutput, stage, overwrite: true);
            }

            string outputHash = HashFile(stage);
            var record = new BodySwapRecord {
                TargetId = target.Id,
                TargetLabel = target.Product,
                TargetFile = Path.GetFileName(target.AssetPackage),
                DonorId = donor.Id,
                DonorLabel = donor.Product,
                PaintInternal = paint?.Internal ?? "",
                PaintLabel = paint?.Label ?? "",
                LivePath = live,
                BackupPath = backup,
                BaseHash = baseHash,
                CurrentHash = outputHash,
                AppliedAt = DateTimeOffset.UtcNow
            };

            // Persist the recovery record before replacing the live package so
            // an interrupted commit always has a verified restore path.
            state.Active.Add(record);
            Save(state);
            string nearLive = live + ".rocketswap-stage-" + Guid.NewGuid().ToString("N");
            try
            {
                File.Copy(stage, nearLive, overwrite: false);
                if (!HashFile(nearLive).Equals(outputHash, StringComparison.OrdinalIgnoreCase))
                    throw new IOException("The staged body package failed verification.");
                File.Move(nearLive, live, overwrite: true);
                if (!HashFile(live).Equals(outputHash, StringComparison.OrdinalIgnoreCase))
                    throw new IOException("The installed body package failed verification.");
            }
            catch
            {
                try { if (File.Exists(nearLive)) File.Delete(nearLive); } catch { }
                File.Copy(backup, live, overwrite: true);
                state.Active.Remove(record);
                Save(state);
                throw;
            }

            return sameItem
                ? $"Painted {target.Product} {paint!.Label}."
                : $"Rebuilt {target.Product} as {donor.Product}" +
                  (paint is null ? "." : $" in {paint.Label}.");
        }
        finally
        {
            try { Directory.Delete(stageDirectory, recursive: true); } catch { }
        }
    }

    internal bool RestoreOne(string targetLabel)
    {
        EnsureGameClosed();
        BodySwapState state = Load();
        BodySwapRecord? record = state.Active.FirstOrDefault(item =>
            item.TargetLabel.Equals(targetLabel, StringComparison.OrdinalIgnoreCase));
        if (record is null) return false;
        RestoreRecord(record);
        state.Active.Remove(record);
        Save(state);
        return true;
    }

    internal void RestoreAll()
    {
        EnsureGameClosed();
        BodySwapState state = Load();
        foreach (BodySwapRecord record in state.Active) RestoreRecord(record);
        state.Active.Clear();
        Save(state);
    }

    private Dictionary<string, HashSet<string>>? verifiedStockBodies;

    private bool IsVerifiedStockBody(string packageName, string sha256)
    {
        if (verifiedStockBodies is null)
        {
            var map = new Dictionary<string, HashSet<string>>(StringComparer.OrdinalIgnoreCase);
            string[] candidateDirs = {
                Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "native-avatar", "runtime", "RocketSwap.NativeAvatar", "_internal")),
                Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "native-cosmetics")),
            };
            foreach (string dir in candidateDirs)
            {
                if (!Directory.Exists(dir)) continue;
                foreach (string fileName in new[] { "WheelCamberBodies.json", "WheelCamberBodiesLegacy.json" })
                {
                    string file = Path.Combine(dir, fileName);
                    if (!File.Exists(file)) continue;
                    try
                    {
                        using JsonDocument doc = JsonDocument.Parse(File.ReadAllText(file));
                        if (doc.RootElement.ValueKind != JsonValueKind.Object) continue;
                        foreach (JsonProperty prop in doc.RootElement.EnumerateObject())
                        {
                            if (!map.TryGetValue(prop.Name, out HashSet<string>? set))
                            {
                                set = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                                map[prop.Name] = set;
                            }
                            if (prop.Value.ValueKind == JsonValueKind.String)
                            {
                                string? h = prop.Value.GetString();
                                if (!string.IsNullOrWhiteSpace(h)) set.Add(h);
                            }
                            else if (prop.Value.ValueKind == JsonValueKind.Array)
                            {
                                foreach (JsonElement item in prop.Value.EnumerateArray())
                                {
                                    string? h = item.GetString();
                                    if (!string.IsNullOrWhiteSpace(h)) set.Add(h);
                                }
                            }
                        }
                    }
                    catch { }
                }
                if (map.Count > 0) break;
            }
            verifiedStockBodies = map;
        }
        return verifiedStockBodies.TryGetValue(packageName, out HashSet<string>? hashes) && hashes.Contains(sha256);
    }

    private void RestoreRecord(BodySwapRecord record)
    {
        if (!File.Exists(record.BackupPath) ||
            !HashFile(record.BackupPath).Equals(record.BaseHash, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException($"Backup verification failed for {record.TargetLabel}.");
        if (File.Exists(record.LivePath))
        {
            string liveHash = HashFile(record.LivePath);
            if (!liveHash.Equals(record.CurrentHash, StringComparison.OrdinalIgnoreCase) &&
                !liveHash.Equals(record.BaseHash, StringComparison.OrdinalIgnoreCase))
            {
                if (IsVerifiedStockBody(Path.GetFileName(record.LivePath), liveHash))
                    return;
                throw new InvalidDataException(
                    $"{record.TargetLabel} changed after the body swap. Verify Rocket League before restoring it.");
            }
            if (liveHash.Equals(record.BaseHash, StringComparison.OrdinalIgnoreCase)) return;
        }
        File.Copy(record.BackupPath, record.LivePath, overwrite: true);
        if (!HashFile(record.LivePath).Equals(record.BaseHash, StringComparison.OrdinalIgnoreCase))
            throw new IOException($"Could not verify the restored {record.TargetLabel} package.");
    }

    private void RunPatcher(IEnumerable<string> arguments)
    {
        RunTool(patcherPath, arguments, "body builder");
    }

    private void RunTrimPatcher(IEnumerable<string> arguments)
    {
        RunTool(trimPatcherPath, arguments, "decal trim builder");
    }

    private static void RunTool(string executable, IEnumerable<string> arguments, string label)
    {
        var info = new ProcessStartInfo(executable) {
            UseShellExecute = false,
            CreateNoWindow = true,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            WorkingDirectory = Path.GetDirectoryName(executable)!
        };
        foreach (string argument in arguments) info.ArgumentList.Add(argument);
        using Process process = Process.Start(info) ?? throw new InvalidOperationException($"The {label} could not start.");
        Task<string> stdout = process.StandardOutput.ReadToEndAsync();
        Task<string> stderr = process.StandardError.ReadToEndAsync();
        if (!process.WaitForExit(300_000))
        {
            try { process.Kill(entireProcessTree: true); } catch { }
            throw new TimeoutException($"The {label} exceeded five minutes and was stopped.");
        }
        string output = stdout.GetAwaiter().GetResult().Trim();
        string error = stderr.GetAwaiter().GetResult().Trim();
        if (process.ExitCode != 0)
            throw new InvalidDataException(string.IsNullOrWhiteSpace(error) ? output : error);
    }

    private BodySwapState Load()
    {
        if (!File.Exists(statePath)) return new BodySwapState();
        return JsonSerializer.Deserialize<BodySwapState>(File.ReadAllText(statePath), JsonOptions)
               ?? throw new InvalidDataException("The body-swap recovery state is invalid.");
    }

    private void Save(BodySwapState state)
    {
        Directory.CreateDirectory(root);
        string temporary = statePath + ".tmp";
        File.WriteAllText(temporary, JsonSerializer.Serialize(state, JsonOptions));
        File.Move(temporary, statePath, overwrite: true);
    }

    private void RecoverCompositeTransaction()
    {
        if (!File.Exists(compositeTransactionPath)) return;
        CompositePaintTransaction transaction =
            JsonSerializer.Deserialize<CompositePaintTransaction>(
                File.ReadAllText(compositeTransactionPath), JsonOptions)
            ?? throw new InvalidDataException("The body/decal composite recovery state is invalid.");
        if (!File.Exists(transaction.LivePath))
            throw new FileNotFoundException("The composited decal is missing during recovery.", transaction.LivePath);

        string liveHash = HashFile(transaction.LivePath);
        if (liveHash.Equals(transaction.OldHash, StringComparison.OrdinalIgnoreCase))
        {
            File.Delete(compositeTransactionPath);
            return;
        }
        if (!liveHash.Equals(transaction.NewHash, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("The composited decal matches neither side of its interrupted transaction.");
        if (!File.Exists(redirectStatePath))
            throw new FileNotFoundException("The decal redirect state is missing during composite recovery.", redirectStatePath);

        RedirectState redirectState = JsonSerializer.Deserialize<RedirectState>(
            File.ReadAllText(redirectStatePath), EmbeddedData.JsonOptions())
            ?? throw new InvalidDataException("The decal redirect state is invalid during composite recovery.");
        AuxiliaryFileState? auxiliary = redirectState.AuxiliaryFiles.SingleOrDefault(item =>
            item.OwnerTargetCode.Equals(transaction.OwnerTargetCode, StringComparison.OrdinalIgnoreCase) &&
            item.RelativePath.Equals(transaction.RelativePath, StringComparison.OrdinalIgnoreCase));
        if (auxiliary is null)
            throw new InvalidDataException("The interrupted body/decal composite no longer has an owning redirect.");
        auxiliary.CurrentHash = transaction.NewHash;
        SaveRedirectStateAndSidecars(redirectState, transaction.RelativePath, transaction.NewHash);
        File.Delete(compositeTransactionPath);
    }

    private void SaveRedirectStateAndSidecars(RedirectState state, string relativePath, string currentHash)
    {
        SaveJsonAtomic(redirectStatePath, state, EmbeddedData.JsonOptions());
        if (!Directory.Exists(sidecarRoot)) return;
        foreach (string sidecar in Directory.EnumerateFiles(sidecarRoot, "redirect_*.sbbk"))
        {
            JsonNode? rootNode;
            try { rootNode = JsonNode.Parse(File.ReadAllText(sidecar)); }
            catch (JsonException) { continue; }
            if (rootNode?["auxiliaryFiles"] is not JsonArray files) continue;
            bool changed = false;
            foreach (JsonNode? node in files)
            {
                if (node is not JsonObject entry) continue;
                string savedPath = entry["RelativePath"]?.GetValue<string>() ??
                                   entry["relativePath"]?.GetValue<string>() ?? "";
                if (!savedPath.Equals(relativePath, StringComparison.OrdinalIgnoreCase)) continue;
                string hashKey = entry.ContainsKey("CurrentHash") ? "CurrentHash" : "currentHash";
                entry[hashKey] = currentHash;
                changed = true;
            }
            if (changed) SaveJsonAtomic(sidecar, rootNode, EmbeddedData.JsonOptions());
        }
    }

    private static void SaveJsonAtomic<T>(string path, T value, JsonSerializerOptions options)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        string temporary = path + ".tmp." + Guid.NewGuid().ToString("N");
        try
        {
            File.WriteAllText(temporary, JsonSerializer.Serialize(value, options));
            File.Move(temporary, path, overwrite: true);
        }
        finally
        {
            try { if (File.Exists(temporary)) File.Delete(temporary); } catch { }
        }
    }

    private static bool DecalBelongsToBody(RedirectMapping decal, BodySwapRecord body)
    {
        if (decal.TargetLabel.StartsWith(body.TargetLabel + ":", StringComparison.OrdinalIgnoreCase))
            return true;
        string bodyStem = Path.GetFileNameWithoutExtension(body.TargetFile);
        if (bodyStem.EndsWith("_SF", StringComparison.OrdinalIgnoreCase)) bodyStem = bodyStem[..^3];
        if (bodyStem.StartsWith("body_", StringComparison.OrdinalIgnoreCase)) bodyStem = bodyStem[5..];
        string decalStem = Path.GetFileNameWithoutExtension(decal.TargetFile);
        if (decalStem.EndsWith("_SF", StringComparison.OrdinalIgnoreCase)) decalStem = decalStem[..^3];
        return decalStem.StartsWith("skin_" + bodyStem + "_", StringComparison.OrdinalIgnoreCase) ||
               decalStem.Equals("skin_" + bodyStem, StringComparison.OrdinalIgnoreCase);
    }

    private static string SafeCookedFile(string cookedDirectory, string package)
    {
        string root = Path.GetFullPath(cookedDirectory).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
        string path = Path.GetFullPath(Path.Combine(root, Path.GetFileName(package)));
        if (!path.StartsWith(root, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("The body package path escaped CookedPCConsole.");
        return path;
    }

    private static string PaintHex(PaintOption paint)
    {
        if (paint.Label.Equals("Black", StringComparison.OrdinalIgnoreCase) ||
            paint.Internal.Equals("Black_00", StringComparison.OrdinalIgnoreCase))
            return "#000000";
        float[] linear = paint.Colors.FirstOrDefault() ?? Array.Empty<float>();
        if (linear.Length < 3) throw new InvalidDataException($"Paint '{paint.Label}' has no usable color.");
        static int Srgb(float value)
        {
            double channel = Math.Clamp(value, 0F, 1F);
            double encoded = channel <= 0.0031308 ? channel * 12.92 : 1.055 * Math.Pow(channel, 1.0 / 2.4) - 0.055;
            return Math.Clamp((int)Math.Round(encoded * 255.0), 0, 255);
        }
        return $"#{Srgb(linear[0]):X2}{Srgb(linear[1]):X2}{Srgb(linear[2]):X2}";
    }

    private static string HashFile(string path)
    {
        using FileStream stream = File.OpenRead(path);
        return Convert.ToHexString(SHA256.HashData(stream));
    }

    private static void EnsureGameClosed()
    {
        if (Process.GetProcessesByName("RocketLeague").Length > 0)
            throw new InvalidOperationException("Close Rocket League before applying or restoring body swaps.");
    }
}
