using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using ZstdSharp;

namespace Rocket_Swap.LocalProxy;

internal sealed record HttpHeader(string Name, string Value);

internal sealed class HttpRequestHead
{
    internal string Method { get; set; } = string.Empty;
    internal string Target { get; set; } = string.Empty;
    internal string Version { get; set; } = "HTTP/1.1";
    internal List<HttpHeader> Headers { get; } = new();

    internal string? GetHeader(string name)
    {
        foreach (HttpHeader h in Headers)
        {
            if (h.Name.Equals(name, StringComparison.OrdinalIgnoreCase))
                return h.Value;
        }
        return null;
    }

    internal bool IsChunked
    {
        get
        {
            foreach (HttpHeader h in Headers)
            {
                if (h.Name.Equals("Transfer-Encoding", StringComparison.OrdinalIgnoreCase)
                    && h.Value.Contains("chunked", StringComparison.OrdinalIgnoreCase))
                {
                    return true;
                }
            }
            return false;
        }
    }

    internal bool TryGetContentLength(out long length)
    {
        string? value = GetHeader("Content-Length");
        if (value != null && long.TryParse(value.Trim(), NumberStyles.None, CultureInfo.InvariantCulture, out length))
            return true;
        length = 0;
        return false;
    }

    internal bool ShouldClose
    {
        get
        {
            string? conn = GetHeader("Connection");
            if (Version.Equals("HTTP/1.0", StringComparison.OrdinalIgnoreCase))
                return conn == null || !conn.Contains("keep-alive", StringComparison.OrdinalIgnoreCase);
            return conn != null && conn.Contains("close", StringComparison.OrdinalIgnoreCase);
        }
    }

    internal byte[] Serialize(string? overrideTarget = null, bool stripProxyHeaders = false)
    {
        var sb = new StringBuilder();
        sb.Append(Method).Append(' ').Append(overrideTarget ?? Target).Append(' ').Append(Version).Append("\r\n");
        bool hasConnection = Headers.Any(h => h.Name.Equals("Connection", StringComparison.OrdinalIgnoreCase));
        foreach (HttpHeader h in Headers)
        {
            if (stripProxyHeaders && h.Name.Equals("Proxy-Connection", StringComparison.OrdinalIgnoreCase))
            {
                if (!hasConnection)
                {
                    sb.Append("Connection: ").Append(h.Value).Append("\r\n");
                    hasConnection = true;
                }
                continue;
            }
            sb.Append(h.Name).Append(": ").Append(h.Value).Append("\r\n");
        }
        sb.Append("\r\n");
        return Encoding.ASCII.GetBytes(sb.ToString());
    }
}

internal sealed class HttpResponseHead
{
    internal string Version { get; set; } = "HTTP/1.1";
    internal int StatusCode { get; set; }
    internal string ReasonPhrase { get; set; } = string.Empty;
    internal List<HttpHeader> Headers { get; } = new();

    internal string? GetHeader(string name)
    {
        foreach (HttpHeader h in Headers)
        {
            if (h.Name.Equals(name, StringComparison.OrdinalIgnoreCase))
                return h.Value;
        }
        return null;
    }

    internal bool IsChunked
    {
        get
        {
            foreach (HttpHeader h in Headers)
            {
                if (h.Name.Equals("Transfer-Encoding", StringComparison.OrdinalIgnoreCase)
                    && h.Value.Contains("chunked", StringComparison.OrdinalIgnoreCase))
                {
                    return true;
                }
            }
            return false;
        }
    }

    internal bool TryGetContentLength(out long length)
    {
        string? value = GetHeader("Content-Length");
        if (value != null && long.TryParse(value.Trim(), NumberStyles.None, CultureInfo.InvariantCulture, out length))
            return true;
        length = 0;
        return false;
    }

    internal bool HasNoBody(string requestMethod)
    {
        if (requestMethod.Equals("HEAD", StringComparison.OrdinalIgnoreCase))
            return true;
        return (StatusCode >= 100 && StatusCode < 200) || StatusCode == 204 || StatusCode == 304;
    }

    internal bool ShouldClose(string requestMethod)
    {
        string? conn = GetHeader("Connection");
        if (Version.Equals("HTTP/1.0", StringComparison.OrdinalIgnoreCase))
        {
            if (conn == null || !conn.Contains("keep-alive", StringComparison.OrdinalIgnoreCase))
                return true;
        }
        else if (conn != null && conn.Contains("close", StringComparison.OrdinalIgnoreCase))
        {
            return true;
        }

        if (!HasNoBody(requestMethod) && !IsChunked && !TryGetContentLength(out _))
            return true;

        return false;
    }

