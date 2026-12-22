using System.Net;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace WIISBROWSING.Core.Search;

/// <summary>A result from the web, already stripped of the provider's tracking redirect.</summary>
public sealed record WebHit(string Title, string Url, string Snippet);

/// <summary>A short encyclopedia answer shown beside the results.</summary>
public sealed record KnowledgeCard(string Title, string Description, string Extract, string Url, string? ThumbnailUrl, string Source);

/// <summary>
/// Reads the result pages of the web sources WIISB Search combines. These are public pages, not an API, so every parser is
/// defensive: a page it doesn't understand yields no results (the caller then says so) — it never throws and never invents a result.
/// </summary>
public static partial class WebParsers
{
    [GeneratedRegex(@"<li class=""b_algo""", RegexOptions.IgnoreCase)]
    private static partial Regex BingBlock();
    [GeneratedRegex(@"<h2[^>]*>\s*<a\b([^>]*)>(.*?)</a>", RegexOptions.IgnoreCase | RegexOptions.Singleline)]
    private static partial Regex BingTitle();
    [GeneratedRegex(@"\bhref=""([^""]+)""", RegexOptions.IgnoreCase)]
    private static partial Regex Href();
    [GeneratedRegex(@"<p\b[^>]*>(.*?)</p>", RegexOptions.IgnoreCase | RegexOptions.Singleline)]
    private static partial Regex Paragraph();
    [GeneratedRegex(@"<[^>]+>", RegexOptions.Singleline)]
    private static partial Regex Tags();
    [GeneratedRegex(@"\s+")]
    private static partial Regex Spaces();

    /// <summary>Bing's result page → results in Bing's order.</summary>
    public static List<WebHit> ParseBing(string? html)
    {
        var hits = new List<WebHit>();
        if (string.IsNullOrEmpty(html)) return hits;
        var starts = BingBlock().Matches(html).Select(m => m.Index).ToList();
        for (int i = 0; i < starts.Count && hits.Count < 15; i++)
        {
            int end = i + 1 < starts.Count ? starts[i + 1] : Math.Min(html.Length, starts[i] + 20000);
            var block = html[starts[i]..end];
            var t = BingTitle().Match(block);
            if (!t.Success) continue;
            var href = Href().Match(t.Groups[1].Value);
            if (!href.Success) continue;
            var url = UnwrapBingUrl(WebUtility.HtmlDecode(href.Groups[1].Value));
            if (url is null) continue;
            var title = Text(t.Groups[2].Value);
            if (title.Length == 0) continue;
            var snippet = "";
            var after = block[(t.Index + t.Length)..];
            var p = Paragraph().Match(after);
            if (p.Success) snippet = Text(p.Groups[1].Value);
            hits.Add(new WebHit(title, url, snippet));
        }
        return hits;
    }

    /// <summary>
    /// Bing wraps links as bing.com/ck/a?…&amp;u=a1&lt;base64url of the real address&gt;. This returns the real address
    /// (http/https only), or null for Bing's own pages and anything that isn't a web link.
    /// </summary>
    public static string? UnwrapBingUrl(string href)
    {
        if (!Uri.TryCreate(href, UriKind.Absolute, out var u) || (u.Scheme != Uri.UriSchemeHttp && u.Scheme != Uri.UriSchemeHttps)) return null;
        if (!u.Host.EndsWith("bing.com", StringComparison.OrdinalIgnoreCase)) return href;
        if (!u.AbsolutePath.StartsWith("/ck/a", StringComparison.OrdinalIgnoreCase)) return null;
        foreach (var pair in u.Query.TrimStart('?').Split('&'))
        {
            if (!pair.StartsWith("u=", StringComparison.Ordinal)) continue;
            var v = Uri.UnescapeDataString(pair[2..]);
            if (!v.StartsWith("a1", StringComparison.Ordinal)) return null;
            var b64 = v[2..].Replace('-', '+').Replace('_', '/');
            b64 = b64.PadRight(b64.Length + (4 - b64.Length % 4) % 4, '=');
            try
            {
                var real = Encoding.UTF8.GetString(Convert.FromBase64String(b64));
                return Uri.TryCreate(real, UriKind.Absolute, out var r) && (r.Scheme == Uri.UriSchemeHttp || r.Scheme == Uri.UriSchemeHttps) ? real : null;
            }
            catch (FormatException) { return null; }
        }
        return null;
    }

