internal static class RankFiles
{
    internal static void Restore(string original, string live)
    {
        if (!File.Exists(original)) throw new FileNotFoundException();
        var temporary = live + ".rocketswap_restore";
        try { File.Copy(original, temporary, true); File.Move(temporary, live, true); }
        finally { if (File.Exists(temporary)) File.Delete(temporary); }
    }
}