    internal byte[] Serialize()
    {
        var sb = new StringBuilder();
        sb.Append(Version).Append(' ').Append(StatusCode.ToString(CultureInfo.InvariantCulture));
        if (!string.IsNullOrEmpty(ReasonPhrase))
            sb.Append(' ').Append(ReasonPhrase);
        sb.Append("\r\n");
        foreach (HttpHeader h in Headers)
            sb.Append(h.Name).Append(": ").Append(h.Value).Append("\r\n");
        sb.Append("\r\n");
        return Encoding.ASCII.GetBytes(sb.ToString());
    }

    internal HttpResponseHead Clone()
    {
        var copy = new HttpResponseHead
        {
            Version = Version,
            StatusCode = StatusCode,
            ReasonPhrase = ReasonPhrase
        };
        copy.Headers.AddRange(Headers);
        return copy;
    }
}

internal sealed class ProxySession
{
    internal string Method { get; init; } = string.Empty;
    internal string Host { get; init; } = string.Empty;
    internal int Port { get; init; }
    internal string FullUrl { get; init; } = string.Empty;
    internal bool IsConnect { get; init; }
    internal bool IsHttps { get; init; }
    internal int? ProcessId { get; init; }
    internal string? ProcessName { get; init; }
    internal HttpRequestHead? RequestHead { get; init; }

    internal bool BypassGateway { get; set; }
    internal bool NoDecrypt { get; set; }
    internal bool BufferResponse { get; set; }

    internal HttpResponseHead? ResponseHead { get; set; }
    internal byte[] RawResponseWireBody { get; set; } = Array.Empty<byte>();
    internal byte[] ResponseTransferBody { get; set; } = Array.Empty<byte>();

    internal bool ResponseRewritten { get; private set; }
    internal HttpResponseHead? RewrittenResponseHead { get; private set; }
    internal byte[]? RewrittenResponseBody { get; private set; }

    internal int ResponseCode => ResponseHead?.StatusCode ?? 0;

    internal string GetResponseHeader(string name) => ResponseHead?.GetHeader(name) ?? string.Empty;

    internal string GetDecodedResponseBodyAsString()
    {
        if (ResponseRewritten && RewrittenResponseBody != null)
            return Encoding.UTF8.GetString(RewrittenResponseBody);

        byte[] payload = HttpParser.DecodeContentEncoding(
            ResponseTransferBody,
            ResponseHead?.GetHeader("Content-Encoding"));

        Encoding encoding = ResolveCharset(ResponseHead?.GetHeader("Content-Type"));
        return encoding.GetString(payload);
    }

    internal void SetRewrittenResponseBody(string newBody)
    {
        byte[] utf8 = Encoding.UTF8.GetBytes(newBody ?? string.Empty);
        HttpResponseHead updated = (ResponseHead ?? new HttpResponseHead()).Clone();

        int existingContentLengthIndex = -1;
        for (int i = updated.Headers.Count - 1; i >= 0; i--)
        {
            string name = updated.Headers[i].Name;
            if (name.Equals("Content-Encoding", StringComparison.OrdinalIgnoreCase)
                || name.Equals("Transfer-Encoding", StringComparison.OrdinalIgnoreCase))
            {
                updated.Headers.RemoveAt(i);
            }
            else if (name.Equals("Content-Length", StringComparison.OrdinalIgnoreCase))
            {
                existingContentLengthIndex = i;
                updated.Headers.RemoveAt(i);
            }
        }

        var contentLengthHeader = new HttpHeader(
            "Content-Length",
            utf8.Length.ToString(CultureInfo.InvariantCulture));
        if (existingContentLengthIndex >= 0 && existingContentLengthIndex <= updated.Headers.Count)
            updated.Headers.Insert(existingContentLengthIndex, contentLengthHeader);
        else
            updated.Headers.Add(contentLengthHeader);

        RewrittenResponseHead = updated;
        RewrittenResponseBody = utf8;
        ResponseRewritten = true;
    }

