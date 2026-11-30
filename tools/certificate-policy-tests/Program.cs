using Rocket_Swap;
var folder = Path.Combine(Path.GetTempPath(), "RocketSwap-certificate-policy-" + Guid.NewGuid());
var path = Path.Combine(folder, "preferences.json");
int checks = 0;
void Expect(bool expected, string label)
{
    bool actual = CertificateCleanupPolicy.ReadRemovalPreference(path);
    if (actual != expected) throw new Exception(label);
    checks++;
}
try
{
    Expect(false, "First launch defaults to one approval");
    Directory.CreateDirectory(folder);
    Expect(false, "Missing preferences defaults to one approval");
    File.WriteAllText(path, "{\"discordRichPresence\":false}");
    Expect(false, "Existing settings migrate without repeated prompts");
    File.WriteAllText(path, "{\"automaticCertificateRemoval\":false}");
    for (int session=0; session<3; session++) Expect(false, "Repeated default sessions retain trust");
    File.WriteAllText(path, "{\"automaticCertificateRemoval\":true}");
    Expect(true, "Running helper observes opt-in at cleanup");
    File.WriteAllText(path, "{\"automaticCertificateRemoval\":false}");
    Expect(false, "Running helper observes opt-out at cleanup");
    foreach (string invalid in new[]{"{", "null", "[]", "{\"automaticCertificateRemoval\":\"false\"}", "{\"automaticCertificateRemoval\":null}"})
    {
        File.WriteAllText(path, invalid);
        Expect(true, "Invalid settings use cleanup instead of retaining trust");
    }
    Console.WriteLine($"PASS: {checks} certificate policy checks; no certificate stores accessed.");
}
finally
{
    if (File.Exists(path)) File.Delete(path);
    if (Directory.Exists(folder)) Directory.Delete(folder);
}
