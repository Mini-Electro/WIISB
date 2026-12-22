using WIISBROWSING.Core.Search;

namespace WIISBROWSING.Core.Crawl;

/// <summary>Where a crawl starts. Everything here only adds addresses to the queue; nothing is fetched until the crawler's turn.</summary>
public static class CrawlSeeds
{
    /// <summary>A site the user typed in: first in line.</summary>
    public const double UserPriority = 100;
    /// <summary>The home page of a bookmarked or much-visited site.</summary>
    public const double ProfilePriority = 20;
    /// <summary>A link on a page the user opened.</summary>
    public const double VisitPriority = 8;
    public const int MaxLinksPerVisit = 60;

    /// <summary>"example.com", "www.example.com/docs" or a full address → the front page of that site; false when it isn't a public web site.</summary>
    public static bool TryParseSite(string? input, out string root)
    {
        root = "";
        var text = (input ?? "").Trim();
        if (text.Length == 0 || text.Length > 300 || text.Any(c => char.IsWhiteSpace(c) || char.IsControl(c))) return false;
        if (!text.Contains("://", StringComparison.Ordinal)) text = "https://" + text;
        var front = CrawlUrl.RootOf(text);
        return front.Length > 0 && CrawlUrl.TryPrepare(front, null, out root);
    }

    /// <summary>
    /// Queues the home page of each site the given addresses belong to (never the addresses themselves: a bookmark or a visited page
    /// may be a private link, but a site's front page is public). Addresses that can't be crawled are ignored. Returns how many sites were new.
    /// Sites the user chose (typed in, bookmarked) use the default <see cref="CrawlOrigin.Seed"/>; sites taken from browsing history pass
    /// <see cref="CrawlOrigin.Visit"/>, so that clearing history also drops them from the queue.
    /// </summary>
    public static int AddSites(WebIndex index, IEnumerable<string> addresses, double priority, int origin = CrawlOrigin.Seed)
    {
        var roots = new List<string>();
        var seen = new HashSet<string>(StringComparer.Ordinal);
        foreach (var address in addresses)
        {
            var root = CrawlUrl.RootOf(address);
            if (root.Length == 0 || !CrawlUrl.TryPrepare(root, null, out var prepared)) continue;
            if (seen.Add(prepared)) roots.Add(prepared);
        }
        return index.Enqueue(roots, 0, priority, origin, null);
    }

    /// <summary>
    /// Queues the links of a page the user has just read, so the crawl grows in the direction of their interests. The page itself must be
    /// one that would be indexed (never webmail, sign-in or payment pages), and its own address is not queued. Returns how many links were new.
    /// </summary>
    public static int FromVisit(WebIndex index, string pageUrl, IEnumerable<string> links)
    {
        if (!PageIndex.IsIndexable(pageUrl)) return 0;
        var fromHost = CrawlUrl.HostOf(pageUrl);
        if (fromHost.Length == 0) return 0;
        var found = new List<string>();
        var seen = new HashSet<string>(StringComparer.Ordinal);
        foreach (var link in links)
        {
            if (!CrawlUrl.TryPrepare(link, null, out var url)) continue;
            if (seen.Add(url)) found.Add(url);
            if (found.Count >= MaxLinksPerVisit) break;
        }
        return index.Enqueue(found, 1, VisitPriority, CrawlOrigin.Visit, fromHost);
    }
}