    // Builds an offline session from raw HTTP fixture bytes for unit tests.
    internal static ProxySession FromFixtureBytes(byte[] rawRequest, byte[] rawResponse)
    {
        using var reqStream = new MemoryStream(rawRequest, writable: false);
        var reqReader = new BufferedHttpStream(reqStream);
        HttpRequestHead reqHead = HttpParser.ReadRequestHeadAsync(reqReader, CancellationToken.None)
            .GetAwaiter().GetResult()
            ?? throw new InvalidDataException("Invalid fixture HTTP request.");

        string host = reqHead.GetHeader("Host") ?? string.Empty;
        string fullUrl = reqHead.Target;
        bool isHttps = fullUrl.StartsWith("https://", StringComparison.OrdinalIgnoreCase);
        int port = isHttps ? 443 : 80;
        if (Uri.TryCreate(fullUrl, UriKind.Absolute, out Uri? uri))
        {
            host = uri.Host;
            port = uri.Port;
        }
        else if (!string.IsNullOrEmpty(host))
        {
            int colon = host.LastIndexOf(':');
            if (colon > 0 && int.TryParse(host[(colon + 1)..], out int parsedPort))
            {
                port = parsedPort;
                host = host[..colon];
            }
            fullUrl = (isHttps ? "https://" : "http://") + host + reqHead.Target;
        }

        using var respStream = new MemoryStream(rawResponse, writable: false);
        var respReader = new BufferedHttpStream(respStream);
        HttpResponseHead respHead = HttpParser.ReadResponseHeadAsync(respReader, CancellationToken.None)
            .GetAwaiter().GetResult()
            ?? throw new InvalidDataException("Invalid fixture HTTP response.");
        var (wireBody, transferBody, _) = HttpParser.ReadResponseBodyBufferedAsync(
            respReader, respHead, reqHead.Method, CancellationToken.None).GetAwaiter().GetResult();

        return new ProxySession
        {
            Method = reqHead.Method,
            Host = host,
            Port = port,
            FullUrl = fullUrl,
            IsConnect = reqHead.Method.Equals("CONNECT", StringComparison.OrdinalIgnoreCase),
            IsHttps = isHttps,
            RequestHead = reqHead,
            ResponseHead = respHead,
            RawResponseWireBody = wireBody,
            ResponseTransferBody = transferBody
        };
    }

    private static Encoding ResolveCharset(string? contentType)
    {
        if (string.IsNullOrWhiteSpace(contentType))
            return Encoding.UTF8;

        int idx = contentType.IndexOf("charset=", StringComparison.OrdinalIgnoreCase);
        if (idx < 0)
            return Encoding.UTF8;

        string charset = contentType[(idx + 8)..].Trim();
        int semi = charset.IndexOf(';');
        if (semi >= 0)
            charset = charset[..semi].Trim();
        charset = charset.Trim('"');
        if (charset.Length == 0 || charset.Equals("utf-8", StringComparison.OrdinalIgnoreCase)
            || charset.Equals("utf8", StringComparison.OrdinalIgnoreCase))
        {
            return Encoding.UTF8;
        }

        try
        {
            return Encoding.GetEncoding(charset);
        }
        catch
        {
            return Encoding.UTF8;
        }
    }
}

internal sealed class BufferedHttpStream
{
    private readonly Stream inner;
    private readonly byte[] buffer = new byte[16384];
    private int offset;
    private int count;

    internal BufferedHttpStream(Stream inner)
    {
        this.inner = inner;
    }

    internal Stream InnerStream => inner;

    internal int BufferedCount => count - offset;

    internal async ValueTask DrainBufferedAsync(Stream destination, CancellationToken ct)
    {
        if (offset < count)
        {
            await destination.WriteAsync(buffer.AsMemory(offset, count - offset), ct).ConfigureAwait(false);
            offset = count = 0;
        }
    }

    internal async ValueTask<int> ReadAsync(Memory<byte> destination, CancellationToken ct)
    {
        if (offset < count)
        {
            int toCopy = Math.Min(destination.Length, count - offset);
            buffer.AsSpan(offset, toCopy).CopyTo(destination.Span);
            offset += toCopy;
            if (offset == count)
                offset = count = 0;
            return toCopy;
        }

        return await inner.ReadAsync(destination, ct).ConfigureAwait(false);
    }

