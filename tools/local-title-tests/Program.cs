using RocketSwapRedirect;
var keys = File.ReadLines(args[1]).Select(s => { try { return Convert.FromBase64String(s.Trim()); } catch { return Array.Empty<byte>(); }}).Where(b => b.Length is 16 or 24 or 32).ToArray();
byte[] original = File.ReadAllBytes(args[0]);
byte[] patched = EncryptedPackageLayout.RestoreTitleNameUpdate(original, keys);
if (ReferenceEquals(original, patched)) throw new Exception("Original package not changed");
if (!ReferenceEquals(patched, EncryptedPackageLayout.RestoreTitleNameUpdate(patched, keys))) throw new Exception("Not idempotent");
byte[] prior = File.ReadAllBytes(args[2]);
byte[] migrated = EncryptedPackageLayout.RestoreTitleNameUpdate(prior, keys);
if (!ReferenceEquals(migrated, EncryptedPackageLayout.RestoreTitleNameUpdate(migrated, keys))) throw new Exception("Migrated package is not idempotent");
File.WriteAllBytes(args[3] + ".migrated.upk", migrated);
File.WriteAllBytes(args[3], patched);
Console.WriteLine("PASS: original and previous title patch migrate; repeat preparation makes no changes.");
if (args.Length > 4) {
    byte[] unsupported = File.ReadAllBytes(args[4]);
    byte[] before = (byte[])unsupported.Clone();
    try {
        EncryptedPackageLayout.RestoreTitleNameUpdate(unsupported, keys);
        throw new Exception("Unsupported scoreboard layout was accepted");
    } catch (InvalidDataException error) when (error.Message.Contains("scoreboard title script is unsupported")) { }
    if (!unsupported.SequenceEqual(before) || !File.ReadAllBytes(args[4]).SequenceEqual(before))
        throw new Exception("Unsupported input was changed");
    Console.WriteLine("PASS: hash-valid unsupported scoreboard layout refused without changing the input buffer or file.");
}
