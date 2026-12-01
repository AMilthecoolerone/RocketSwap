using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.RegularExpressions;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;

namespace Rocket_Swap
{
    internal static class NameSpoofingRules
    {
        internal const string AccountsPath = "/epic/id/v2/sdk/accounts";
        internal const string GameAccountsPath = "/epic/id/v1/accounts";

        private static readonly string[] EpicDomains =
        {
            "epicgames.com",
            "epicgames.dev"
        };

        private static readonly string[] DecryptDomains =
        {
            "epicgames.com",
            "epicgames.dev"
        };

        internal static bool IsAllowedDecryptHost(string host)
        {
            if (string.IsNullOrWhiteSpace(host))
                return false;

            string normalized = host.Trim().TrimEnd('.');
            // Never MITM Epic's XMPP presence servers (friends online status).
            if (normalized.StartsWith("xmpp-", StringComparison.OrdinalIgnoreCase)
                || normalized.StartsWith("xmpp.", StringComparison.OrdinalIgnoreCase))
            {
                return false;
            }

            return DecryptDomains.Any(domain => IsDomainOrSubdomain(normalized, domain));
        }

        internal static bool IsEpicHost(string host)
        {
            return EpicDomains.Any(domain => IsDomainOrSubdomain(host, domain));
        }

        internal static bool IsDomainOrSubdomain(string host, string domain)
        {
            if (string.IsNullOrWhiteSpace(host) || string.IsNullOrWhiteSpace(domain))
                return false;

            string normalizedHost = host.Trim().TrimEnd('.');
            string normalizedDomain = domain.Trim().Trim('.');

            return normalizedHost.Equals(normalizedDomain, StringComparison.OrdinalIgnoreCase)
                || normalizedHost.EndsWith("." + normalizedDomain, StringComparison.OrdinalIgnoreCase);
        }

        internal static bool IsTargetAccountRequest(string fullUrl, string accountId)
        {
            if (string.IsNullOrWhiteSpace(accountId)
                || !Uri.TryCreate(fullUrl, UriKind.Absolute, out Uri uri)
                || !IsEpicHost(uri.Host)
                || !(uri.AbsolutePath.Equals(AccountsPath, StringComparison.OrdinalIgnoreCase)
                     || uri.AbsolutePath.Equals(GameAccountsPath, StringComparison.OrdinalIgnoreCase)))
            {
                return false;
            }

            List<string> accountIds = ParseQuery(uri.Query)
                .Where(pair => pair.Key.Equals("accountId", StringComparison.OrdinalIgnoreCase))
                .Select(pair => pair.Value)
                .ToList();

            // Both clients can batch several players into one lookup. The
            // response rewriter selects the exact account, preserving everyone else.
            return accountIds.Any(value =>
                    value.Equals(accountId, StringComparison.OrdinalIgnoreCase));
        }

        internal static bool TryRewriteDisplayName(
            string body,
            string accountId,
            string spoofName,
            out string updatedBody)
        {
            updatedBody = body;

            if (string.IsNullOrWhiteSpace(body)
                || string.IsNullOrWhiteSpace(accountId)
                || string.IsNullOrEmpty(spoofName))
            {
                return false;
            }

            try
            {
                JToken token = JToken.Parse(body);
                if (token is not JContainer container)
                    return false;

                bool changed = false;
                foreach (JObject account in container.DescendantsAndSelf().OfType<JObject>())
                {
                    JProperty accountIdProperty = account.Properties().FirstOrDefault(
                        property => property.Name.Equals("accountId", StringComparison.OrdinalIgnoreCase));
                    JProperty displayNameProperty = account.Properties().FirstOrDefault(
                        property => property.Name.Equals("displayName", StringComparison.OrdinalIgnoreCase));

                    if (accountIdProperty == null
                        || displayNameProperty == null
                        || !string.Equals(
                            accountIdProperty.Value.Type == JTokenType.String
                                ? accountIdProperty.Value.Value<string>()
                                : null,
                            accountId,
                            StringComparison.OrdinalIgnoreCase))
                    {
                        continue;
                    }

                    if (!string.Equals(
                        displayNameProperty.Value.Type == JTokenType.String
                            ? displayNameProperty.Value.Value<string>()
                            : null,
                        spoofName,
                        StringComparison.Ordinal))
                    {
                        displayNameProperty.Value = spoofName;
                        changed = true;
                    }
                }

                if (!changed)
                    return false;

                updatedBody = token.ToString(Formatting.None);
                return true;
            }
            catch (JsonException)
            {
                return false;
            }
        }

        internal static string GetSafeRequestDescription(string method, string fullUrl)
        {
            if (Uri.TryCreate(fullUrl, UriKind.Absolute, out Uri uri))
                return method + " " + uri.GetLeftPart(UriPartial.Path);

            return method + " <invalid URL>";
        }

        internal static IEnumerable<string> ParseQueryValues(string query, string requestedKey)
        {
            return ParseQuery(query)
                .Where(pair => pair.Key.Equals(requestedKey, StringComparison.OrdinalIgnoreCase))
                .Select(pair => pair.Value);
        }

        private static IEnumerable<KeyValuePair<string, string>> ParseQuery(string query)
        {
            if (string.IsNullOrEmpty(query))
                yield break;

            string trimmed = query[0] == '?' ? query.Substring(1) : query;
            foreach (string segment in trimmed.Split('&'))
            {
                if (segment.Length == 0)
                    continue;

                int separator = segment.IndexOf('=');
                string rawKey = separator >= 0 ? segment.Substring(0, separator) : segment;
                string rawValue = separator >= 0 ? segment.Substring(separator + 1) : string.Empty;

                string key;
                string value;
                try
                {
                    key = Uri.UnescapeDataString(rawKey.Replace("+", " "));
                    value = Uri.UnescapeDataString(rawValue.Replace("+", " "));
                }
                catch (UriFormatException)
                {
                    continue;
                }

                yield return new KeyValuePair<string, string>(key, value);
            }
        }
    }

    internal static class NameSpoofingInput
    {
        internal const int MaximumSpoofNameLength = 64;

        private static readonly Regex AccountIdPattern = new Regex(
            @"\A[0-9a-fA-F]{32}\z",
            RegexOptions.CultureInvariant,
            TimeSpan.FromMilliseconds(100));

        internal static bool TryNormalize(
            string accountId,
            string spoofName,
            out string normalizedAccountId,
            out string normalizedSpoofName,
            out string error)
        {
            normalizedAccountId = (accountId ?? string.Empty).Trim();
            normalizedSpoofName = (spoofName ?? string.Empty).Trim();
            error = string.Empty;

            if (!AccountIdPattern.IsMatch(normalizedAccountId))
            {
                error = "Epic Account ID must contain exactly 32 hexadecimal characters.";
                return false;
            }

            if (normalizedSpoofName.Length == 0)
            {
                error = "Enter a spoofed display name.";
                return false;
            }

            if (normalizedSpoofName.Length > MaximumSpoofNameLength)
            {
                error = "The spoofed name cannot be longer than 64 characters.";
                return false;
            }

            if (normalizedSpoofName.Any(char.IsControl))
            {
                error = "The spoofed name cannot contain control characters.";
                return false;
            }

            normalizedAccountId = normalizedAccountId.ToLowerInvariant();
            return true;
        }
    }
}