    internal async ValueTask<string?> ReadLineAsync(int maxLength, CancellationToken ct)
    {
        using var line = new MemoryStream(128);
        while (true)
        {
            if (offset == count)
            {
                offset = 0;
                count = await inner.ReadAsync(buffer, ct).ConfigureAwait(false);
                if (count == 0)
                    return line.Length == 0 ? null : Encoding.ASCII.GetString(line.GetBuffer(), 0, (int)line.Length);
            }

            int nl = Array.IndexOf(buffer, (byte)'\n', offset, count - offset);
            if (nl >= 0)
            {
                int segmentLen = nl - offset + 1;
                if (line.Length + segmentLen > maxLength)
                    throw new InvalidDataException("HTTP header line exceeded maximum length.");
                line.Write(buffer, offset, segmentLen);
                offset = nl + 1;
                if (offset == count)
                    offset = count = 0;

                int len = (int)line.Length;
                byte[] bytes = line.GetBuffer();
                if (len > 0 && bytes[len - 1] == '\n') len--;
                if (len > 0 && bytes[len - 1] == '\r') len--;
                return Encoding.ASCII.GetString(bytes, 0, len);
            }

            int available = count - offset;
            if (line.Length + available > maxLength)
                throw new InvalidDataException("HTTP header line exceeded maximum length.");
            line.Write(buffer, offset, available);
            offset = count = 0;
        }
    }

    internal Stream DetachAsStream()
    {
        if (offset >= count)
            return inner;

        byte[] remaining = new byte[count - offset];
        Buffer.BlockCopy(buffer, offset, remaining, 0, remaining.Length);
        offset = count = 0;
        return new PrefixedStream(remaining, inner);
    }
}

internal sealed class PrefixedStream : Stream
{
    private readonly byte[] prefix;
    private int prefixOffset;
    private readonly Stream inner;

    internal PrefixedStream(byte[] prefix, Stream inner)
    {
        this.prefix = prefix;
        this.inner = inner;
    }

    public override bool CanRead => true;
    public override bool CanSeek => false;
    public override bool CanWrite => inner.CanWrite;
    public override long Length => throw new NotSupportedException();
    public override long Position { get => throw new NotSupportedException(); set => throw new NotSupportedException(); }

    public override int Read(byte[] buffer, int offset, int count)
    {
        if (prefixOffset < prefix.Length)
        {
            int n = Math.Min(count, prefix.Length - prefixOffset);
            Buffer.BlockCopy(prefix, prefixOffset, buffer, offset, n);
            prefixOffset += n;
            return n;
        }
        return inner.Read(buffer, offset, count);
    }

    public override ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
    {
        if (prefixOffset < prefix.Length)
        {
            int n = Math.Min(buffer.Length, prefix.Length - prefixOffset);
            prefix.AsSpan(prefixOffset, n).CopyTo(buffer.Span);
            prefixOffset += n;
            return ValueTask.FromResult(n);
        }
        return inner.ReadAsync(buffer, cancellationToken);
    }

    public override void Write(byte[] buffer, int offset, int count) => inner.Write(buffer, offset, count);
    public override ValueTask WriteAsync(ReadOnlyMemory<byte> buffer, CancellationToken cancellationToken = default) => inner.WriteAsync(buffer, cancellationToken);
    public override void Flush() => inner.Flush();
    public override Task FlushAsync(CancellationToken cancellationToken) => inner.FlushAsync(cancellationToken);
    public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
    public override void SetLength(long value) => throw new NotSupportedException();
}

internal static class HttpParser
{
    private const int MaxHeaderLineBytes = 16384;
    private const int MaxHeaderCount = 256;

    internal static async Task<HttpRequestHead?> ReadRequestHeadAsync(BufferedHttpStream reader, CancellationToken ct)
    {
        string? requestLine = await reader.ReadLineAsync(MaxHeaderLineBytes, ct).ConfigureAwait(false);
        if (requestLine == null)
            return null;

        while (requestLine.Length == 0)
        {
            requestLine = await reader.ReadLineAsync(MaxHeaderLineBytes, ct).ConfigureAwait(false);
            if (requestLine == null)
                return null;
        }

        string[] parts = requestLine.Split(' ', 3, StringSplitOptions.RemoveEmptyEntries);
        if (parts.Length < 2)
            throw new InvalidDataException("Malformed HTTP request line.");

        var head = new HttpRequestHead
        {
            Method = parts[0],
            Target = parts[1],
            Version = parts.Length >= 3 ? parts[2] : "HTTP/1.1"
        };

        await ReadHeadersIntoAsync(reader, head.Headers, ct).ConfigureAwait(false);
        return head;
    }

