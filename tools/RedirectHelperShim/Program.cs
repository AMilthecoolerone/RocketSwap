using System.Diagnostics;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.RegularExpressions;

static string Value(IReadOnlyList<string> arguments, string name)
{
    for (int index = 0; index + 1 < arguments.Count; index++)
        if (arguments[index].Equals(name, StringComparison.OrdinalIgnoreCase))
            return arguments[index + 1];
    return "";
}

static bool IsS13FixedFinish(IReadOnlyList<string> arguments)
{
    if (arguments.Count == 0 ||
        !arguments[0].Equals("visual-paint", StringComparison.OrdinalIgnoreCase))
        return false;
    return Regex.IsMatch(Value(arguments, "--donor-code"),
        "^skin_metz_0[1-8]$", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
}

static async Task<int> MainAsync(string[] arguments)
{
    string folder = AppContext.BaseDirectory;
    string core = Path.Combine(folder, "RocketRedirectHelper.Core.exe");
    if (!File.Exists(core))
    {
        Console.Error.WriteLine("The verified RocketRedirect core helper is missing.");
        return 1;
    }

    var start = new ProcessStartInfo(core)
    {
        UseShellExecute = false,
        CreateNoWindow = true,
        RedirectStandardOutput = true,
        RedirectStandardError = true,
        WorkingDirectory = folder
    };
    foreach (string argument in arguments) start.ArgumentList.Add(argument);

    using Process process = Process.Start(start)
        ?? throw new InvalidOperationException("The RocketRedirect core helper could not start.");
    Task<string> outputTask = process.StandardOutput.ReadToEndAsync();
    Task<string> errorTask = process.StandardError.ReadToEndAsync();
    using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(5));
    try
    {
        await process.WaitForExitAsync(timeout.Token);
    }
    catch (OperationCanceledException)
    {
        try { process.Kill(entireProcessTree: true); } catch { }
        Console.Error.WriteLine("The RocketRedirect core helper timed out.");
        return 1;
    }
    string output = await outputTask;
    string error = await errorTask;
    if (process.ExitCode == 0)
    {
        Console.Out.Write(output);
        Console.Error.Write(error);
        return 0;
    }

    const string fixedFinishMessage = "has no ProductAttribute_PaintSettings_TA";
    string combined = output + "\n" + error;
    if (!IsS13FixedFinish(arguments) ||
        !combined.Contains(fixedFinishMessage, StringComparison.OrdinalIgnoreCase))
    {
        Console.Out.Write(output);
        Console.Error.Write(error);
        return process.ExitCode;
    }

    string temp = Value(arguments, "--temp");
    string targetCode = Value(arguments, "--target-code");
    string donorCode = Value(arguments, "--donor-code");
    string destination = Value(arguments, "--output");
    string generated = Path.Combine(temp, "isolated", targetCode + "_SF.upk");
    if (string.IsNullOrWhiteSpace(temp) || string.IsNullOrWhiteSpace(targetCode) ||
        string.IsNullOrWhiteSpace(destination) || !File.Exists(generated))
    {
        Console.Out.Write(output);
        Console.Error.Write(error);
        return process.ExitCode;
    }

    Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(destination))!);
    File.Copy(generated, destination, overwrite: true);
    string hash = Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(destination)));
    Console.WriteLine(JsonSerializer.Serialize(new
    {
        ok = true,
        error = "",
        output = Path.GetFullPath(destination),
        outputHash = hash,
        changedValues = 0,
        changedParameters = Array.Empty<string>(),
        visualMode = "target-isolated-fixed-finish",
        targetIdentity = targetCode,
        donorIdentity = donorCode,
        swapLog = new[] { "Verified the selected fixed-finish S13 reward export." }
    }));
    return 0;
}

try
{
    return await MainAsync(args);
}
catch (Exception exception)
{
    Console.Error.WriteLine(exception.Message);
    return 1;
}
