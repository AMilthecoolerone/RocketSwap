using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

// Keep the shipped engine's hash checks, atomic commit and recovery behavior
// in source so paint-routing fixes cannot be lost in an opaque bundled DLL.
using RocketRedirect;

namespace RocketSwapRedirect;

public sealed class RedirectEngine
{
    private sealed record FileBuild(string LivePath, string StagePath, string ExpectedHash);

    private sealed record AuxiliaryRequest(string Kind, string RelativePath, RedirectMapping Mapping);

    private readonly IReadOnlyList<byte[]> _keys;

    private readonly string _dataRoot;

    private readonly string _statePath;

    private readonly string _transactionPath;

    private readonly string _backupRoot;

    private readonly string _sidecarRoot;

    private readonly CompatiblePaintClient _helper;

    private readonly bool _enforceGameClosed;

    private readonly int _failAfterReplaceForTests;

    private readonly object _gate = new object();

    public RedirectEngine(IReadOnlyList<byte[]> keys, string? dataRoot = null, bool enforceGameClosed = true, int failAfterReplaceForTests = -1)
    {
        _keys = keys;
        _dataRoot = dataRoot ?? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "Rocket Redirect Safe");
        _statePath = Path.Combine(_dataRoot, "state.json");
        _transactionPath = Path.Combine(_dataRoot, "transaction.json");
        _backupRoot = Path.Combine(_dataRoot, "Backups");
        _sidecarRoot = Path.Combine(_backupRoot, "Sidecars");
        _helper = new CompatiblePaintClient(Path.Combine(_dataRoot, "HelperTemp"), _keys);
        _enforceGameClosed = enforceGameClosed;
        _failAfterReplaceForTests = failAfterReplaceForTests;
        Directory.CreateDirectory(_dataRoot);
        Directory.CreateDirectory(_backupRoot);
        Directory.CreateDirectory(_sidecarRoot);
        if (_enforceGameClosed && File.Exists(_transactionPath))
        {
            EnsureGameClosed();
        }
        RecoverInterruptedTransaction();
        if (!File.Exists(_transactionPath))
        {
            CleanupStages();
        }
    }

    public RedirectState LoadState()
    {
        lock (_gate)
        {
            return LoadJson<RedirectState>(_statePath) ?? new RedirectState();
        }
    }

    public IReadOnlySet<string> GetSupportedPackageNames(string cookedDirectory)
    {
        lock (_gate)
        {
            string text = ValidateCookedDirectory(cookedDirectory);
            RedirectState redirectState = LoadState();
            return TagameRedirectPatcher.ReadPackageNames(File.ReadAllBytes((redirectState.Active.Count > 0 && Path.GetFullPath(redirectState.CookedDirectory).TrimEnd(Path.DirectorySeparatorChar).Equals(Path.GetFullPath(cookedDirectory).TrimEnd(Path.DirectorySeparatorChar), StringComparison.OrdinalIgnoreCase) && File.Exists(redirectState.BaseBackupPath)) ? redirectState.BaseBackupPath : text), _keys);
        }
    }

    public CatalogValidationResult GetValidatedCatalog(string cookedDirectory, IReadOnlyList<CatalogItem> catalog)
    {
        lock (_gate)
        {
            string text = ValidateCookedDirectory(cookedDirectory);
            RedirectState redirectState = LoadState();
            bool flag = !string.IsNullOrWhiteSpace(redirectState.CookedDirectory) && Path.GetFullPath(redirectState.CookedDirectory).TrimEnd(Path.DirectorySeparatorChar).Equals(Path.GetFullPath(cookedDirectory).TrimEnd(Path.DirectorySeparatorChar), StringComparison.OrdinalIgnoreCase);
            return TagameProductPatcher.ValidateCatalog(File.ReadAllBytes((((redirectState.Active.Count > 0) & flag) && File.Exists(redirectState.BaseBackupPath)) ? redirectState.BaseBackupPath : text), catalog, cookedDirectory, _keys);
        }
    }

    public IReadOnlyList<PaintOption> GetPaints(string cookedDirectory)
    {
        lock (_gate)
        {
            string text = ValidateCookedDirectory(cookedDirectory);
            RedirectState redirectState = LoadState();
            string tagamePath = ((redirectState.Active.Count > 0 && File.Exists(redirectState.BaseBackupPath)) ? redirectState.BaseBackupPath : text);
            return _helper.LoadPaints(tagamePath);
        }
    }

    public bool NeedsGameUpdateRecovery(string cookedDirectory)
    {
        lock (_gate)
        {
            RedirectState redirectState = LoadState();
            if (redirectState.Active.Count == 0 || string.IsNullOrWhiteSpace(redirectState.CookedDirectory))
            {
                return false;
            }
            string value = Path.GetFullPath(cookedDirectory).TrimEnd(Path.DirectorySeparatorChar);
            if (!Path.GetFullPath(redirectState.CookedDirectory).TrimEnd(Path.DirectorySeparatorChar).Equals(value, StringComparison.OrdinalIgnoreCase))
            {
                return false;
            }
            return !HashFile(ValidateCookedDirectory(cookedDirectory)).Equals(redirectState.CurrentHash, StringComparison.OrdinalIgnoreCase);
        }
    }

    public OperationResult AdoptVerifiedGameUpdate(string cookedDirectory, IReadOnlyList<CatalogItem> catalog)
    {
        lock (_gate)
        {
            if (_enforceGameClosed)
            {
                EnsureGameClosed();
            }
            string text = ValidateCookedDirectory(cookedDirectory);
            RedirectState redirectState = LoadState();
            if (redirectState.Active.Count == 0)
            {
                throw new InvalidOperationException("There are no stale redirects to clear.");
            }
            string text2 = Path.GetFullPath(cookedDirectory).TrimEnd(Path.DirectorySeparatorChar);
            if (!Path.GetFullPath(redirectState.CookedDirectory).TrimEnd(Path.DirectorySeparatorChar).Equals(text2, StringComparison.OrdinalIgnoreCase))
            {
                throw new InvalidOperationException("The saved redirects belong to another Rocket League installation.");
            }
            string text3 = HashFile(text);
            if (text3.Equals(redirectState.CurrentHash, StringComparison.OrdinalIgnoreCase))
            {
                throw new InvalidOperationException("Rocket League's files still match the active redirect state.");
            }
            if (TagameProductPatcher.ValidateCatalog(File.ReadAllBytes(text), catalog, cookedDirectory, _keys).Supported.Count < Math.Max(1, catalog.Count * 4 / 5))
            {
                throw new InvalidDataException("The changed TAGame.upk did not pass catalog validation, so it was not adopted.");
            }
            string text4 = Path.Combine(_backupRoot, Sanitize(Path.GetFileName(Path.GetDirectoryName(text2)) ?? "Install"));
            Directory.CreateDirectory(text4);
            string text5 = Path.Combine(text4, "TAGame.original." + text3.Substring(0, 16) + ".upk");
            if (!File.Exists(text5))
            {
                File.Copy(text, text5, overwrite: false);
            }
            if (!HashFile(text5).Equals(text3, StringComparison.OrdinalIgnoreCase))
            {
                throw new IOException("The updated immutable backup failed its SHA-256 check.");
            }
            RedirectState redirectState2 = new RedirectState
            {
                Version = 7,
                CookedDirectory = text2,
                BaseHash = text3,
                BaseBackupPath = text5,
                CurrentHash = text3,
                Active = new List<RedirectMapping>(),
                AuxiliaryFiles = new List<AuxiliaryFileState>()
            };
            SaveJsonAtomic(_statePath, redirectState2);
            SyncSidecars(redirectState2, null);
            return new OperationResult
            {
                Message = "Adopted the verified Rocket League update. Old redirects were cleared; no game file was overwritten.",
                State = redirectState2
            };
        }
    }

    public OperationResult Apply(string cookedDirectory, CatalogItem target, CatalogItem donor, bool useDonorThumbnail = false, PaintOption? paint = null)
    {
        lock (_gate)
        {
            if (useDonorThumbnail)
            {
                throw new InvalidOperationException("Donor thumbnail redirects are disabled. Runtime testing proved that renaming a thumbnail package can create invalid Unreal name references and crash Rocket League.");
            }
            if (_enforceGameClosed)
            {
                EnsureGameClosed();
            }
            string livePath = ValidateCookedDirectory(cookedDirectory);
            ValidatePackageFile(cookedDirectory, target.AssetPackage, "target");
            ValidatePackageFile(cookedDirectory, donor.AssetPackage, "donor");
            if (!target.Slot.Equals(donor.Slot, StringComparison.OrdinalIgnoreCase))
            {
                throw new InvalidOperationException($"Item type mismatch: {target.Slot} vs {donor.Slot}.");
            }
            EnsureSupportedSlot(target.Slot);
            if (target.AssetPath.Equals(donor.AssetPath, StringComparison.OrdinalIgnoreCase))
            {
                throw new InvalidOperationException("Those choices use the same ProductAsset.");
            }
            RedirectState redirectState = PrepareState(cookedDirectory, livePath);
            RedirectMapping mapping = CreateMapping(target, donor);
            mapping.UseDonorThumbnail = false;
            mapping.PaintInternal = paint?.Internal ?? "";
            mapping.PaintLabel = paint?.Label ?? "";
            redirectState.Active.RemoveAll((RedirectMapping x) => x.TargetCode.Equals(mapping.TargetCode, StringComparison.OrdinalIgnoreCase));
            redirectState.Active.Add(mapping);
            return RebuildAndCommit(redirectState, livePath, "Redirected " + target.Product + " to " + donor.Product + ((paint == null) ? "" : (" in " + paint.Label)) + ".");
        }
    }

    public OperationResult RepairUnsafeThumbnailAliases()
    {
        lock (_gate)
        {
            if (_enforceGameClosed)
            {
                EnsureGameClosed();
            }
            RedirectState redirectState = LoadState();
            if (redirectState.Active.Count == 0)
            {
                throw new InvalidOperationException("There are no active redirects to repair.");
            }
            if (!redirectState.Active.Any((RedirectMapping x) => x.UseDonorThumbnail) && !(redirectState.AuxiliaryFiles ?? new List<AuxiliaryFileState>()).Any((AuxiliaryFileState x) => x.Kind.Equals("thumbnail", StringComparison.OrdinalIgnoreCase)))
            {
                return new OperationResult
                {
                    Message = "No unsafe thumbnail aliases were present.",
                    State = redirectState
                };
            }
            string livePath = ValidateCookedDirectory(redirectState.CookedDirectory);
            EnsureLiveHash(redirectState, livePath);
            foreach (RedirectMapping item in redirectState.Active)
            {
                item.UseDonorThumbnail = false;
            }
            return RebuildAndCommit(redirectState, livePath, "Restored every modified thumbnail package byte-for-byte; gameplay redirects and verified paints were preserved.");
        }
    }

    public OperationResult RestoreOne(string targetCode)
    {
        lock (_gate)
        {
            if (_enforceGameClosed)
            {
                EnsureGameClosed();
            }
            RedirectState redirectState = LoadState();
            if (redirectState.Active.Count == 0)
            {
                throw new InvalidOperationException("There are no active redirects.");
            }
            RedirectMapping redirectMapping = redirectState.Active.FirstOrDefault((RedirectMapping x) => x.TargetCode.Equals(targetCode, StringComparison.OrdinalIgnoreCase)) ?? throw new InvalidOperationException("That redirect is no longer active.");
            string livePath = ValidateCookedDirectory(redirectState.CookedDirectory);
            EnsureLiveHash(redirectState, livePath);
            redirectState.Active.Remove(redirectMapping);
            return RebuildAndCommit(redirectState, livePath, "Restored " + redirectMapping.TargetLabel + ".");
        }
    }

    internal const string TitleRuntimeCode = "__RS_TITLE_NAME_SESSION_V1__";
    internal static bool IsTitleRuntime(RedirectMapping mapping) =>
        mapping.TargetCode == TitleRuntimeCode && mapping.DonorCode == TitleRuntimeCode;

    public OperationResult PrepareLocalTitles(string cookedDirectory) {
        lock (_gate) {
            if (_enforceGameClosed) EnsureGameClosed();
            string livePath = ValidateCookedDirectory(cookedDirectory);
            RedirectState state = PrepareState(cookedDirectory, livePath);
            if (!state.Active.Any(IsTitleRuntime)) state.Active.Add(new RedirectMapping {
                TargetCode = TitleRuntimeCode, TargetLabel = "Local title session",
                TargetSlot = "PlayerTitle", DonorLabel = "Local equipped title",
                DonorCode = TitleRuntimeCode, AppliedAt = DateTimeOffset.UtcNow
            });
            return RebuildAndCommit(state, livePath, "Prepared local scoreboard titles from the equipped profile.");
        }
    }

    public OperationResult RestoreAll()
    {
        lock (_gate)
        {
            if (_enforceGameClosed)
            {
                EnsureGameClosed();
            }
            RedirectState redirectState = LoadState();
            if (redirectState.Active.Count == 0)
            {
                throw new InvalidOperationException("There are no active redirects.");
            }
            string livePath = ValidateCookedDirectory(redirectState.CookedDirectory);
            EnsureLiveHash(redirectState, livePath);
            redirectState.Active.Clear();
            return RebuildAndCommit(redirectState, livePath, "Restored the original TAGame.upk and cleared all redirects.");
        }
    }

    public OperationResult PreserveUnexpectedChangesAndRestoreAll()
    {
        lock (_gate)
        {
            if (_enforceGameClosed)
            {
                EnsureGameClosed();
            }
            RedirectState redirectState = LoadState();
            if (redirectState.Active.Count == 0)
            {
                throw new InvalidOperationException("There are no active redirects.");
            }
            string text = ValidateCookedDirectory(redirectState.CookedDirectory);
            if (!File.Exists(redirectState.BaseBackupPath) || !HashFile(redirectState.BaseBackupPath).Equals(redirectState.BaseHash, StringComparison.OrdinalIgnoreCase))
            {
                throw new InvalidDataException("The immutable TAGame.upk backup failed verification. The unexpected game file was not changed.");
            }
            foreach (AuxiliaryFileState item in redirectState.AuxiliaryFiles ?? new List<AuxiliaryFileState>())
            {
                string text2 = SafeCookedFile(redirectState.CookedDirectory, item.RelativePath);
                if (!File.Exists(text2))
                {
                    throw new FileNotFoundException("The active auxiliary package is missing: " + item.RelativePath + ". Use Epic/Steam Verify before recovery.", text2);
                }
                if (!File.Exists(item.BaseBackupPath) || !HashFile(item.BaseBackupPath).Equals(item.BaseHash, StringComparison.OrdinalIgnoreCase))
                {
                    throw new InvalidDataException("The immutable backup for " + item.RelativePath + " failed verification.");
                }
            }
            string text3 = PreserveUnexpectedFiles(redirectState, text);
            redirectState.CurrentHash = HashFile(text);
            foreach (AuxiliaryFileState item2 in redirectState.AuxiliaryFiles ?? new List<AuxiliaryFileState>())
            {
                item2.CurrentHash = HashFile(SafeCookedFile(redirectState.CookedDirectory, item2.RelativePath));
            }
            redirectState.Active.Clear();
            return RebuildAndCommit(redirectState, text, "Preserved the unexpected game-file changes in " + text3 + " and restored the immutable pre-swap files.");
        }
    }

    public OperationResult RebuildActive()
    {
        lock (_gate)
        {
            if (_enforceGameClosed)
            {
                EnsureGameClosed();
            }
            RedirectState redirectState = LoadState();
            if (redirectState.Active.Count == 0)
            {
                throw new InvalidOperationException("There are no active redirects to rebuild.");
            }
            string livePath = ValidateCookedDirectory(redirectState.CookedDirectory);
            EnsureLiveHash(redirectState, livePath);
            if (redirectState.Version < 2)
            {
                foreach (RedirectMapping item in redirectState.Active)
                {
                    item.DonorAssetPath = "";
                }
            }
            redirectState.Version = 7;
            return RebuildAndCommit(redirectState, livePath, "Rebuilt every active redirect and its verified auxiliary files.");
        }
    }

    public string ValidateSelection(string cookedDirectory, CatalogItem target, CatalogItem donor)
    {
        lock (_gate)
        {
            string text = ValidateCookedDirectory(cookedDirectory);
            ValidatePackageFile(cookedDirectory, target.AssetPackage, "target");
            ValidatePackageFile(cookedDirectory, donor.AssetPackage, "donor");
            if (!target.Slot.Equals(donor.Slot, StringComparison.OrdinalIgnoreCase))
            {
                throw new InvalidOperationException($"Item type mismatch: {target.Slot} vs {donor.Slot}.");
            }
            EnsureSupportedSlot(target.Slot);
            RedirectState redirectState = PrepareState(cookedDirectory, text, createBackup: false);
            TagameProductPatcher.Build(File.ReadAllBytes((redirectState.Active.Count > 0) ? redirectState.BaseBackupPath : text), new[] { CreateMapping(target, donor) }, _keys);
            return $"Safe ProductAsset redirect is available: {target.ProductCode} → {donor.AssetPath}.";
        }
    }

    public static string DefaultCookedDirectory()
    {
        return new string[3] { "C:\\Program Files\\Epic Games\\rocketleague\\TAGame\\CookedPCConsole", "C:\\Program Files (x86)\\Steam\\steamapps\\common\\rocketleague\\TAGame\\CookedPCConsole", "C:\\Program Files\\Steam\\steamapps\\common\\rocketleague\\TAGame\\CookedPCConsole" }.FirstOrDefault((string x) => File.Exists(Path.Combine(x, "TAGame.upk"))) ?? "";
    }

    private static void EnsureSupportedSlot(string slot)
    {
        if (slot.Equals("Body", StringComparison.OrdinalIgnoreCase))
        {
            throw new InvalidOperationException("This body swap uses the retired ProductAsset redirect format. Clear it and generate it again so Rocket Swap can build the verified launch-only body package.");
        }
    }

    private static RedirectMapping CreateMapping(CatalogItem target, CatalogItem donor)
    {
        return new RedirectMapping
        {
            TargetId = target.Id,
            TargetLabel = target.Product,
            TargetSlot = target.Slot,
            TargetFile = target.AssetPackage,
            TargetCode = target.ProductCode,
            DonorLabel = donor.Product,
            DonorId = donor.Id,
            DonorFile = donor.AssetPackage,
            DonorCode = donor.PackageCode,
            DonorProductCode = donor.ProductCode,
            DonorAssetPath = donor.AssetPath,
            AppliedAt = DateTimeOffset.UtcNow
        };
    }

    private static bool UsesIsolatedPaintedVisual(RedirectMapping mapping)
    {
        // Normal painted decals keep the actual donor identity and use the
        // same ProductAsset redirect as unpainted items. Package-only S13
        // rewards have no central donor record, so retain their fallback.
        return !string.IsNullOrWhiteSpace(mapping.PaintInternal) &&
            mapping.DonorId is >= 7634 and <= 7641 &&
            mapping.DonorFile.Equals("skin_metz_SF.upk", StringComparison.OrdinalIgnoreCase) &&
            (mapping.TargetSlot.Equals("Decal", StringComparison.OrdinalIgnoreCase) ||
             mapping.TargetSlot.Equals("Skin", StringComparison.OrdinalIgnoreCase));
    }

    private OperationResult RebuildAndCommit(RedirectState state, string livePath, string message)
    {
        state.Version = 8;
        EnsureLiveHash(state, livePath);
        EnsureAuxiliaryHashes(state);
        if (!File.Exists(state.BaseBackupPath))
        {
            throw new FileNotFoundException("The immutable TAGame.upk backup is missing. No game file was changed.", state.BaseBackupPath);
        }
        byte[] array = File.ReadAllBytes(state.BaseBackupPath);
        if (!HashBytes(array).Equals(state.BaseHash, StringComparison.OrdinalIgnoreCase))
        {
            throw new InvalidDataException("The immutable TAGame.upk backup failed its SHA-256 check. No game file was changed.");
        }
        PatchResult patchResult = null;
        byte[] bytes = array;
        List<RedirectMapping> list = state.Active.Where(x => !IsTitleRuntime(x) && !UsesIsolatedPaintedVisual(x)).ToList();
        if (list.Count > 0)
        {
            patchResult = TagameProductPatcher.Build(array, list, _keys);
            bytes = patchResult.Bytes;
        }
        if (state.Active.Any(IsTitleRuntime)) bytes = EncryptedPackageLayout.RestoreTitleNameUpdate(bytes, _keys);
        List<FileBuild> list2 = new List<FileBuild>();
        string text = StagePath("TAGame.upk");
        File.WriteAllBytes(text, bytes);
        list2.Add(new FileBuild(livePath, text, HashBytes(bytes)));
        (List<FileBuild>, List<AuxiliaryFileState>) tuple;
        try
        {
            tuple = BuildAuxiliaryFiles(state);
        }
        catch
        {
            TryDelete(text);
            CleanupStages();
            throw;
        }
        list2.AddRange(tuple.Item1);
        state.AuxiliaryFiles = tuple.Item2;
        state.CurrentHash = list2[0].ExpectedHash;
        List<RedirectFileTransaction> list3 = new List<RedirectFileTransaction>();
        try
        {
            foreach (FileBuild item in list2)
            {
                if (!HashFile(item.StagePath).Equals(item.ExpectedHash, StringComparison.OrdinalIgnoreCase))
                {
                    throw new IOException("The staged file failed verification: " + Path.GetFileName(item.LivePath) + ".");
                }
            }
            list3 = list2.Select((FileBuild build) => new RedirectFileTransaction
            {
                LivePath = build.LivePath,
                OldHash = HashFile(build.LivePath),
                ExpectedHash = build.ExpectedHash,
                StagedPath = SameVolumeStagePath(build.LivePath),
                RollbackPath = Path.Combine(Path.GetDirectoryName(build.LivePath), Path.GetFileName(build.LivePath) + $".rrrollback.{Guid.NewGuid():N}")
            }).ToList();
            RedirectTransaction value = new RedirectTransaction
            {
                OldHash = list3[0].OldHash,
                ExpectedHash = list3[0].ExpectedHash,
                StagedPath = list3[0].StagedPath,
                RollbackPath = list3[0].RollbackPath,
                OldState = LoadState(),
                NewState = state,
                Files = list3
            };
            try
            {
                SaveJsonAtomic(_transactionPath, value);
                for (int num = 0; num < list2.Count; num++)
                {
                    FileBuild fileBuild = list2[num];
                    RedirectFileTransaction redirectFileTransaction = list3[num];
                    File.Copy(fileBuild.StagePath, redirectFileTransaction.StagedPath, overwrite: false);
                    if (!HashFile(redirectFileTransaction.StagedPath).Equals(redirectFileTransaction.ExpectedHash, StringComparison.OrdinalIgnoreCase))
                    {
                        throw new IOException("The same-volume staged file failed verification: " + Path.GetFileName(redirectFileTransaction.LivePath) + ".");
                    }
                }
                int num2 = 0;
                foreach (RedirectFileTransaction item2 in list3)
                {
                    File.Replace(item2.StagedPath, item2.LivePath, item2.RollbackPath, ignoreMetadataErrors: true);
                    if (!HashFile(item2.LivePath).Equals(item2.ExpectedHash, StringComparison.OrdinalIgnoreCase))
                    {
                        throw new IOException("Installed file failed verification: " + Path.GetFileName(item2.LivePath) + ".");
                    }
                    num2++;
                    if (_failAfterReplaceForTests == num2)
                    {
                        throw new IOException("Injected multi-file transaction failure.");
                    }
                }
            }
            catch
            {
                if (TryRestoreOldFiles(list3))
                {
                    TryCleanupTransactionArtifacts(list3);
                }
                throw;
            }
        }
        finally
        {
            foreach (FileBuild item3 in list2)
            {
                TryDelete(item3.StagePath);
            }
        }
        SaveJsonAtomic(_statePath, state);
        SyncSidecars(state, patchResult);
        TryCleanupTransactionArtifacts(list3);
        return new OperationResult
        {
            Message = message,
            State = state
        };
    }

    private (List<FileBuild> Builds, List<AuxiliaryFileState> States) BuildAuxiliaryFiles(RedirectState state)
    {
        List<AuxiliaryFileState> source = state.AuxiliaryFiles ?? new List<AuxiliaryFileState>();
        List<AuxiliaryRequest> list = new List<AuxiliaryRequest>();
        foreach (RedirectMapping item in state.Active.Where(x => !IsTitleRuntime(x)))
        {
            string text = item.DonorAssetPath.Split('.', StringSplitOptions.RemoveEmptyEntries).FirstOrDefault() ?? item.DonorCode;
            if (item.UseDonorThumbnail)
            {
                list.Add(new AuxiliaryRequest("thumbnail", text + "_T_SF.upk", item));
            }
            if (!string.IsNullOrWhiteSpace(item.PaintInternal))
            {
                list.Add(UsesIsolatedPaintedVisual(item) ? new AuxiliaryRequest("isolated-paint", item.TargetFile, item) : new AuxiliaryRequest("paint", item.DonorFile, item));
            }
        }
        foreach (IGrouping<string, RedirectMapping> item2 in state.Active.Where(x => !IsTitleRuntime(x) && !UsesIsolatedPaintedVisual(x)).GroupBy<RedirectMapping, string>((RedirectMapping x) => x.DonorFile, StringComparer.OrdinalIgnoreCase))
        {
            if (item2.Count() > 1 && item2.Any((RedirectMapping x) => !string.IsNullOrWhiteSpace(x.PaintInternal)))
            {
                throw new InvalidOperationException("Safe paint blocked: multiple swaps use " + item2.Key + ". A painted donor package cannot be shared.");
            }
        }
        foreach (IGrouping<string, AuxiliaryRequest> item3 in list.Where((AuxiliaryRequest x) => x.Kind == "thumbnail").GroupBy<AuxiliaryRequest, string>((AuxiliaryRequest x) => x.RelativePath, StringComparer.OrdinalIgnoreCase))
        {
            if (item3.Count() > 1)
            {
                throw new InvalidOperationException("Safe thumbnail blocked: multiple swaps use " + item3.Key + ". Each donor thumbnail can have only one equipped-item alias.");
            }
        }
        IGrouping<string, AuxiliaryRequest> grouping = list.GroupBy<AuxiliaryRequest, string>((AuxiliaryRequest x) => x.RelativePath, StringComparer.OrdinalIgnoreCase).FirstOrDefault((IGrouping<string, AuxiliaryRequest> x) => x.Count() > 1);
        if (grouping != null)
        {
            throw new InvalidOperationException("Auxiliary file conflict: " + grouping.Key + ".");
        }
        List<FileBuild> list2 = new List<FileBuild>();
        List<AuxiliaryFileState> list3 = new List<AuxiliaryFileState>();
        HashSet<string> desiredPaths = list.Select((AuxiliaryRequest x) => x.RelativePath).ToHashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (AuxiliaryRequest request in list)
        {
            string text2 = SafeCookedFile(state.CookedDirectory, request.RelativePath);
            if (!File.Exists(text2))
            {
                throw new FileNotFoundException($"The {request.Kind} package is not installed: {request.RelativePath}.", text2);
            }
            AuxiliaryFileState? auxiliaryFileState = source.SingleOrDefault((AuxiliaryFileState x) => x.RelativePath.Equals(request.RelativePath, StringComparison.OrdinalIgnoreCase));
            string text3 = auxiliaryFileState?.BaseBackupPath ?? CreateAuxiliaryBackup(text2);
            string text4 = auxiliaryFileState?.BaseHash ?? HashFile(text3);
            if (!File.Exists(text3) || !HashFile(text3).Equals(text4, StringComparison.OrdinalIgnoreCase))
            {
                throw new InvalidDataException("Auxiliary backup failed verification: " + request.RelativePath + ".");
            }
            string text5 = StagePath(request.RelativePath);
            if (request.Kind == "thumbnail")
            {
                string text6 = request.Mapping.DonorAssetPath.Split('.', StringSplitOptions.RemoveEmptyEntries).First();
                Dictionary<string, string> redirects = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase) { [text6 + "_T"] = request.Mapping.TargetCode + "_T" };
                PatchResult patchResult = TagameRedirectPatcher.Build(File.ReadAllBytes(text3), redirects, _keys, requireReplacementNameToExist: false);
                File.WriteAllBytes(text5, patchResult.Bytes);
            }
            else if (request.Kind == "isolated-paint")
            {
                if (request.Mapping.TargetId <= 0 || request.Mapping.DonorId <= 0)
                {
                    throw new InvalidDataException("The isolated decal mapping is missing exact product IDs: " + request.Mapping.TargetLabel + ".");
                }
                string text7 = SafeCookedFile(state.CookedDirectory, request.Mapping.DonorFile);
                AuxiliaryFileState auxiliaryFileState2 = source.SingleOrDefault((AuxiliaryFileState x) => x.RelativePath.Equals(request.Mapping.DonorFile, StringComparison.OrdinalIgnoreCase));
                string text8 = auxiliaryFileState2?.BaseBackupPath ?? text7;
                if (!File.Exists(text8))
                {
                    throw new FileNotFoundException("The pristine isolated decal donor is missing.", text8);
                }
                if (auxiliaryFileState2 != null && !HashFile(text8).Equals(auxiliaryFileState2.BaseHash, StringComparison.OrdinalIgnoreCase))
                {
                    throw new InvalidDataException("The isolated decal donor backup failed verification.");
                }
                HelperPaintResult helperPaintResult = _helper.BuildIsolatedPaint(state.BaseBackupPath, text3, text8, text5, request.Mapping);
                if (helperPaintResult.ChangedValues <= 0 || !HashFile(text5).Equals(helperPaintResult.OutputHash, StringComparison.OrdinalIgnoreCase))
                {
                    throw new InvalidDataException("Isolated decal verification failed: " + request.RelativePath + ".");
                }
            }
            else
            {
                string cacheKey = PaintCacheKey(text4, request.Mapping.PaintInternal, request.Mapping.TargetSlot);
                if (!TryUsePaintCache(cacheKey, text5, out string _))
                {
                    HelperPaintResult helperPaintResult2 = _helper.BuildPaint(state.BaseBackupPath, text3, text5, request.Mapping.PaintInternal, request.Mapping.TargetSlot);
                    if (helperPaintResult2.ChangedValues <= 0 || !HashFile(text5).Equals(helperPaintResult2.OutputHash, StringComparison.OrdinalIgnoreCase))
                    {
                        throw new InvalidDataException("Paint helper verification failed: " + request.RelativePath + ".");
                    }
                    SavePaintCache(cacheKey, text5, helperPaintResult2.OutputHash);
                }
                EncryptedPackageLayout.Validate(text3, text5, _keys);
            }
            string text9 = HashFile(text5);
            list2.Add(new FileBuild(text2, text5, text9));
            list3.Add(new AuxiliaryFileState
            {
                Kind = request.Kind,
                OwnerTargetCode = request.Mapping.TargetCode,
                RelativePath = request.RelativePath,
                BaseBackupPath = text3,
                BaseHash = text4,
                CurrentHash = text9
            });
        }
        foreach (AuxiliaryFileState item4 in source.Where((AuxiliaryFileState x) => !desiredPaths.Contains(x.RelativePath)))
        {
            string livePath = SafeCookedFile(state.CookedDirectory, item4.RelativePath);
            if (!File.Exists(item4.BaseBackupPath) || !HashFile(item4.BaseBackupPath).Equals(item4.BaseHash, StringComparison.OrdinalIgnoreCase))
            {
                throw new InvalidDataException("Cannot restore " + item4.RelativePath + ": its immutable backup failed verification.");
            }
            string text10 = StagePath(item4.RelativePath);
            File.Copy(item4.BaseBackupPath, text10, overwrite: true);
            list2.Add(new FileBuild(livePath, text10, item4.BaseHash));
        }
        return (Builds: list2, States: list3);
    }

    private string PaintCacheKey(string baseHash, string paintInternal, string slot)
    {
        string s = string.Join("|", "installed-layout-paint-v2", baseHash,
            paintInternal ?? "", slot ?? "");
        return Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(s)));
    }

    private bool TryUsePaintCache(string cacheKey, string stagePath, out string outputHash)
    {
        outputHash = "";
        string text = Path.Combine(Path.Combine(_dataRoot, "PaintCache"), cacheKey + ".upk");
        string path = text + ".sha256";
        if (!File.Exists(text) || !File.Exists(path))
        {
            return false;
        }
        try
        {
            string text2 = File.ReadAllText(path).Trim();
            if (string.IsNullOrWhiteSpace(text2) || !HashFile(text).Equals(text2, StringComparison.OrdinalIgnoreCase))
            {
                return false;
            }
            File.Copy(text, stagePath, overwrite: true);
            if (!HashFile(stagePath).Equals(text2, StringComparison.OrdinalIgnoreCase))
            {
                return false;
            }
            outputHash = text2;
            return true;
        }
        catch
        {
            TryDelete(stagePath);
            return false;
        }
    }

    private void SavePaintCache(string cacheKey, string stagePath, string outputHash)
    {
        string text = Path.Combine(_dataRoot, "PaintCache");
        Directory.CreateDirectory(text);
        string text2 = Path.Combine(text, cacheKey + ".upk");
        string path = text2 + ".sha256";
        string text3 = text2 + ".stage." + Guid.NewGuid().ToString("N");
        try
        {
            File.Copy(stagePath, text3, overwrite: false);
            if (!HashFile(text3).Equals(outputHash, StringComparison.OrdinalIgnoreCase))
            {
                throw new IOException("Paint cache staging verification failed.");
            }
            File.Move(text3, text2, overwrite: true);
            File.WriteAllText(path, outputHash);
        }
        finally
        {
            TryDelete(text3);
        }
    }

    private string CreateAuxiliaryBackup(string livePath)
    {
        string text = HashFile(livePath);
        string text2 = Path.Combine(_backupRoot, "Auxiliary");
        Directory.CreateDirectory(text2);
        string text3 = Path.Combine(text2, Sanitize(Path.GetFileNameWithoutExtension(livePath)) + ".original." + text.Substring(0, 16) + Path.GetExtension(livePath));
        if (!File.Exists(text3))
        {
            File.Copy(livePath, text3, overwrite: false);
        }
        if (!HashFile(text3).Equals(text, StringComparison.OrdinalIgnoreCase))
        {
            throw new IOException("Auxiliary backup failed its SHA-256 check: " + Path.GetFileName(livePath) + ".");
        }
        return text3;
    }

    private string StagePath(string fileName)
    {
        string text = Path.Combine(_dataRoot, "Stages");
        Directory.CreateDirectory(text);
        return Path.Combine(text, Sanitize(Path.GetFileName(fileName)) + $".rrstage.{Guid.NewGuid():N}");
    }

    private static string SameVolumeStagePath(string livePath)
    {
        string fullPath = Path.GetFullPath(livePath);
        return Path.Combine(Path.GetDirectoryName(fullPath) ?? throw new InvalidDataException("The live package path has no parent directory."), "." + Sanitize(Path.GetFileName(fullPath)) + $".rrstage.{Guid.NewGuid():N}");
    }

    private void CleanupStages()
    {
        string path = Path.Combine(_dataRoot, "Stages");
        if (!Directory.Exists(path))
        {
            return;
        }
        foreach (string item in Directory.EnumerateFiles(path, "*.rrstage.*"))
        {
            TryDelete(item);
        }
    }

    private RedirectState PrepareState(string cookedDirectory, string livePath, bool createBackup = true)
    {
        string text = Path.GetFullPath(cookedDirectory).TrimEnd(Path.DirectorySeparatorChar);
        string text2 = HashFile(livePath);
        RedirectState redirectState = LoadState();
        if (redirectState.Active.Count > 0)
        {
            if (!Path.GetFullPath(redirectState.CookedDirectory).TrimEnd(Path.DirectorySeparatorChar).Equals(text, StringComparison.OrdinalIgnoreCase))
            {
                throw new InvalidOperationException("Active redirects belong to a different Rocket League installation. Restore them first.");
            }
            EnsureLiveHash(redirectState, livePath);
            EnsureAuxiliaryHashes(redirectState);
            return redirectState;
        }
        if (!createBackup)
        {
            if (!string.IsNullOrWhiteSpace(redirectState.BaseHash) && redirectState.CookedDirectory.Equals(text, StringComparison.OrdinalIgnoreCase) && redirectState.BaseHash.Equals(text2, StringComparison.OrdinalIgnoreCase))
            {
                return redirectState;
            }
            return new RedirectState
            {
                CookedDirectory = text,
                BaseHash = text2,
                BaseBackupPath = livePath,
                CurrentHash = text2
            };
        }
        if (string.IsNullOrWhiteSpace(redirectState.BaseHash) || !redirectState.CookedDirectory.Equals(text, StringComparison.OrdinalIgnoreCase) || !redirectState.BaseHash.Equals(text2, StringComparison.OrdinalIgnoreCase) || !File.Exists(redirectState.BaseBackupPath))
        {
            string text3 = Path.Combine(_backupRoot, Sanitize(Path.GetFileName(Path.GetDirectoryName(text)) ?? "Install"));
            Directory.CreateDirectory(text3);
            string text4 = Path.Combine(text3, "TAGame.original." + text2.Substring(0, 16) + ".upk");
            if (!File.Exists(text4))
            {
                File.Copy(livePath, text4, overwrite: false);
            }
            if (!HashFile(text4).Equals(text2, StringComparison.OrdinalIgnoreCase))
            {
                throw new IOException("The new immutable backup failed its SHA-256 check.");
            }
            redirectState = new RedirectState
            {
                CookedDirectory = text,
                BaseHash = text2,
                BaseBackupPath = text4,
                CurrentHash = text2,
                Active = new List<RedirectMapping>()
            };
            SaveJsonAtomic(_statePath, redirectState);
        }
        else
        {
            redirectState.CurrentHash = text2;
        }
        return redirectState;
    }

    private void RecoverInterruptedTransaction()
    {
        RedirectTransaction redirectTransaction = LoadJson<RedirectTransaction>(_transactionPath);
        if (redirectTransaction == null)
        {
            return;
        }
        if (redirectTransaction.Files.Count > 0)
        {
            if (redirectTransaction.Files.All((RedirectFileTransaction x) => FileMatchesHash(x.LivePath, x.ExpectedHash)))
            {
                SaveJsonAtomic(_statePath, redirectTransaction.NewState);
                SyncSidecars(redirectTransaction.NewState, null);
                TryCleanupTransactionArtifacts(redirectTransaction.Files);
                return;
            }
            RedirectState redirectState = redirectTransaction.OldState;
            if (redirectState == null)
            {
                RedirectState redirectState2 = LoadState();
                RedirectFileTransaction redirectFileTransaction = redirectTransaction.Files.FirstOrDefault((RedirectFileTransaction x) => Path.GetFileName(x.LivePath).Equals("TAGame.upk", StringComparison.OrdinalIgnoreCase));
                bool flag = JsonSerializer.Serialize(redirectState2, EmbeddedData.JsonOptions()).Equals(JsonSerializer.Serialize(redirectTransaction.NewState, EmbeddedData.JsonOptions()), StringComparison.Ordinal);
                if ((redirectFileTransaction == null || string.IsNullOrWhiteSpace(redirectState2.CurrentHash) || !redirectState2.CurrentHash.Equals(redirectFileTransaction.OldHash, StringComparison.OrdinalIgnoreCase)) | flag)
                {
                    throw new IOException("An older interrupted item-swap transaction is missing its previous state metadata. Recovery files were retained because the prior state could not be verified safely.");
                }
                redirectState = redirectState2;
            }
            if (TryRestoreOldFiles(redirectTransaction.Files))
            {
                SaveJsonAtomic(_statePath, redirectState);
                SyncSidecars(redirectState, null);
                TryCleanupTransactionArtifacts(redirectTransaction.Files);
                return;
            }
            throw new IOException("An interrupted item-swap transaction could not be proven committed or safely rolled back. Recovery files were retained; close Rocket League and retry before changing game files.");
        }
        string path = Path.Combine(redirectTransaction.NewState.CookedDirectory, "TAGame.upk");
        if (!File.Exists(path))
        {
            throw new IOException("An interrupted legacy item-swap transaction references a missing TAGame.upk. Recovery data was retained.");
        }
        string text = HashFile(path);
        if (text.Equals(redirectTransaction.ExpectedHash, StringComparison.OrdinalIgnoreCase))
        {
            SaveJsonAtomic(_statePath, redirectTransaction.NewState);
            SyncSidecars(redirectTransaction.NewState, null);
            TryDelete(redirectTransaction.RollbackPath);
            TryDelete(redirectTransaction.StagedPath);
            TryDelete(_transactionPath);
            return;
        }
        if (text.Equals(redirectTransaction.OldHash, StringComparison.OrdinalIgnoreCase))
        {
            TryDelete(redirectTransaction.StagedPath);
            TryDelete(redirectTransaction.RollbackPath);
            TryDelete(_transactionPath);
            return;
        }
        throw new IOException("An interrupted legacy item-swap transaction no longer matches either its old or expected hash. Recovery data was retained; verify the game files before retrying.");
    }

    private static bool TryRestoreOldFiles(IReadOnlyList<RedirectFileTransaction> operations)
    {
        List<RedirectFileTransaction> list = new List<RedirectFileTransaction>();
        foreach (RedirectFileTransaction operation in operations)
        {
            if (!FileMatchesHash(operation.LivePath, operation.OldHash))
            {
                if (!FileMatchesHash(operation.LivePath, operation.ExpectedHash))
                {
                    return false;
                }
                if (!FileMatchesHash(operation.RollbackPath, operation.OldHash))
                {
                    return false;
                }
                list.Add(operation);
            }
        }
        foreach (RedirectFileTransaction item in list.AsEnumerable().Reverse())
        {
            if (!TryRestoreExpectedFileWithExclusiveOwnership(item))
            {
                return false;
            }
        }
        return operations.All((RedirectFileTransaction operation) => FileMatchesHash(operation.LivePath, operation.OldHash));
    }

    private static bool TryRestoreExpectedFileWithExclusiveOwnership(RedirectFileTransaction operation)
    {
        try
        {
            using FileStream fileStream = new FileStream(operation.LivePath, FileMode.Open, FileAccess.ReadWrite, FileShare.None);
            using FileStream fileStream2 = new FileStream(operation.RollbackPath, FileMode.Open, FileAccess.Read, FileShare.Read);
            if (!StreamMatchesHash(fileStream, operation.ExpectedHash) || !StreamMatchesHash(fileStream2, operation.OldHash))
            {
                return false;
            }
            fileStream.Position = 0L;
            fileStream.SetLength(0L);
            fileStream2.Position = 0L;
            fileStream2.CopyTo(fileStream);
            fileStream.Flush(flushToDisk: true);
            return StreamMatchesHash(fileStream, operation.OldHash);
        }
        catch
        {
            return false;
        }
    }

    private static bool StreamMatchesHash(Stream stream, string expectedHash)
    {
        if (string.IsNullOrWhiteSpace(expectedHash) || !stream.CanSeek)
        {
            return false;
        }
        stream.Position = 0L;
        return Convert.ToHexString(SHA256.HashData(stream)).Equals(expectedHash, StringComparison.OrdinalIgnoreCase);
    }

    private void TryCleanupTransactionArtifacts(IReadOnlyList<RedirectFileTransaction> operations)
    {
        bool flag = true;
        foreach (RedirectFileTransaction operation in operations)
        {
            TryDelete(operation.StagedPath);
            TryDelete(operation.RollbackPath);
            flag &= !File.Exists(operation.StagedPath) && !File.Exists(operation.RollbackPath);
        }
        if (flag)
        {
            TryDelete(_transactionPath);
        }
    }

    private static bool FileMatchesHash(string path, string expectedHash)
    {
        try
        {
            return !string.IsNullOrWhiteSpace(path) && !string.IsNullOrWhiteSpace(expectedHash) && File.Exists(path) && HashFile(path).Equals(expectedHash, StringComparison.OrdinalIgnoreCase);
        }
        catch
        {
            return false;
        }
    }

    private void SyncSidecars(RedirectState state, PatchResult? patch)
    {
        Directory.CreateDirectory(_sidecarRoot);
        HashSet<string> hashSet = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (RedirectMapping mapping in state.Active)
        {
            string text = Path.Combine(_sidecarRoot, $"redirect_{Sanitize(mapping.TargetFile)}__{Sanitize(mapping.TargetCode)}.sbbk");
            hashSet.Add(text);
            var value = new
            {
                format = "RocketRedirectSidecar/1",
                baseHash = state.BaseHash,
                installedHash = state.CurrentHash,
                immutableBackup = state.BaseBackupPath,
                redirect = mapping,
                verification = ((patch == null) ? null : new
                {
                    HeaderDelta = patch.HeaderDelta,
                    CipherGrowth = patch.CipherGrowth,
                    ChangedNameCount = patch.ChangedNameCount,
                    tagameRoundTripValidated = true
                }),
                auxiliaryFiles = state.AuxiliaryFiles.Where((AuxiliaryFileState x) => x.OwnerTargetCode.Equals(mapping.TargetCode, StringComparison.OrdinalIgnoreCase)).ToList()
            };
            SaveJsonAtomic(text, value);
        }
        foreach (string item in Directory.EnumerateFiles(_sidecarRoot, "redirect_*.sbbk"))
        {
            if (!hashSet.Contains(item))
            {
                TryDelete(item);
            }
        }
    }

    private static void EnsureLiveHash(RedirectState state, string livePath)
    {
        string observed = HashFile(livePath);
        if (!observed.Equals(state.CurrentHash, StringComparison.OrdinalIgnoreCase))
        {
            // A verified game update is adopted before this check (reports 25/26);
            // what remains was changed by something else. Hashes go to reports.
            throw new InvalidOperationException("Safe redirect blocked: TAGame.upk changed outside this app. Use Epic/Steam Verify, then reopen the app; no file was changed. [RS-R05] " +
                "stage=redirect_live_check package=TAGame.upk observed_sha256=" + observed.ToLowerInvariant() +
                " recorded_sha256=" + (state.CurrentHash ?? "").ToLowerInvariant());
        }
    }

    private static void EnsureAuxiliaryHashes(RedirectState state)
    {
        foreach (AuxiliaryFileState item in state.AuxiliaryFiles ?? new List<AuxiliaryFileState>())
        {
            string path = SafeCookedFile(state.CookedDirectory, item.RelativePath);
            if (!File.Exists(path) || !HashFile(path).Equals(item.CurrentHash, StringComparison.OrdinalIgnoreCase))
            {
                throw new InvalidOperationException("Safe redirect blocked: " + item.RelativePath + " changed outside this app. Restore or verify the game first; no file was changed.");
            }
            if (!File.Exists(item.BaseBackupPath) || !HashFile(item.BaseBackupPath).Equals(item.BaseHash, StringComparison.OrdinalIgnoreCase))
            {
                throw new InvalidDataException("The immutable backup for " + item.RelativePath + " failed verification.");
            }
        }
    }

    private string PreserveUnexpectedFiles(RedirectState state, string livePath)
    {
        string text = HashFile(livePath);
        string text2 = Path.Combine(_backupRoot, "UnexpectedChanges", DateTime.UtcNow.ToString("yyyyMMdd'T'HHmmssfff'Z'") + "-" + text.Substring(0, 16));
        Directory.CreateDirectory(text2);
        PreserveFile(livePath, Path.Combine(text2, "TAGame.upk"), text);
        foreach (AuxiliaryFileState item in state.AuxiliaryFiles ?? new List<AuxiliaryFileState>())
        {
            string text3 = SafeCookedFile(state.CookedDirectory, item.RelativePath);
            string text4 = HashFile(text3);
            if (!text4.Equals(item.CurrentHash, StringComparison.OrdinalIgnoreCase))
            {
                PreserveFile(text3, Path.Combine(text2, item.RelativePath), text4);
            }
        }
        var value = new
        {
            preservedAtUtc = DateTimeOffset.UtcNow,
            cookedDirectory = state.CookedDirectory,
            expectedTagameHash = state.CurrentHash,
            preservedTagameHash = text,
            activeTargets = state.Active.Select((RedirectMapping x) => x.TargetCode).ToArray()
        };
        SaveJsonAtomic(Path.Combine(text2, "recovery.json"), value);
        return text2;
    }

    private static void PreserveFile(string source, string destination, string expectedHash)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(destination));
        File.Copy(source, destination, overwrite: false);
        if (!HashFile(destination).Equals(expectedHash, StringComparison.OrdinalIgnoreCase))
        {
            TryDelete(destination);
            throw new IOException("The preserved recovery copy failed verification: " + Path.GetFileName(source) + ".");
        }
    }

    private static string SafeCookedFile(string cookedDirectory, string relativePath)
    {
        if (!Path.GetFileName(relativePath).Equals(relativePath, StringComparison.Ordinal) || string.IsNullOrWhiteSpace(relativePath))
        {
            throw new InvalidDataException("An auxiliary package path is invalid.");
        }
        string text = Path.GetFullPath(cookedDirectory).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
        string fullPath = Path.GetFullPath(Path.Combine(text, relativePath));
        if (!fullPath.StartsWith(text, StringComparison.OrdinalIgnoreCase))
        {
            throw new InvalidDataException("An auxiliary package path escaped CookedPCConsole.");
        }
        return fullPath;
    }

    private static string ValidateCookedDirectory(string cookedDirectory)
    {
        if (string.IsNullOrWhiteSpace(cookedDirectory) || !Directory.Exists(cookedDirectory))
        {
            throw new DirectoryNotFoundException("Choose a valid TAGame\\CookedPCConsole folder.");
        }
        string text = Path.Combine(Path.GetFullPath(cookedDirectory), "TAGame.upk");
        if (!File.Exists(text))
        {
            throw new FileNotFoundException("TAGame.upk was not found in the selected folder.", text);
        }
        return text;
    }

    private static void ValidatePackageFile(string cookedDirectory, string fileName, string role)
    {
        if (!File.Exists(Path.Combine(cookedDirectory, fileName)))
        {
            throw new FileNotFoundException($"The {role} item package is not installed: {fileName}.");
        }
    }

    private static void EnsureGameClosed()
    {
        if (Process.GetProcesses().Any((Process p) => p.ProcessName.Contains("RocketLeague", StringComparison.OrdinalIgnoreCase)))
        {
            throw new InvalidOperationException("Close Rocket League before applying or restoring redirects.");
        }
    }

    private static string HashFile(string path)
    {
        using FileStream source = File.OpenRead(path);
        return Convert.ToHexString(SHA256.HashData(source));
    }

    private static string HashBytes(byte[] bytes)
    {
        return Convert.ToHexString(SHA256.HashData(bytes));
    }

    private static T? LoadJson<T>(string path)
    {
        if (!File.Exists(path))
        {
            return default(T);
        }
        try
        {
            return JsonSerializer.Deserialize<T>(File.ReadAllText(path), EmbeddedData.JsonOptions());
        }
        catch (JsonException)
        {
            return default(T);
        }
    }

    private static void SaveJsonAtomic<T>(string path, T value)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path));
        string text = path + $".tmp.{Guid.NewGuid():N}";
        File.WriteAllText(text, JsonSerializer.Serialize(value, EmbeddedData.JsonOptions()), new UTF8Encoding(encoderShouldEmitUTF8Identifier: false));
        File.Move(text, path, overwrite: true);
    }

    private static string Sanitize(string value)
    {
        char[] invalidFileNameChars = Path.GetInvalidFileNameChars();
        foreach (char oldChar in invalidFileNameChars)
        {
            value = value.Replace(oldChar, '_');
        }
        return value;
    }

    private static void TryDelete(string path)
    {
        try
        {
            if (!string.IsNullOrWhiteSpace(path) && File.Exists(path))
            {
                File.Delete(path);
            }
        }
        catch
        {
        }
    }
}