    internal static async Task<HttpResponseHead?> ReadResponseHeadAsync(BufferedHttpStream reader, CancellationToken ct)
    {
        string? statusLine = await reader.ReadLineAsync(MaxHeaderLineBytes, ct).ConfigureAwait(false);
        if (statusLine == null)
            return null;

        int firstSpace = statusLine.IndexOf(' ');
        if (firstSpace <= 0)
            throw new InvalidDataException("Malformed HTTP response status line.");

        string version = statusLine[..firstSpace];
        string remainder = statusLine[(firstSpace + 1)..].TrimStart();
        int secondSpace = remainder.IndexOf(' ');
        string codeText = secondSpace >= 0 ? remainder[..secondSpace] : remainder;
        string reason = secondSpace >= 0 ? remainder[(secondSpace + 1)..] : string.Empty;

        if (!int.TryParse(codeText, NumberStyles.None, CultureInfo.InvariantCulture, out int statusCode))
            throw new InvalidDataException("Malformed HTTP response status code.");

        var head = new HttpResponseHead
        {
            Version = version,
            StatusCode = statusCode,
            ReasonPhrase = reason
        };

        await ReadHeadersIntoAsync(reader, head.Headers, ct).ConfigureAwait(false);
        return head;
    }

    private static async Task ReadHeadersIntoAsync(
        BufferedHttpStream reader,
        List<HttpHeader> headers,
        CancellationToken ct)
    {
        while (true)
        {
            string? line = await reader.ReadLineAsync(MaxHeaderLineBytes, ct).ConfigureAwait(false);
            if (line == null || line.Length == 0)
                break;

            if (headers.Count >= MaxHeaderCount)
                throw new InvalidDataException("Too many HTTP headers.");

            int colon = line.IndexOf(':');
            if (colon <= 0)
                continue;

            string name = line[..colon].Trim();
            string value = line[(colon + 1)..].Trim();
            headers.Add(new HttpHeader(name, value));
        }
    }

    internal static async Task CopyRequestBodyAsync(
        BufferedHttpStream source,
        HttpRequestHead head,
        Stream destination,
        CancellationToken ct)
    {
        if (head.IsChunked)
        {
            await CopyChunkedBodyAsync(source, destination, ct).ConfigureAwait(false);
            return;
        }

        if (head.TryGetContentLength(out long length) && length > 0)
        {
            await CopyExactBytesAsync(source, destination, length, ct).ConfigureAwait(false);
        }
    }

    internal static async Task<bool> CopyResponseBodyAsync(
        BufferedHttpStream source,
        HttpResponseHead head,
        string requestMethod,
        Stream destination,
        CancellationToken ct)
    {
        if (head.HasNoBody(requestMethod))
            return false;

        if (head.IsChunked)
        {
            await CopyChunkedBodyAsync(source, destination, ct).ConfigureAwait(false);
            return false;
        }

        if (head.TryGetContentLength(out long length))
        {
            if (length > 0)
                await CopyExactBytesAsync(source, destination, length, ct).ConfigureAwait(false);
            return false;
        }

        // Close-delimited body: copy until upstream EOF.
        byte[] buf = new byte[16384];
        while (true)
        {
            int n = await source.ReadAsync(buf, ct).ConfigureAwait(false);
            if (n == 0)
                break;
            await destination.WriteAsync(buf.AsMemory(0, n), ct).ConfigureAwait(false);
        }
        return true;
    }

    internal static async Task<(byte[] WireBody, byte[] TransferBody, bool WasCloseDelimited)> ReadResponseBodyBufferedAsync(
        BufferedHttpStream source,
        HttpResponseHead head,
        string requestMethod,
        CancellationToken ct)
    {
        if (head.HasNoBody(requestMethod))
            return (Array.Empty<byte>(), Array.Empty<byte>(), false);

        if (head.IsChunked)
        {
            using var wire = new MemoryStream();
            using var decoded = new MemoryStream();
            await ReadChunkedBodyBufferedAsync(source, wire, decoded, ct).ConfigureAwait(false);
            return (wire.ToArray(), decoded.ToArray(), false);
        }

        if (head.TryGetContentLength(out long length))
        {
            if (length <= 0)
                return (Array.Empty<byte>(), Array.Empty<byte>(), false);
            byte[] data = await ReadExactBytesAsync(source, length, ct).ConfigureAwait(false);
            return (data, data, false);
        }

        using var ms = new MemoryStream();
        byte[] buf = new byte[16384];
        while (true)
        {
            int n = await source.ReadAsync(buf, ct).ConfigureAwait(false);
            if (n == 0)
                break;
            ms.Write(buf, 0, n);
        }
        byte[] all = ms.ToArray();
        return (all, all, true);
    }

