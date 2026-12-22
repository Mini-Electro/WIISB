using System.Collections.Concurrent;
using System.Globalization;
using System.IO;
using System.Net;
using System.Net.Http;
using System.Text;
using WIISBROWSING.Core.Search;
using WIISBROWSING.Core.Util;

namespace WIISBROWSING.App.Services;

/// <summary>What the web sources said about a query. <see cref="Notes"/> says, in plain words, which source failed and why.</summary>
public sealed record WebSearchResult(IReadOnlyList<WebHit> Bing, IReadOnlyList<WebHit> Wiki, IReadOnlyList<string> Notes);

/// <summary>
/// The web half of WIISB Search. The query (and nothing else — no cookies, no account, no local data) goes to two public sources:
/// Bing's result page and Wikipedia. The pages are parsed here, so what reaches the results page is only titles, addresses and
/// snippets: no ads, no tracking redirects, no scripts.
/// </summary>
public static class SearchService
{
    private const int MaxPage = 1_500_000;
    private static readonly TimeSpan Ttl = TimeSpan.FromMinutes(10);
    private static readonly ConcurrentDictionary<string, (DateTime At, WebSearchResult Result)> Cache = new();

    private static readonly HttpClient Http = new(new SocketsHttpHandler
    {
        AutomaticDecompression = DecompressionMethods.GZip | DecompressionMethods.Deflate | DecompressionMethods.Brotli,
        UseCookies = false,
        AllowAutoRedirect = true,
        MaxAutomaticRedirections = 3,
        ConnectTimeout = TimeSpan.FromSeconds(5),
    }) { Timeout = TimeSpan.FromSeconds(7) };

    private const string BrowserUa = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/130.0.0.0 Safari/537.36";
    private static string WikiUa => $"WIISBROWSING/{typeof(SearchService).Assembly.GetName().Version?.ToString(3)} (https://github.com/Mini-Electro/WIISB; desktop browser)";

    /// <summary>The language WIISB Search asks the web sources for: the Windows display language, falling back to English.</summary>
    private static string Lang
    {
        get
        {
            var l = CultureInfo.CurrentUICulture.TwoLetterISOLanguageName.ToLowerInvariant();
            return l.Length == 2 && l.All(char.IsAsciiLetterLower) ? l : "en";
        }
    }

    public static async Task<WebSearchResult> SearchAsync(string query, CancellationToken ct = default)
    {
        query = query.Trim();
        if (query.Length == 0 || query.Length > 300) return new WebSearchResult(Array.Empty<WebHit>(), Array.Empty<WebHit>(), Array.Empty<string>());
        var key = query.ToLowerInvariant();
        if (Cache.TryGetValue(key, out var hit) && DateTime.UtcNow - hit.At < Ttl) return hit.Result;

        var notes = new List<string>();
        var bingTask = FetchBingAsync(query, notes, ct);
        var wikiTask = FetchWikiAsync(query, notes, ct);
        await Task.WhenAll(bingTask, wikiTask);
        var result = new WebSearchResult(bingTask.Result, wikiTask.Result, notes);

        // Only successes are remembered: a failure (offline, blocked) should be retried on the next search.
        if (notes.Count == 0)
        {
            if (Cache.Count > 60) foreach (var k in Cache.Where(kv => DateTime.UtcNow - kv.Value.At > Ttl).Select(kv => kv.Key).ToList()) Cache.TryRemove(k, out _);
            Cache[key] = (DateTime.UtcNow, result);
        }
        return result;
    }

    private static async Task<List<WebHit>> FetchBingAsync(string query, List<string> notes, CancellationToken ct)
    {
        try
        {
            var lang = CultureInfo.CurrentUICulture.Name;
            using var req = new HttpRequestMessage(HttpMethod.Get, "https://www.bing.com/search?q=" + Uri.EscapeDataString(query) + "&setlang=" + Uri.EscapeDataString(lang));
            req.Headers.TryAddWithoutValidation("User-Agent", BrowserUa);
            req.Headers.TryAddWithoutValidation("Accept", "text/html,application/xhtml+xml");
            req.Headers.TryAddWithoutValidation("Accept-Language", lang + ",en;q=0.8");
            using var resp = await Http.SendAsync(req, HttpCompletionOption.ResponseHeadersRead, ct);
            if (!resp.IsSuccessStatusCode) { Note(notes, $"Bing answered {(int)resp.StatusCode}."); return new(); }
            var html = await ReadCappedAsync(resp, ct);
            var hits = WebParsers.ParseBing(html);
            if (hits.Count == 0) Note(notes, "Bing returned a page with no results WIISB Search could read (it may be limiting automated requests).");
            return hits;
        }
        catch (Exception ex) when (ex is HttpRequestException or TaskCanceledException or IOException or OperationCanceledException)
        {
            if (!ct.IsCancellationRequested) Note(notes, "Bing could not be reached.");
            AppLog.Warn("search: bing: " + ex.Message);
            return new();
        }
    }

