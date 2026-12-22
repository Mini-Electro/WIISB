using System.Net;
using System.Net.Sockets;
using System.Text;
using WIISBROWSING.Core.Crawl;

namespace WIISBROWSING.App.Services;

/// <summary>
/// How the crawler reaches the web. It is deliberately not the browser: no cookies, no sign-in, no proxy, no referrer, and a plain
/// user agent that says who is asking. Every connection goes only to a public internet address — the address is looked up and
/// checked here, in the connect step, so a name that points into the user's own network (or is changed to do so between the check
/// and the connection) is refused.
/// </summary>
public sealed class HttpPageFetcher : IPageFetcher, IDisposable
{
    private const int MaxRedirects = 5;
    private static readonly TimeSpan RequestTimeout = TimeSpan.FromSeconds(20);

    /// <summary>What sites see in their logs. It names the browser and says where to read about it.</summary>
    public static string UserAgent =>
        $"WIISBROWSINGBot/{typeof(HttpPageFetcher).Assembly.GetName().Version?.ToString(3) ?? "0"} (+https://github.com/Mini-Electro/WIISB)";

    private readonly HttpClient _http;

    static HttpPageFetcher() => Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);   // windows-1252 and friends

    public HttpPageFetcher()
    {
        var handler = new SocketsHttpHandler
        {
            AllowAutoRedirect = false,           // every hop is checked by this class
            UseCookies = false,
            UseProxy = false,                    // the connect step below must see the real destination (the crawler pauses when a proxy is configured)
            AutomaticDecompression = DecompressionMethods.GZip | DecompressionMethods.Deflate | DecompressionMethods.Brotli,
            ConnectTimeout = TimeSpan.FromSeconds(8),
            PooledConnectionLifetime = TimeSpan.FromMinutes(2),
            PooledConnectionIdleTimeout = TimeSpan.FromSeconds(30),
            MaxConnectionsPerServer = 1,         // one request at a time to a site, always
            ConnectCallback = ConnectAsync,
        };
        _http = new HttpClient(handler, disposeHandler: true) { Timeout = Timeout.InfiniteTimeSpan };    // the time-out is per request, below
    }

    public void Dispose() => _http.Dispose();

    public async Task<FetchResult> FetchAsync(Uri url, FetchOptions options, CancellationToken ct)
    {
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(ct);
        timeout.CancelAfter(RequestTimeout);
        try
        {
            var current = url;
            for (int hop = 0; ; hop++)
            {
                using var request = new HttpRequestMessage(HttpMethod.Get, current);
                request.Headers.TryAddWithoutValidation("User-Agent", UserAgent);
                request.Headers.TryAddWithoutValidation("Accept", "text/html,application/xhtml+xml;q=0.9,text/plain;q=0.5,*/*;q=0.1");
                request.Headers.TryAddWithoutValidation("Accept-Language", "en;q=0.9,*;q=0.5");
                request.Headers.TryAddWithoutValidation("DNT", "1");
                if (!string.IsNullOrEmpty(options.IfNoneMatch)) request.Headers.TryAddWithoutValidation("If-None-Match", options.IfNoneMatch);
                if (!string.IsNullOrEmpty(options.IfModifiedSince)) request.Headers.TryAddWithoutValidation("If-Modified-Since", options.IfModifiedSince);

                using var response = await _http.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, timeout.Token).ConfigureAwait(false);
                int status = (int)response.StatusCode;

                if (status is 301 or 302 or 303 or 307 or 308)
                {
                    var location = response.Headers.Location;
                    var target = location is null ? null : (location.IsAbsoluteUri ? location : new Uri(current, location));
                    if (options.FollowRedirects && target is not null && hop < MaxRedirects
                        && (target.Scheme == Uri.UriSchemeHttp || target.Scheme == Uri.UriSchemeHttps))
                    {
                        current = target;
                        continue;
                    }
                    return Describe(response, status, null, target?.AbsoluteUri);
                }

                string? contentType = response.Content.Headers.ContentType?.ToString();
                bool wantBody = status == 200 || (status >= 200 && status < 300);
                if (wantBody && options.HtmlOnly && !LooksLikeHtml(contentType)) wantBody = false;     // never download a PDF or an image
                string? body = wantBody ? await ReadBodyAsync(response, options.MaxBytes, timeout.Token).ConfigureAwait(false) : null;
                return Describe(response, status, body, null);
            }
        }
        catch (OperationCanceledException) when (!ct.IsCancellationRequested)
        {
            return FetchResult.Failure("timed out");
        }
        catch (HttpRequestException ex)
        {
            return FetchResult.Failure(ex.InnerException is SocketException ? "connection failed" : ex.HttpRequestError.ToString());
        }
        catch (Exception ex) when (ex is IOException or InvalidOperationException or UriFormatException or NotSupportedException or TimeoutException or System.Security.Authentication.AuthenticationException)
        {
            return FetchResult.Failure(ex.GetType().Name);
        }
    }

    private static FetchResult Describe(HttpResponseMessage response, int status, string? body, string? location) => new()
    {
        Status = status,
        ContentType = response.Content.Headers.ContentType?.ToString(),
        Body = body,
        Location = location,
        ETag = response.Headers.ETag?.ToString(),
        LastModified = response.Content.Headers.LastModified?.ToString("R", System.Globalization.CultureInfo.InvariantCulture),
        XRobotsTag = response.Headers.TryGetValues("X-Robots-Tag", out var tags) ? string.Join(", ", tags) : null,
        RetryAfterMs = RetryAfter(response),
    };

    private static long? RetryAfter(HttpResponseMessage response)
    {
        var after = response.Headers.RetryAfter;
        if (after is null) return null;
        if (after.Delta is { } delta) return (long)Math.Clamp(delta.TotalMilliseconds, 0, 7L * 24 * 3600 * 1000);
        if (after.Date is { } date) return (long)Math.Clamp((date - DateTimeOffset.UtcNow).TotalMilliseconds, 0, 7L * 24 * 3600 * 1000);
        return null;
    }

    private static bool LooksLikeHtml(string? contentType) =>
        contentType is null || contentType.Contains("html", StringComparison.OrdinalIgnoreCase);

    // ---- body ---------------------------------------------------------------------------------------------------------------------

    private static async Task<string> ReadBodyAsync(HttpResponseMessage response, int maxBytes, CancellationToken ct)
    {
        using var stream = await response.Content.ReadAsStreamAsync(ct).ConfigureAwait(false);
        using var buffer = new MemoryStream();
        var chunk = new byte[16 * 1024];
        while (buffer.Length < maxBytes)
        {
            int read = await stream.ReadAsync(chunk.AsMemory(0, (int)Math.Min(chunk.Length, maxBytes - buffer.Length)), ct).ConfigureAwait(false);
            if (read <= 0) break;
            buffer.Write(chunk, 0, read);
        }
        return Decode(response.Content.Headers.ContentType?.CharSet, buffer.GetBuffer(), (int)buffer.Length);
    }

    private static string Decode(string? headerCharset, byte[] data, int length)
    {
        var bytes = new ReadOnlySpan<byte>(data, 0, length);
        return DetectEncoding(headerCharset, bytes).GetString(bytes);
    }

    /// <summary>The header's charset wins, then a byte-order mark, then a charset named in the first part of the page, then UTF-8.</summary>
    internal static Encoding DetectEncoding(string? headerCharset, ReadOnlySpan<byte> bytes)
    {
        var named = Named(headerCharset);
        if (named is not null) return named;
        if (bytes.Length >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) return Encoding.UTF8;
        if (bytes.Length >= 2 && bytes[0] == 0xFF && bytes[1] == 0xFE) return Encoding.Unicode;
        if (bytes.Length >= 2 && bytes[0] == 0xFE && bytes[1] == 0xFF) return Encoding.BigEndianUnicode;

        var head = Encoding.Latin1.GetString(bytes[..Math.Min(bytes.Length, 4096)]).ToLowerInvariant();
        int at = head.IndexOf("charset", StringComparison.Ordinal);
        while (at >= 0)
        {
            int i = at + "charset".Length;
            while (i < head.Length && (head[i] == ' ' || head[i] == '=' || head[i] == '"' || head[i] == '\'')) i++;
            int start = i;
            while (i < head.Length && (char.IsAsciiLetterOrDigit(head[i]) || head[i] is '-' or '_' or ':' or '.')) i++;
            if (i > start && Named(head[start..i]) is { } found) return found;
            at = head.IndexOf("charset", at + 1, StringComparison.Ordinal);
        }
        return new UTF8Encoding(false);
    }

    private static Encoding? Named(string? charset)
    {
        if (string.IsNullOrWhiteSpace(charset)) return null;
        try { return Encoding.GetEncoding(charset.Trim().Trim('"', '\'')); }
        catch (ArgumentException) { return null; }
    }

    // ---- connecting ---------------------------------------------------------------------------------------------------------------

    /// <summary>Looks the name up, throws away every address that isn't a public internet one, and connects to an address that passed.</summary>
    private static async ValueTask<Stream> ConnectAsync(SocketsHttpConnectionContext context, CancellationToken ct)
    {
        var host = context.DnsEndPoint.Host;
        IPAddress[] addresses = IPAddress.TryParse(host, out var literal)
            ? new[] { literal }
            : await Dns.GetHostAddressesAsync(host, ct).ConfigureAwait(false);

        var allowed = addresses.Where(IpGuard.IsPublic).ToArray();
        if (allowed.Length == 0) throw new HttpRequestException("That address is not on the public internet.");

        Exception? last = null;
        foreach (var address in allowed)
        {
            var socket = new Socket(address.AddressFamily, SocketType.Stream, ProtocolType.Tcp) { NoDelay = true };
            try
            {
                await socket.ConnectAsync(new IPEndPoint(address, context.DnsEndPoint.Port), ct).ConfigureAwait(false);
                return new NetworkStream(socket, ownsSocket: true);
            }
            catch (SocketException ex)
            {
                socket.Dispose();
                last = ex;
            }
            catch
            {
                socket.Dispose();
                throw;
            }
        }
        throw new HttpRequestException("Could not connect.", last);
    }
}
