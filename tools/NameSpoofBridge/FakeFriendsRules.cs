using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;

namespace Rocket_Swap
{
    internal sealed class FakeFriendEntry
    {
        internal string AccountId { get; init; } = string.Empty;
        internal string DisplayName { get; init; } = string.Empty;
        internal bool Favorite { get; init; }
    }

    internal static class FakeFriendsRules
    {
        private const string FriendsPathPrefix = "/epic/friends/v1/";
        private static readonly Regex AccountIdPattern = new Regex(
            @"\A[0-9a-fA-F]{32}\z", RegexOptions.CultureInvariant,
            TimeSpan.FromMilliseconds(100));

        internal static IReadOnlyList<FakeFriendEntry> Load(string path)
        {
            var result = new List<FakeFriendEntry>();
            try
            {
                if (!File.Exists(path)) return result;
                JObject root = JObject.Parse(File.ReadAllText(path));
                if (root["friends"] is not JArray friends) return result;
                foreach (JObject item in friends.OfType<JObject>())
                {
                    if (item.Value<bool?>("active") == false) continue;
                    string id = (item.Value<string>("accountId") ?? string.Empty).Trim().ToLowerInvariant();
                    string name = (item.Value<string>("displayName") ?? string.Empty).Trim();
                    if (!AccountIdPattern.IsMatch(id) || name.Length == 0 || name.Length > 64 ||
                        name.Any(char.IsControl)) continue;
                    if (result.Any(entry => entry.AccountId.Equals(id, StringComparison.OrdinalIgnoreCase)))
                        continue;
                    result.Add(new FakeFriendEntry
                    {
                        AccountId = id,
                        DisplayName = name,
                        Favorite = item.Value<bool?>("favorite") ?? false
                    });
                }
            }
            catch (JsonException)
            {
                // Fail closed: malformed local configuration injects nothing.
            }
            catch (IOException)
            {
            }
            catch (UnauthorizedAccessException)
            {
            }
            return result;
        }

        private static bool IsFriendsListPath(string absolutePath)
        {
            if (!absolutePath.StartsWith(FriendsPathPrefix, StringComparison.OrdinalIgnoreCase))
                return false;
            string trimmed = absolutePath.TrimEnd('/');
            return !trimmed.EndsWith("/blocklist", StringComparison.OrdinalIgnoreCase) &&
                   !trimmed.EndsWith("/settings", StringComparison.OrdinalIgnoreCase);
        }

        internal static bool IsTargetRequest(string fullUrl)
        {
            if (!Uri.TryCreate(fullUrl, UriKind.Absolute, out Uri? uri) ||
                !NameSpoofingRules.IsEpicHost(uri.Host)) return false;
            return IsFriendsListPath(uri.AbsolutePath) ||
                   uri.AbsolutePath.Equals(NameSpoofingRules.AccountsPath,
                                           StringComparison.OrdinalIgnoreCase);
        }

        internal static bool TryRewrite(string fullUrl, string body,
            IReadOnlyList<FakeFriendEntry> entries, out string updatedBody)
        {
            updatedBody = body;
            if (entries.Count == 0 || !Uri.TryCreate(fullUrl, UriKind.Absolute, out Uri? uri) ||
                !NameSpoofingRules.IsEpicHost(uri.Host)) return false;
            try
            {
                if (IsFriendsListPath(uri.AbsolutePath))
                    return TryAddFriends(body, entries, out updatedBody);
                if (uri.AbsolutePath.Equals(NameSpoofingRules.AccountsPath,
                                            StringComparison.OrdinalIgnoreCase))
                    return TryAddAccountNames(uri, body, entries, out updatedBody);
            }
            catch (JsonException)
            {
            }
            return false;
        }

        private static bool TryAddFriends(string body, IReadOnlyList<FakeFriendEntry> entries,
            out string updatedBody)
        {
            updatedBody = body;
            JObject root = JObject.Parse(body);
            if (root["friends"] is not JArray friends) return false;
            var existing = new HashSet<string>(
                friends.OfType<JObject>().Select(item => item.Value<string>("accountId") ?? string.Empty),
                StringComparer.OrdinalIgnoreCase);
            bool changed = false;
            foreach (FakeFriendEntry entry in entries)
            {
                if (!existing.Add(entry.AccountId)) continue;
                friends.Add(new JObject
                {
                    ["accountId"] = entry.AccountId,
                    ["created"] = "2026-01-01T00:00:00.000Z",
                    ["favorite"] = entry.Favorite
                });
                changed = true;
            }
            if (changed) updatedBody = root.ToString(Formatting.None);
            return changed;
        }

        private static bool TryAddAccountNames(Uri uri, string body,
            IReadOnlyList<FakeFriendEntry> entries, out string updatedBody)
        {
            updatedBody = body;
            var requested = new HashSet<string>(
                NameSpoofingRules.ParseQueryValues(uri.Query, "accountId"),
                StringComparer.OrdinalIgnoreCase);
            if (requested.Count == 0) return false;
            JArray accounts = string.IsNullOrWhiteSpace(body) ? new JArray() : JArray.Parse(body);
            var existing = new HashSet<string>(
                accounts.OfType<JObject>().Select(item => item.Value<string>("accountId") ?? string.Empty),
                StringComparer.OrdinalIgnoreCase);
            bool changed = false;
            foreach (FakeFriendEntry entry in entries)
            {
                if (!requested.Contains(entry.AccountId) || !existing.Add(entry.AccountId)) continue;
                accounts.Add(new JObject
                {
                    ["accountId"] = entry.AccountId,
                    ["displayName"] = entry.DisplayName,
                    ["preferredLanguage"] = "en",
                    ["linkedAccounts"] = new JArray()
                });
                changed = true;
            }
            if (changed) updatedBody = accounts.ToString(Formatting.None);
            return changed;
        }
    }
}
