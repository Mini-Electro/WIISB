namespace WIISBROWSING.Core.Search;

public static class ResultSource
{
    public const string Index = "index";
    public const string Bookmark = "bookmark";
    public const string History = "history";
    public const string Tab = "tab";
    public const string Web = "web";
    public const string Wiki = "wiki";
    /// <summary>The browser's own web index, filled by its crawler.</summary>
    public const string Crawl = "crawl";
}

/// <summary>One candidate before ranking: where it came from and its rank within that source (0 = best).</summary>
public sealed record Candidate(string Source, int Rank, string Url, string Title, string Snippet = "", int Visits = 0);

/// <summary>A ranked result. <see cref="Sources"/> lists every source that returned it (a bookmark you also visited and found on the web has three).</summary>
public sealed record RankedResult(string Url, string Title, string Snippet, string Host, IReadOnlyList<string> Sources, double Score, int Visits);

/// <summary>
/// WIISB Search's ranking: reciprocal-rank fusion across sources (your bookmarks and indexed pages count for more than an
/// anonymous web result), a boost for titles that contain the query words and for pages you visit often, duplicates merged
/// by normalised address, and no single site allowed to fill the top of the page.
/// </summary>
public static class ResultRanker
{
    private const double K = 30;
    private static readonly Dictionary<string, double> Weight = new()
    {
        [ResultSource.Bookmark] = 1.5, [ResultSource.Index] = 1.3, [ResultSource.Tab] = 1.0, [ResultSource.Web] = 1.0, [ResultSource.Crawl] = 1.0, [ResultSource.Wiki] = 0.9, [ResultSource.History] = 0.7,
    };

    private static readonly HashSet<string> TrackingParams = new(StringComparer.OrdinalIgnoreCase)
        { "fbclid", "gclid", "msclkid", "mc_cid", "mc_eid", "igshid", "ref_src", "yclid", "_ga" };

    /// <summary>The key two addresses share when they are the same page: no scheme, "www.", fragment, tracking parameters or trailing slash.</summary>
    public static string NormalizeUrl(string url)
    {
        if (!Uri.TryCreate(url, UriKind.Absolute, out var u)) return url.Trim().ToLowerInvariant();
        var host = u.Host.ToLowerInvariant();
        if (host.StartsWith("www.", StringComparison.Ordinal)) host = host[4..];
        var path = u.AbsolutePath.TrimEnd('/');
        var query = string.Join("&", u.Query.TrimStart('?').Split('&', StringSplitOptions.RemoveEmptyEntries)
            .Where(p =>
            {
                var name = p.Split('=')[0];
                return !name.StartsWith("utm_", StringComparison.OrdinalIgnoreCase) && !TrackingParams.Contains(name);
            }).OrderBy(p => p, StringComparer.Ordinal));
        return host + (u.IsDefaultPort ? "" : ":" + u.Port) + path + (query.Length > 0 ? "?" + query : "");
    }

    public static IReadOnlyList<RankedResult> Rank(string query, IEnumerable<Candidate> candidates, int maxPerHost = 3, int limit = 50)
    {
        var words = PageIndex.Tokenize(query);
        var merged = new Dictionary<string, Acc>();
        foreach (var c in candidates)
        {
            if (string.IsNullOrWhiteSpace(c.Url)) continue;
            var key = NormalizeUrl(c.Url);
            if (!merged.TryGetValue(key, out var a)) merged[key] = a = new Acc { Url = c.Url };
            a.Score += Weight.GetValueOrDefault(c.Source, 1.0) / (K + c.Rank);
            if (!a.Sources.Contains(c.Source)) a.Sources.Add(c.Source);
            // Prefer the longest title and snippet any source offered; prefer an https address.
            if (c.Title.Length > a.Title.Length) a.Title = c.Title;
            if (c.Snippet.Length > a.Snippet.Length) a.Snippet = c.Snippet;
            if (c.Url.StartsWith("https://", StringComparison.OrdinalIgnoreCase) && !a.Url.StartsWith("https://", StringComparison.OrdinalIgnoreCase)) a.Url = c.Url;
            a.Visits = Math.Max(a.Visits, c.Visits);
        }

        var scored = new List<RankedResult>();
        foreach (var (_, a) in merged)
        {
            var title = a.Title.ToLowerInvariant();
            var host = Uri.TryCreate(a.Url, UriKind.Absolute, out var u) ? u.Host : "";
            int inTitle = words.Count(w => title.Contains(w, StringComparison.Ordinal) || host.Contains(w, StringComparison.Ordinal));
            double score = a.Score
                + (words.Count == 0 ? 0 : 0.012 * inTitle / words.Count)
                + 0.002 * Math.Log10(1 + a.Visits)
                + 0.004 * (a.Sources.Count - 1);              // several independent sources agreeing is a good sign
            scored.Add(new RankedResult(a.Url, a.Title.Length > 0 ? a.Title : a.Url, a.Snippet, host, a.Sources, score, a.Visits));
        }
        var ordered = scored.OrderByDescending(r => r.Score).ThenBy(r => r.Url, StringComparer.Ordinal).ToList();

        // Diversity: the first page of results shows at most maxPerHost per site; extras slide down behind the rest.
        var main = new List<RankedResult>();
        var later = new List<RankedResult>();
        var perHost = new Dictionary<string, int>();
        foreach (var r in ordered)
        {
            var site = Urls.UrlClassifier.RegistrableDomain(r.Host);
            perHost[site] = perHost.GetValueOrDefault(site) + 1;
            (perHost[site] <= maxPerHost ? main : later).Add(r);
        }
        main.AddRange(later);
        return main.Take(limit).ToList();
    }

    private sealed class Acc
    {
        public string Url = "";
        public string Title = "";
        public string Snippet = "";
        public double Score;
        public int Visits;
        public List<string> Sources = new();
    }
}
