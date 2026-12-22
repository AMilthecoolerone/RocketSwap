using System;

namespace RocketSwap.TrackerBridge;

internal static class LocalRequestPolicy
{
    internal const string AllowedOrigin = "http://127.0.0.1:8765";

    internal static bool AllowWebSocket(string? origin) =>
        string.Equals(origin, AllowedOrigin, StringComparison.Ordinal);

    internal static bool AllowLocalHttp(string? origin, string? secFetchSite)
    {
        if (!string.IsNullOrEmpty(origin) &&
            !string.Equals(origin, AllowedOrigin, StringComparison.Ordinal))
        {
            return false;
        }

        if (!string.IsNullOrEmpty(secFetchSite) &&
            !string.Equals(secFetchSite, "same-origin", StringComparison.OrdinalIgnoreCase) &&
            !string.Equals(secFetchSite, "none", StringComparison.OrdinalIgnoreCase))
        {
            return false;
        }

        return true;
    }
}
