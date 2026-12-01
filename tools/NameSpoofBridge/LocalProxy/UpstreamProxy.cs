using System;
using System.Collections.Generic;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Win32;

namespace Rocket_Swap.LocalProxy;

internal sealed record ProxyEndpoint(string Host, int Port);

internal sealed class UpstreamProxyConfig
{
    internal static UpstreamProxyConfig Direct { get; } = new UpstreamProxyConfig(null, null, Array.Empty<string>());

    private readonly ProxyEndpoint? httpProxy;
    private readonly ProxyEndpoint? httpsProxy;
    private readonly string[] bypassPatterns;
    private readonly bool bypassLocal;

    internal UpstreamProxyConfig(ProxyEndpoint? httpProxy, ProxyEndpoint? httpsProxy, IReadOnlyList<string> bypassEntries)
    {
        this.httpProxy = httpProxy;
        this.httpsProxy = httpsProxy;

        var patterns = new List<string>();
        bool local = false;
        foreach (string raw in bypassEntries)
        {
            string entry = raw.Trim();
            if (entry.Length == 0) continue;
            if (entry.Equals("<local>", StringComparison.OrdinalIgnoreCase))
            {
                local = true;
                continue;
            }
            patterns.Add(entry);
        }
        bypassLocal = local;
        bypassPatterns = patterns.ToArray();
    }

    internal ProxyEndpoint? ResolveFor(string host, bool isHttps, int localListenPort)
    {
        ProxyEndpoint? candidate = isHttps ? httpsProxy : httpProxy;
        if (candidate == null)
            return null;

        if (IsSelfLoopback(candidate, localListenPort))
            return null;

        if (ShouldBypass(host))
            return null;

        return candidate;
    }

    internal static UpstreamProxyConfig CaptureFromSnapshotOrRegistry(string? snapshotPath, int localListenPort)
    {
        if (!string.IsNullOrEmpty(snapshotPath) && File.Exists(snapshotPath))
        {
            try
            {
                var values = JsonSerializer.Deserialize<Dictionary<string, JsonElement>>(File.ReadAllText(snapshotPath));
                if (values != null)
                {
                    int enabled = values.TryGetValue("ProxyEnable", out var en) && en.ValueKind == JsonValueKind.Number
                        ? en.GetInt32()
                        : 0;
                    string? server = values.TryGetValue("ProxyServer", out var srv) && srv.ValueKind == JsonValueKind.String
                        ? srv.GetString()
                        : null;
                    string? bypass = values.TryGetValue("ProxyOverride", out var ovr) && ovr.ValueKind == JsonValueKind.String
                        ? ovr.GetString()
                        : null;
                    return ParseWindowsProxySettings(enabled != 0, server, bypass, localListenPort);
                }
            }
            catch
            {
            }
        }

        try
        {
            using RegistryKey? key = Registry.CurrentUser.OpenSubKey(
                @"Software\Microsoft\Windows\CurrentVersion\Internet Settings");
            if (key == null)
                return Direct;

            bool enabled = Convert.ToInt32(key.GetValue("ProxyEnable", 0)) != 0;
            string? server = Convert.ToString(key.GetValue("ProxyServer", null));
            string? bypass = Convert.ToString(key.GetValue("ProxyOverride", null));
            return ParseWindowsProxySettings(enabled, server, bypass, localListenPort);
        }
        catch
        {
            return Direct;
        }
    }