    internal static byte[] DecodeContentEncoding(byte[] payload, string? contentEncoding)
    {
        if (payload.Length == 0 || string.IsNullOrWhiteSpace(contentEncoding))
            return payload;

        string[] encodings = contentEncoding.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        byte[] current = payload;
        for (int i = encodings.Length - 1; i >= 0; i--)
        {
            string enc = encodings[i].ToLowerInvariant();
            if (enc == "identity" || enc.Length == 0)
                continue;
            if (enc == "gzip" || enc == "x-gzip")
                current = DecompressGzip(current);
            else if (enc == "deflate")
                current = DecompressDeflate(current);
            else if (enc == "br")
                current = DecompressBrotli(current);
            else if (enc == "zstd")
                current = DecompressZstd(current);
        }
        return current;
    }

    private static byte[] DecompressGzip(byte[] data)
    {
        using var input = new MemoryStream(data, writable: false);
        using var gz = new GZipStream(input, CompressionMode.Decompress);
        using var output = new MemoryStream();
        gz.CopyTo(output);
        return output.ToArray();
    }

    private static byte[] DecompressDeflate(byte[] data)
    {
        // HTTP "deflate" can be either zlib-wrapped (RFC 1950) or raw deflate (RFC 1951).
        bool looksLikeZlib = data.Length >= 2
            && (data[0] & 0x0F) == 8
            && (((data[0] << 8) | data[1]) % 31 == 0);

        if (looksLikeZlib)
        {
            try
            {
                using var input = new MemoryStream(data, writable: false);
                using var zlib = new ZLibStream(input, CompressionMode.Decompress);
                using var output = new MemoryStream();
                zlib.CopyTo(output);
                return output.ToArray();
            }
            catch (InvalidDataException)
            {
            }
        }

        using var rawInput = new MemoryStream(data, writable: false);
        using var raw = new DeflateStream(rawInput, CompressionMode.Decompress);
        using var rawOutput = new MemoryStream();
        raw.CopyTo(rawOutput);
        return rawOutput.ToArray();
    }

    private static byte[] DecompressBrotli(byte[] data)
    {
        using var input = new MemoryStream(data, writable: false);
        using var br = new BrotliStream(input, CompressionMode.Decompress);
        using var output = new MemoryStream();
        br.CopyTo(output);
        return output.ToArray();
    }

    private static byte[] DecompressZstd(byte[] data)
    {
        using var input = new MemoryStream(data, writable: false);
        using var zstd = new DecompressionStream(input);
        using var output = new MemoryStream();
        zstd.CopyTo(output);
        return output.ToArray();
    }

    private static async Task CopyExactBytesAsync(
        BufferedHttpStream source,
        Stream destination,
        long remaining,
        CancellationToken ct)
    {
        byte[] buf = new byte[16384];
        while (remaining > 0)
        {
            int toRead = (int)Math.Min(buf.Length, remaining);
            int n = await source.ReadAsync(buf.AsMemory(0, toRead), ct).ConfigureAwait(false);
            if (n == 0)
                throw new EndOfStreamException("Unexpected EOF while reading HTTP body.");
            await destination.WriteAsync(buf.AsMemory(0, n), ct).ConfigureAwait(false);
            remaining -= n;
        }
    }

    private static async Task<byte[]> ReadExactBytesAsync(
        BufferedHttpStream source,
        long length,
        CancellationToken ct)
    {
        byte[] result = new byte[length];
        int offset = 0;
        while (offset < result.Length)
        {
            int n = await source.ReadAsync(result.AsMemory(offset, result.Length - offset), ct).ConfigureAwait(false);
            if (n == 0)
                throw new EndOfStreamException("Unexpected EOF while reading buffered HTTP body.");
            offset += n;
        }
        return result;
    }

