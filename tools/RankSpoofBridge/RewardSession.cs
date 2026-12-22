using System.Security.Cryptography;
using System.Text.Json;

internal sealed class RewardSession(string root, string cooked)
{
    private string State => Path.Combine(root, "reward-session.json");
    private string Original => Path.Combine(root, "Backups", "GFxShell_SF.session-original");
    private string Live => Path.Combine(cooked, "GFxShell_SF.upk");
    private sealed record Snapshot(string Target, string Before, string After);
    private static string Hash(string path) { using var file = File.OpenRead(path); return Convert.ToHexString(SHA256.HashData(file)); }

    internal void Apply(string prepared)
    {
        if (File.Exists(State)) throw new IOException("Previous reward session needs restoration");
        Directory.CreateDirectory(Path.GetDirectoryName(Original)!);
        File.Copy(Live, Original, true);
        var snapshot = new Snapshot(Path.GetFullPath(Live), Hash(Original), Hash(prepared));
        var temp = State + ".tmp";
        File.WriteAllText(temp, JsonSerializer.Serialize(snapshot));
        File.Move(temp, State, true); // Persist recovery information before touching the live file.
        RankFiles.Restore(prepared, Live);
    }

    internal void Restore()
    {
        if (!File.Exists(State)) return;
        var snapshot = JsonSerializer.Deserialize<Snapshot>(File.ReadAllText(State)) ?? throw new IOException();
        if (!Path.GetFullPath(Live).Equals(snapshot.Target, StringComparison.OrdinalIgnoreCase) ||
            !File.Exists(Original) || Hash(Original) != snapshot.Before) throw new IOException("Reward backup mismatch");
        var current = Hash(Live);
        if (current == snapshot.After) RankFiles.Restore(Original, Live);
        else if (current != snapshot.Before) throw new IOException("Menu changed since reward preparation");
        File.Delete(State);
    }
}
