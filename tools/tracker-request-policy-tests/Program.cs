using RocketSwap.TrackerBridge;

int checks = 0;

void Expect(bool actual, bool expected, string label)
{
    if (actual != expected)
        throw new Exception($"FAIL: {label} (expected {expected}, got {actual})");
    checks++;
}

// --- WebSocket policy (/ws) ---
Expect(LocalRequestPolicy.AllowWebSocket("http://127.0.0.1:8765"), true, "WS exact allowed origin");
foreach (string? badOrigin in new string?[]
{
    null,
    "",
    " ",
    "null",
    "https://example.com",
    "http://evil.local",
    "http://localhost:8765",
    "http://127.0.0.1:8766",
    "http://127.0.0.1:80",
    "http://127.0.0.1",
    "https://127.0.0.1:8765",
    "http://127.0.0.1:8765.example.com",
    "http://127.0.0.1:8765/",
    "http://127.0.0.1:8765/ws",
    "HTTP://127.0.0.1:8765"
})
{
    Expect(LocalRequestPolicy.AllowWebSocket(badOrigin), false, $"WS rejects origin '{badOrigin ?? "<null>"}'");
}

// --- Local HTTP policy (/api/* and /rank_icon) ---
foreach (string? okOrigin in new string?[] { null, "", "http://127.0.0.1:8765" })
{
    foreach (string? okSite in new string?[] { null, "", "same-origin", "SAME-ORIGIN", "none", "None" })
    {
        Expect(LocalRequestPolicy.AllowLocalHttp(okOrigin, okSite), true,
               $"HTTP allows origin '{okOrigin ?? "<null>"}' + Sec-Fetch-Site '{okSite ?? "<null>"}'");
    }
    foreach (string badSite in new[] { "cross-site", "same-site", "CROSS-SITE", "unknown", " " })
    {
        Expect(LocalRequestPolicy.AllowLocalHttp(okOrigin, badSite), false,
               $"HTTP rejects origin '{okOrigin ?? "<null>"}' + Sec-Fetch-Site '{badSite}'");
    }
}

foreach (string badOrigin in new[]
{
    " ",
    "null",
    "https://example.com",
    "http://localhost:8765",
    "http://127.0.0.1:8766",
    "https://127.0.0.1:8765",
    "http://127.0.0.1:8765.example.com",
    "http://127.0.0.1:8765/",
    "HTTP://127.0.0.1:8765"
})
{
    foreach (string? site in new string?[] { null, "same-origin", "none", "cross-site", "same-site" })
    {
        Expect(LocalRequestPolicy.AllowLocalHttp(badOrigin, site), false,
               $"HTTP rejects bad origin '{badOrigin}' even with Sec-Fetch-Site '{site ?? "<null>"}'");
    }
}

Console.WriteLine($"PASS: {checks} tracker local request policy checks passed.");
