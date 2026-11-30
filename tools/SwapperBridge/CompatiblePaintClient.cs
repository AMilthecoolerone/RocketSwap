using System.Diagnostics;
using System.Security.Cryptography;
using System.Text.Json;
using RocketRedirect;

namespace RocketSwapRedirect;

internal sealed class CompatiblePaintClient
{
    private readonly HelperClient original;
    private readonly string tempRoot;
    private readonly IReadOnlyList<byte[]> keys;

    internal CompatiblePaintClient(string tempRoot, IReadOnlyList<byte[]> keys)
    {
        this.tempRoot = tempRoot;
        this.keys = keys;
        original = new HelperClient(null, tempRoot);
    }

    internal IReadOnlyList<PaintOption> LoadPaints(string tagame) => original.LoadPaints(tagame);

    internal HelperPaintResult BuildIsolatedPaint(string tagame, string target,
        string donor, string output, RedirectMapping mapping) =>
        PreserveLayout(donor, output, original.BuildIsolatedPaint(tagame, target, donor, output, mapping));

    private HelperPaintResult PreserveLayout(string input, string output, HelperPaintResult result)
    {
        EncryptedPackageLayout.Preserve(input, output, keys);
        result.OutputHash = Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(output)));
        return result;
    }

    internal HelperPaintResult BuildPaint(string tagame, string input, string output,
        string paint, string slot)
    {
        if (!slot.Equals("Decal", StringComparison.OrdinalIgnoreCase) &&
            !slot.Equals("Skin", StringComparison.OrdinalIgnoreCase))
            return PreserveLayout(input, output, original.BuildPaint(tagame, input, output, paint, slot));

        // The source helper's paint command activates the declared painted MIC
        // without transplanting the donor under another package identity.
        string work = Path.Combine(tempRoot, "DonorPaint", Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(work);
        try
        {
            var start = new ProcessStartInfo(Path.Combine(AppContext.BaseDirectory, "RocketRedirectHelper.exe")) {
                UseShellExecute = false, CreateNoWindow = true,
                RedirectStandardOutput = true, RedirectStandardError = true,
                WorkingDirectory = AppContext.BaseDirectory
            };
            foreach (string argument in new[] { "paint", "--tagame", tagame,
                    "--input", input, "--output", output, "--paint", paint, "--slot", slot,
                    "--keys", Path.Combine(AppContext.BaseDirectory, "Resources", "keys.txt"),
                    "--temp", work }) start.ArgumentList.Add(argument);
            using Process process = Process.Start(start) ?? throw new InvalidOperationException("The decal paint helper could not start.");
            Task<string> stdout = process.StandardOutput.ReadToEndAsync();
            Task<string> stderr = process.StandardError.ReadToEndAsync();
            if (!process.WaitForExit(240000)) {
                try { process.Kill(entireProcessTree: true); } catch { }
                throw new TimeoutException("The decal paint helper timed out.");
            }
            string response = stdout.GetAwaiter().GetResult();
            string error = stderr.GetAwaiter().GetResult();
            using JsonDocument document = JsonDocument.Parse(response);
            if (process.ExitCode != 0 || !document.RootElement.GetProperty("ok").GetBoolean())
                throw new InvalidOperationException(document.RootElement.TryGetProperty("error", out var reason)
                    ? reason.GetString() : error);
            var result = document.RootElement.Deserialize<HelperPaintResult>(EmbeddedData.JsonOptions()) ??
                throw new InvalidDataException("The decal paint helper returned an empty result.");
            return PreserveLayout(input, output, result);
        }
        finally { try { Directory.Delete(work, recursive: true); } catch { } }
    }
}