    private static async Task CopyChunkedBodyAsync(
        BufferedHttpStream source,
        Stream destination,
        CancellationToken ct)
    {
        while (true)
        {
            string? sizeLine = await source.ReadLineAsync(MaxHeaderLineBytes, ct).ConfigureAwait(false);
            if (sizeLine == null)
                throw new EndOfStreamException("Unexpected EOF in chunked body.");

            byte[] sizeLineBytes = Encoding.ASCII.GetBytes(sizeLine + "\r\n");
            await destination.WriteAsync(sizeLineBytes, ct).ConfigureAwait(false);

            long chunkSize = ParseChunkSize(sizeLine);
            if (chunkSize == 0)
            {
                while (true)
                {
                    string? trailer = await source.ReadLineAsync(MaxHeaderLineBytes, ct).ConfigureAwait(false);
                    if (trailer == null)
                        break;
                    await destination.WriteAsync(Encoding.ASCII.GetBytes(trailer + "\r\n"), ct).ConfigureAwait(false);
                    if (trailer.Length == 0)
                        break;
                }
                break;
            }

            await CopyExactBytesAsync(source, destination, chunkSize, ct).ConfigureAwait(false);
            string? crlf = await source.ReadLineAsync(MaxHeaderLineBytes, ct).ConfigureAwait(false);
            await destination.WriteAsync(Encoding.ASCII.GetBytes((crlf ?? string.Empty) + "\r\n"), ct).ConfigureAwait(false);
        }
    }

    private static async Task ReadChunkedBodyBufferedAsync(
        BufferedHttpStream source,
        MemoryStream wire,
        MemoryStream decoded,
        CancellationToken ct)
    {
        while (true)
        {
            string? sizeLine = await source.ReadLineAsync(MaxHeaderLineBytes, ct).ConfigureAwait(false);
            if (sizeLine == null)
                throw new EndOfStreamException("Unexpected EOF in chunked body.");

            wire.Write(Encoding.ASCII.GetBytes(sizeLine + "\r\n"));
            long chunkSize = ParseChunkSize(sizeLine);
            if (chunkSize == 0)
            {
                while (true)
                {
                    string? trailer = await source.ReadLineAsync(MaxHeaderLineBytes, ct).ConfigureAwait(false);
                    if (trailer == null)
                        break;
                    wire.Write(Encoding.ASCII.GetBytes(trailer + "\r\n"));
                    if (trailer.Length == 0)
                        break;
                }
                break;
            }

            byte[] chunkData = await ReadExactBytesAsync(source, chunkSize, ct).ConfigureAwait(false);
            wire.Write(chunkData);
            decoded.Write(chunkData);

            string? crlf = await source.ReadLineAsync(MaxHeaderLineBytes, ct).ConfigureAwait(false);
            wire.Write(Encoding.ASCII.GetBytes((crlf ?? string.Empty) + "\r\n"));
        }
    }

    private static long ParseChunkSize(string sizeLine)
    {
        int semi = sizeLine.IndexOf(';');
        string hex = (semi >= 0 ? sizeLine[..semi] : sizeLine).Trim();
        if (!long.TryParse(hex, NumberStyles.HexNumber, CultureInfo.InvariantCulture, out long size) || size < 0)
            throw new InvalidDataException("Invalid HTTP chunk size: " + sizeLine);
        return size;
    }

    internal static bool TryParseAuthority(string authority, int defaultPort, out string host, out int port)
    {
        host = string.Empty;
        port = defaultPort;
        string trimmed = (authority ?? string.Empty).Trim();
        if (trimmed.Length == 0)
            return false;

        if (trimmed.StartsWith("[", StringComparison.Ordinal))
        {
            int close = trimmed.IndexOf(']');
            if (close <= 1) return false;
            host = trimmed[1..close];
            if (close + 1 < trimmed.Length && trimmed[close + 1] == ':')
            {
                if (!int.TryParse(trimmed[(close + 2)..], out port) || port <= 0 || port > 65535)
                    return false;
            }
            return true;
        }

        int colon = trimmed.LastIndexOf(':');
        if (colon > 0 && trimmed.IndexOf(':') == colon)
        {
            host = trimmed[..colon].Trim();
            if (!int.TryParse(trimmed[(colon + 1)..], out port) || port <= 0 || port > 65535)
                return false;
            return host.Length > 0;
        }

        host = trimmed;
        return true;
    }
}