    private static async Task<List<WebHit>> FetchWikiAsync(string query, List<string> notes, CancellationToken ct)
    {
        try
        {
            var lang = Lang;
            var json = await GetTextAsync($"https://{lang}.wikipedia.org/w/api.php?action=query&list=search&srsearch={Uri.EscapeDataString(query)}&format=json&srlimit=4&srprop=snippet&utf8=1", WikiUa, ct);
            return WebParsers.ParseWikipediaSearch(json, $"{lang}.wikipedia.org");
        }
        catch (Exception ex) when (ex is HttpRequestException or TaskCanceledException or IOException or OperationCanceledException)
        {
            // Wikipedia is a bonus source; a failure here is only worth a note when the whole search is otherwise empty.
            AppLog.Warn("search: wikipedia: " + ex.Message);
            return new List<WebHit>();
        }
    }

    /// <summary>The Wikipedia summary (and picture) for a search that names an article, or nothing.</summary>
    public static async Task<(KnowledgeCard? Card, string? Image)> CardAsync(string query, CancellationToken ct = default)
    {
        try
        {
            var web = await SearchAsync(query, ct);
            var top = web.Wiki.FirstOrDefault();
            if (top is null || !WebParsers.IsGoodArticleMatch(query.Trim(), top.Title.Replace(" - Wikipedia", ""))) return (null, null);
            var title = top.Title.Replace(" - Wikipedia", "").Replace(' ', '_');
            var card = WebParsers.ParseWikipediaSummary(await GetTextAsync($"https://{Lang}.wikipedia.org/api/rest_v1/page/summary/{Uri.EscapeDataString(title)}", WikiUa, ct));
            return (card, card?.ThumbnailUrl is { } thumb ? await FetchImageAsync(thumb, ct) : null);
        }
        catch (Exception ex) when (ex is HttpRequestException or TaskCanceledException or IOException or OperationCanceledException)
        {
            AppLog.Warn("search: card: " + ex.Message);
            return (null, null);
        }
    }

    private static async Task<string> GetTextAsync(string url, string ua, CancellationToken ct)
    {
        using var req = new HttpRequestMessage(HttpMethod.Get, url);
        req.Headers.TryAddWithoutValidation("User-Agent", ua);
        req.Headers.TryAddWithoutValidation("Accept", "application/json");
        using var resp = await Http.SendAsync(req, HttpCompletionOption.ResponseHeadersRead, ct);
        if (!resp.IsSuccessStatusCode) throw new HttpRequestException($"HTTP {(int)resp.StatusCode}");
        return await ReadCappedAsync(resp, ct);
    }

    /// <summary>A small picture as a data: address, so the results page (which may only load its own files) can show it.</summary>
    private static async Task<string?> FetchImageAsync(string url, CancellationToken ct)
    {
        try
        {
            using var req = new HttpRequestMessage(HttpMethod.Get, url);
            req.Headers.TryAddWithoutValidation("User-Agent", WikiUa);
            using var resp = await Http.SendAsync(req, HttpCompletionOption.ResponseHeadersRead, ct);
            var type = resp.Content.Headers.ContentType?.MediaType ?? "";
            if (!resp.IsSuccessStatusCode || type is not ("image/jpeg" or "image/png" or "image/webp")) return null;
            if (resp.Content.Headers.ContentLength is > 400_000) return null;
            using var ms = new MemoryStream();
            await using var s = await resp.Content.ReadAsStreamAsync(ct);
            var buf = new byte[16384];
            int n;
            while ((n = await s.ReadAsync(buf, ct)) > 0)
            {
                ms.Write(buf, 0, n);
                if (ms.Length > 400_000) return null;
            }
            return $"data:{type};base64," + Convert.ToBase64String(ms.ToArray());
        }
        catch (Exception ex) when (ex is HttpRequestException or TaskCanceledException or IOException) { return null; }
    }

    private static async Task<string> ReadCappedAsync(HttpResponseMessage resp, CancellationToken ct)
    {
        await using var s = await resp.Content.ReadAsStreamAsync(ct);
        using var ms = new MemoryStream();
        var buf = new byte[32768];
        int n;
        while ((n = await s.ReadAsync(buf, ct)) > 0)
        {
            ms.Write(buf, 0, n);
            if (ms.Length > MaxPage) break;
        }
        return Encoding.UTF8.GetString(ms.ToArray());
    }

    private static void Note(List<string> notes, string text) { lock (notes) notes.Add(text); }
}