    internal static UpstreamProxyConfig ParseWindowsProxySettings(
        bool proxyEnabled,
        string? proxyServer,
        string? proxyOverride,
        int localListenPort)
    {
        if (!proxyEnabled || string.IsNullOrWhiteSpace(proxyServer))
            return Direct;

        ProxyEndpoint? defaultEndpoint = null;
        ProxyEndpoint? httpEndpoint = null;
        ProxyEndpoint? httpsEndpoint = null;

        string[] segments = proxyServer.Split(';', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        foreach (string segment in segments)
        {
            int eq = segment.IndexOf('=');
            if (eq > 0)
            {
                string scheme = segment[..eq].Trim();
                string value = segment[(eq + 1)..].Trim();
                if (!TryParseEndpoint(value, out ProxyEndpoint? ep))
                    continue;
                if (scheme.Equals("http", StringComparison.OrdinalIgnoreCase))
                    httpEndpoint = ep;
                else if (scheme.Equals("https", StringComparison.OrdinalIgnoreCase))
                    httpsEndpoint = ep;
            }
            else if (TryParseEndpoint(segment, out ProxyEndpoint? ep))
            {
                defaultEndpoint = ep;
            }
        }

        httpEndpoint ??= defaultEndpoint;
        httpsEndpoint ??= defaultEndpoint;

        if (httpEndpoint != null && IsSelfLoopback(httpEndpoint, localListenPort))
            httpEndpoint = null;
        if (httpsEndpoint != null && IsSelfLoopback(httpsEndpoint, localListenPort))
            httpsEndpoint = null;

        if (httpEndpoint == null && httpsEndpoint == null)
            return Direct;

        string[] overrides = string.IsNullOrWhiteSpace(proxyOverride)
            ? Array.Empty<string>()
            : proxyOverride.Split(';', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);

        return new UpstreamProxyConfig(httpEndpoint, httpsEndpoint, overrides);
    }

    private bool ShouldBypass(string host)
    {
        string normalized = (host ?? string.Empty).Trim().TrimEnd('.');
        if (normalized.Length == 0)
            return false;

        if (bypassLocal)
        {
            if (normalized.IndexOf('.') < 0
                || normalized.Equals("localhost", StringComparison.OrdinalIgnoreCase)
                || normalized.Equals("127.0.0.1", StringComparison.Ordinal)
                || normalized.Equals("::1", StringComparison.Ordinal))
            {
                return true;
            }
        }

        foreach (string pattern in bypassPatterns)
        {
            if (MatchesWildcard(normalized, pattern))
                return true;
        }

        return false;
    }

    private static bool MatchesWildcard(string value, string pattern)
    {
        if (pattern.IndexOf('*') < 0)
            return value.Equals(pattern, StringComparison.OrdinalIgnoreCase);

        string regex = "^" + Regex.Escape(pattern).Replace("\\*", ".*") + "$";
        return Regex.IsMatch(value, regex, RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
    }

    private static bool TryParseEndpoint(string raw, out ProxyEndpoint? endpoint)
    {
        endpoint = null;
        string trimmed = raw.Trim();
        if (trimmed.Length == 0)
            return false;

        if (trimmed.Contains("://", StringComparison.Ordinal))
        {
            if (Uri.TryCreate(trimmed, UriKind.Absolute, out Uri? uri) && !string.IsNullOrEmpty(uri.Host) && uri.Port > 0)
            {
                endpoint = new ProxyEndpoint(uri.Host, uri.Port);
                return true;
            }
            return false;
        }

        if (trimmed.StartsWith("[", StringComparison.Ordinal))
        {
            int close = trimmed.IndexOf(']');
            if (close <= 1) return false;
            string host = trimmed[1..close];
            int port = 80;
            if (close + 1 < trimmed.Length && trimmed[close + 1] == ':')
            {
                if (!int.TryParse(trimmed[(close + 2)..], out port) || port <= 0 || port > 65535)
                    return false;
            }
            endpoint = new ProxyEndpoint(host, port);
            return true;
        }

        int colon = trimmed.LastIndexOf(':');
        if (colon > 0)
        {
            string host = trimmed[..colon].Trim();
            if (host.Length == 0) return false;
            if (!int.TryParse(trimmed[(colon + 1)..], out int port) || port <= 0 || port > 65535)
                return false;
            endpoint = new ProxyEndpoint(host, port);
            return true;
        }

        endpoint = new ProxyEndpoint(trimmed, 80);
        return true;
    }

    private static bool IsSelfLoopback(ProxyEndpoint endpoint, int localListenPort)
    {
        if (endpoint.Port != localListenPort)
            return false;
        return endpoint.Host.Equals("127.0.0.1", StringComparison.Ordinal)
            || endpoint.Host.Equals("localhost", StringComparison.OrdinalIgnoreCase)
            || endpoint.Host.Equals("::1", StringComparison.Ordinal);
    }
}

internal static class UpstreamConnector
{
    internal static async Task<TcpClient> ConnectDirectAsync(string host, int port, CancellationToken ct)
    {
        var client = new TcpClient { NoDelay = true };
        try
        {
            await client.ConnectAsync(host, port, ct).ConfigureAwait(false);
            return client;
        }
        catch
        {
            client.Dispose();
            throw;
        }
    }

    internal static async Task<(TcpClient Client, Stream Stream)> ConnectTunnelAsync(
        string targetHost,
        int targetPort,
        ProxyEndpoint? upstreamProxy,
        CancellationToken ct)
    {
        if (upstreamProxy == null)
        {
            TcpClient direct = await ConnectDirectAsync(targetHost, targetPort, ct).ConfigureAwait(false);
            return (direct, direct.GetStream());
        }

        TcpClient proxyClient = await ConnectDirectAsync(upstreamProxy.Host, upstreamProxy.Port, ct).ConfigureAwait(false);
        try
        {
            NetworkStream net = proxyClient.GetStream();
            string authority = targetHost.Contains(':') ? $"[{targetHost}]:{targetPort}" : $"{targetHost}:{targetPort}";
            byte[] connectBytes = Encoding.ASCII.GetBytes(
                $"CONNECT {authority} HTTP/1.1\r\nHost: {authority}\r\nProxy-Connection: Keep-Alive\r\n\r\n");
            await net.WriteAsync(connectBytes, ct).ConfigureAwait(false);
            await net.FlushAsync(ct).ConfigureAwait(false);

            var reader = new BufferedHttpStream(net);
            HttpResponseHead? response = await HttpParser.ReadResponseHeadAsync(reader, ct).ConfigureAwait(false);
            if (response == null)
                throw new IOException("Upstream proxy closed the connection during CONNECT.");
            if (response.StatusCode < 200 || response.StatusCode >= 300)
                throw new IOException($"Upstream proxy rejected CONNECT to {authority} with HTTP {response.StatusCode}.");

            return (proxyClient, reader.DetachAsStream());
        }
        catch
        {
            proxyClient.Dispose();
            throw;
        }
    }
}