    /// <summary>Wikipedia's search API response → articles in relevance order. Highlight markup is removed.</summary>
    public static List<WebHit> ParseWikipediaSearch(string? json, string host = "en.wikipedia.org")
    {
        var hits = new List<WebHit>();
        try
        {
            using var doc = JsonDocument.Parse(json ?? "");
            if (!doc.RootElement.TryGetProperty("query", out var q) || !q.TryGetProperty("search", out var arr) || arr.ValueKind != JsonValueKind.Array) return hits;
            foreach (var e in arr.EnumerateArray())
            {
                var title = e.TryGetProperty("title", out var t) && t.ValueKind == JsonValueKind.String ? t.GetString() ?? "" : "";
                if (title.Length == 0) continue;
                var snippet = e.TryGetProperty("snippet", out var s) && s.ValueKind == JsonValueKind.String ? Text(s.GetString() ?? "") : "";
                hits.Add(new WebHit(title + " - Wikipedia", $"https://{host}/wiki/{Uri.EscapeDataString(title.Replace(' ', '_')).Replace("%3A", ":").Replace("%28", "(").Replace("%29", ")")}", snippet));
            }
        }
        catch (JsonException) { /* not JSON: no results */ }
        return hits;
    }

    /// <summary>Wikipedia's page-summary response → a card (null for disambiguation pages and missing articles).</summary>
    public static KnowledgeCard? ParseWikipediaSummary(string? json)
    {
        try
        {
            using var doc = JsonDocument.Parse(json ?? "");
            var r = doc.RootElement;
            if (r.ValueKind != JsonValueKind.Object) return null;
            string Str(JsonElement e, string name) => e.ValueKind == JsonValueKind.Object && e.TryGetProperty(name, out var v) && v.ValueKind == JsonValueKind.String ? v.GetString() ?? "" : "";
            if (Str(r, "type") != "standard") return null;
            var title = Str(r, "title");
            var extract = Str(r, "extract");
            if (title.Length == 0 || extract.Length == 0) return null;
            string url = "";
            if (r.TryGetProperty("content_urls", out var cu) && cu.TryGetProperty("desktop", out var d)) url = Str(d, "page");
            if (!Uri.TryCreate(url, UriKind.Absolute, out var uu) || uu.Scheme != Uri.UriSchemeHttps) return null;
            string? thumb = null;
            if (r.TryGetProperty("thumbnail", out var th) && Str(th, "source") is { Length: > 0 } src && Uri.TryCreate(src, UriKind.Absolute, out var su) && su.Scheme == Uri.UriSchemeHttps && su.Host.EndsWith("wikimedia.org", StringComparison.OrdinalIgnoreCase))
                thumb = src;
            return new KnowledgeCard(title, Str(r, "description"), extract.Length > 600 ? extract[..600].TrimEnd() + "…" : extract, url, thumb, "Wikipedia");
        }
        catch (JsonException) { return null; }
    }

    /// <summary>True when an article title is plausibly "what the user asked about" rather than a loose text match.</summary>
    public static bool IsGoodArticleMatch(string query, string title)
    {
        var q = PageIndex.Tokenize(query);
        if (q.Count == 0) return false;
        var t = PageIndex.Tokenize(title);
        var stop = new HashSet<string> { "the", "a", "an", "of", "in", "on", "and", "to", "is", "what", "who", "how", "for", "wiki", "wikipedia", "meaning", "definition", "about" };
        var qs = q.Where(x => !stop.Contains(x)).ToList();
        if (qs.Count == 0) return false;
        int hit = qs.Count(w => t.Any(x => x == w || (w.Length >= 4 && x.StartsWith(w, StringComparison.Ordinal))));
        if (qs.Count == 1) return hit == 1 && t.Count <= 4 + 3;        // a one-word query must name the article, not a long title containing it
        return hit == qs.Count || (hit >= 2 && hit * 10 >= qs.Count * 7);
    }

    /// <summary>HTML fragment → plain text (tags removed, entities decoded, whitespace collapsed).</summary>
    public static string Text(string html)
    {
        var s = WebUtility.HtmlDecode(Tags().Replace(html, ""));
        return Spaces().Replace(s, " ").Trim();
    }
}
