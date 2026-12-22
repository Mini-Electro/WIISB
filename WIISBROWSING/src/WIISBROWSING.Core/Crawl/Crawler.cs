using System.Security.Cryptography;
using System.Text;
using WIISBROWSING.Core.Urls;

namespace WIISBROWSING.Core.Crawl;

public enum StepOutcome
{
    /// <summary>Nothing is waiting to be fetched.</summary>
    Idle,
    /// <summary>Pages are waiting but every site is in its polite pause; try again in <see cref="Crawler.WaitMs"/>.</summary>
    Waiting,
    /// <summary>A page was fetched and kept (or confirmed unchanged).</summary>
    Fetched,
    /// <summary>A site's robots.txt was read; its first page comes on the next step.</summary>
    RobotsFetched,
    /// <summary>An address was looked at and deliberately not kept (robots.txt, not HTML, noindex, thin, duplicate, redirect, gone).</summary>
    Skipped,
    /// <summary>The fetch failed; it will be retried later or given up on.</summary>
    Failed,
    /// <summary>A site asked for time or couldn't be reached; it is left alone for a while.</summary>
    Backoff,
    /// <summary>The index holds as many pages as the user allowed.</summary>
    LimitReached,
}

public sealed record CrawlOptions
{
    public int MaxPages { get; init; } = 10_000;
    public int MaxPagesPerHost { get; init; } = 150;
    /// <summary>How many links away from a page the user opened or a site the user bookmarked the crawler may wander.</summary>
    public int MaxDepth { get; init; } = 3;
    public int MaxBodyChars { get; init; } = 12_000;
    public int MaxLinksPerPage { get; init; } = 100;
    public int MaxFetchBytes { get; init; } = 1_000_000;
    /// <summary>The shortest pause between two requests to the same site (robots.txt may ask for longer, up to 30 s).</summary>
    public int MinHostDelayMs { get; init; } = 4_000;
    public int MaxFails { get; init; } = 3;
    public int MinWords { get; init; } = 25;
    public TimeSpan RecrawlAfter { get; init; } = TimeSpan.FromDays(21);
    /// <summary>The name websites see and robots.txt can address.</summary>
    public string AgentToken { get; init; } = "WIISBROWSINGBot";
}

/// <summary>
/// The crawler: one polite step at a time. A step picks the most useful queued address of a site that isn't resting, reads that
/// site's robots.txt first, fetches the page, keeps its text in the <see cref="WebIndex"/> and queues its links. It never fetches
/// what robots.txt forbids, never contacts a site more often than that site's pause allows, and treats every page as untrusted
/// text. Everything outside the program (network, clock) is injected so the whole thing is tested without a network.
/// </summary>
public sealed class Crawler
{
    private const long RobotsTtlMs = 24L * 3600 * 1000;

    private readonly WebIndex _index;
    private readonly IPageFetcher _fetcher;
    private readonly Func<long> _clock;
    private readonly Dictionary<string, long> _hostReady = new(StringComparer.Ordinal);
    private readonly Dictionary<string, (RobotsTxt Robots, long At)> _robotsCache = new(StringComparer.Ordinal);

    public CrawlOptions Options { get; set; }
    /// <summary>The site the last request went to (never logged; shown only in the browser's own status line).</summary>
    public string LastHost { get; private set; } = "";
    public long LastAt { get; private set; }
    /// <summary>After <see cref="StepOutcome.Waiting"/>: how long until a site is ready again.</summary>
    public long WaitMs { get; private set; }

    public Crawler(WebIndex index, IPageFetcher fetcher, CrawlOptions? options = null, Func<long>? clock = null)
    {
        _index = index; _fetcher = fetcher; Options = options ?? new CrawlOptions(); _clock = clock ?? WebIndex.NowMs;
    }

    public async Task<StepOutcome> StepAsync(CancellationToken ct)
    {
        ct.ThrowIfCancellationRequested();
        var opt = Options;
        long now = _clock();
        bool full = _index.PageCount() >= opt.MaxPages;

        foreach (var stale in _hostReady.Where(kv => kv.Value < now - 600_000).Select(kv => kv.Key).ToList()) _hostReady.Remove(stale);
        if (_robotsCache.Count > 2000) _robotsCache.Clear();
        var cooling = _hostReady.Where(kv => kv.Value > now).Select(kv => kv.Key).ToList();

        var row = _index.PickNext(now, cooling, opt.MaxPagesPerHost, recrawlOnly: full);
        if (row is null)
        {
            // Something is due (a new page or a re-check) but its site is resting: wait for it rather than call the crawl finished.
            if (cooling.Count > 0 && _index.PickNext(now, Array.Empty<string>(), opt.MaxPagesPerHost, recrawlOnly: full) is not null)
            {
                WaitMs = Math.Max(100, _hostReady.Where(kv => kv.Value > now).Min(kv => kv.Value) - now);
                return StepOutcome.Waiting;
            }
            return full ? StepOutcome.LimitReached : StepOutcome.Idle;
        }
        if (!Uri.TryCreate(row.Url, UriKind.Absolute, out var uri))
        {
            _index.MarkState(row.Id, CrawlState.Failed);
            return StepOutcome.Failed;
        }

        var robots = LoadRobots(row.Host, now);
        if (robots is null) return await FetchRobotsAsync(uri, row, ct);

        if (!robots.IsAllowed(uri.PathAndQuery))
        {
            RemoveIfIndexed(row);
            _index.MarkState(row.Id, CrawlState.Blocked);
            return StepOutcome.Skipped;
        }

        var res = await _fetcher.FetchAsync(uri, new FetchOptions
        {
            FollowRedirects = false,
            MaxBytes = opt.MaxFetchBytes,
            HtmlOnly = true,
            IfNoneMatch = string.IsNullOrEmpty(row.ETag) ? null : row.ETag,
            IfModifiedSince = string.IsNullOrEmpty(row.LastModified) ? null : row.LastModified,
        }, ct);
        long done = _clock();
        _hostReady[row.Host] = done + DelayFor(robots);
        LastHost = row.Host;
        LastAt = done;
        return Handle(row, uri, res, done);
    }

    // ---------------------------------------------------------------------------------------------------------------------------
    // robots.txt
    // ---------------------------------------------------------------------------------------------------------------------------

    private RobotsTxt? LoadRobots(string host, long now)
    {
        if (_robotsCache.TryGetValue(host, out var cached) && now - cached.At < RobotsTtlMs) return cached.Robots;
        var stored = _index.GetRobots(host);
        if (stored is { } s && now - s.At < RobotsTtlMs)
        {
            var parsed = RobotsTxt.Parse(s.Text, Options.AgentToken);
            _robotsCache[host] = (parsed, s.At);
            return parsed;
        }
        return null;
    }

    private async Task<StepOutcome> FetchRobotsAsync(Uri pageUri, CrawlRow row, CancellationToken ct)
    {
        var robotsUri = new Uri(pageUri.GetLeftPart(UriPartial.Authority) + "/robots.txt");
        var res = await _fetcher.FetchAsync(robotsUri, new FetchOptions { FollowRedirects = true, MaxBytes = 512 * 1024, HtmlOnly = false }, ct);
        long now = _clock();
        LastHost = row.Host;
        LastAt = now;
        int s = res.Status;
        if (s == 0 || s == 429 || s >= 500)
        {
            // The site is struggling, refusing us or unreachable. The rules can't be read, so the site is left alone for a while
            // (an address that keeps hitting this eventually gives up, so a dead site doesn't stay in the queue forever).
            long wait = s == 429 ? Math.Clamp(res.RetryAfterMs ?? 3_600_000, 60_000, 21_600_000) : 3_600_000;
            _index.BlockHost(row.Host, now + wait);
            _hostReady[row.Host] = now + Options.MinHostDelayMs;
            if (s != 429) Fail(row, now, s);
            return StepOutcome.Backoff;
        }
        string text = s >= 200 && s < 300 ? res.Body ?? "" : "";       // a missing robots.txt (404) or any other answer means "no rules"
        var robots = RobotsTxt.Parse(text, Options.AgentToken);
        _index.SaveRobots(row.Host, text, now);
        _robotsCache[row.Host] = (robots, now);
        _hostReady[row.Host] = now + DelayFor(robots);
        return StepOutcome.RobotsFetched;
    }

    private int DelayFor(RobotsTxt robots) => Math.Max(Options.MinHostDelayMs, Math.Min(robots.CrawlDelayMs ?? 0, 30_000));

    // ---------------------------------------------------------------------------------------------------------------------------
    // What a response means
    // ---------------------------------------------------------------------------------------------------------------------------

    private StepOutcome Handle(CrawlRow row, Uri uri, FetchResult res, long now)
    {
        var opt = Options;
        int s = res.Status;
        long recrawlAt = now + (long)opt.RecrawlAfter.TotalMilliseconds;

        if (s == 0) return Fail(row, now, 0);
        if (s == 429 || s == 503)
        {
            _index.BlockHost(row.Host, now + Math.Clamp(res.RetryAfterMs ?? 1_800_000, 60_000, 21_600_000));
            return StepOutcome.Backoff;
        }
        if (s is 301 or 302 or 303 or 307 or 308) return HandleRedirect(row, uri, res, now);
        if (s == 304)
        {
            _index.Touch(row.Id, now, recrawlAt, s);
            return StepOutcome.Fetched;
        }
        if (s == 404 || s == 410)
        {
            RemoveIfIndexed(row);
            _index.MarkState(row.Id, CrawlState.Gone, s);
            return StepOutcome.Skipped;
        }
        if (s >= 500) return Fail(row, now, s);
        if (s < 200 || s >= 300)
        {
            RemoveIfIndexed(row);
            _index.MarkState(row.Id, CrawlState.Failed, s);
            return StepOutcome.Failed;
        }

        if (!IsHtml(res.ContentType))
        {
            RemoveIfIndexed(row);
            _index.MarkState(row.Id, CrawlState.Skipped, s);
            return StepOutcome.Skipped;
        }

        var page = HtmlExtractor.Extract(res.Body, uri);
        var (headerNoIndex, headerNoFollow) = ReadRobotsHeader(res.XRobotsTag, opt.AgentToken);
        bool noIndex = page.NoIndex || headerNoIndex;
        bool noFollow = page.NoFollow || headerNoFollow;

        bool store = !noIndex;
        // A page that names another address on the same site as its canonical one is a duplicate of that address.
        if (store && page.Canonical is { } canon && CrawlUrl.TryPrepare(canon, uri, out var canonUrl)
            && CrawlUrl.Key(canonUrl) != CrawlUrl.Key(row.Url) && SameSite(canonUrl, row.Url))
        {
            store = false;
            _index.Enqueue(new[] { canonUrl }, row.Depth, PriorityFor(row.Depth), CrawlOrigin.Crawl, null);
        }

        var text = page.Text.Length > opt.MaxBodyChars ? page.Text[..opt.MaxBodyChars] : page.Text;
        var body = page.Description.Length > 0 ? page.Description + " " + text : text;
        string hash = Hash(page.Title + "\n" + (text.Length > 3000 ? text[..3000] : text));
        bool isNewPage = row.State != CrawlState.Fetched;
        if (store && CountWords(body) < opt.MinWords) store = false;                                         // thin: a menu, a redirect stub, an error page
        if (store && _index.IsDuplicate(hash, row.Id)) store = false;                                         // the same text under another address
        if (store && isNewPage && _index.HostPages(row.Host) >= opt.MaxPagesPerHost) store = false;           // keep the index varied
        if (store && isNewPage && _index.PageCount() >= opt.MaxPages) store = false;

        if (store)
        {
            var title = page.Title.Length > 0 ? page.Title : row.Host + uri.AbsolutePath;
            _index.StorePage(new PageToStore(row.Id, title, row.Host, body, page.Lang, hash, s, res.ETag ?? "", res.LastModified ?? "", now, recrawlAt));
        }
        else
        {
            RemoveIfIndexed(row);
            _index.MarkState(row.Id, CrawlState.Skipped, s);
        }

        if (!noFollow) Discover(row, page.Links);
        return store ? StepOutcome.Fetched : StepOutcome.Skipped;
    }

    private StepOutcome HandleRedirect(CrawlRow row, Uri uri, FetchResult res, long now)
    {
        if (res.Location is { } loc && CrawlUrl.TryPrepare(loc, uri, out var target))
        {
            if (CrawlUrl.Key(target) == CrawlUrl.Key(row.Url))
            {
                // The same page under another spelling (http→https, www, trailing slash): fetch that spelling next time.
                // A redirect loop between two spellings counts as a failure each round, so it ends.
                int fails = row.Fails + 1;
                if (fails >= Options.MaxFails)
                {
                    RemoveIfIndexed(row);
                    _index.MarkState(row.Id, CrawlState.Failed, res.Status);
                }
                else _index.Retarget(row.Id, target, fails);
                return StepOutcome.Skipped;
            }
            _index.Enqueue(new[] { target }, row.Depth, PriorityFor(row.Depth), CrawlOrigin.Crawl, null);
        }
        RemoveIfIndexed(row);
        _index.MarkState(row.Id, CrawlState.Skipped, res.Status);
        return StepOutcome.Skipped;
    }

    private StepOutcome Fail(CrawlRow row, long now, int status)
    {
        int fails = row.Fails + 1;
        bool giveUp = fails >= Options.MaxFails;
        long retryAt = giveUp && row.State == CrawlState.Fetched
            ? now + (long)Options.RecrawlAfter.TotalMilliseconds
            : now + (long)TimeSpan.FromHours(Math.Pow(6, fails - 1)).TotalMilliseconds;     // 1 h, 6 h, 36 h
        _index.RecordFailure(row, status, fails, retryAt, giveUp);
        return StepOutcome.Failed;
    }

    private void Discover(CrawlRow row, IReadOnlyList<ExtractedLink> links)
    {
        var opt = Options;
        var found = new List<string>();
        var seen = new HashSet<string>(StringComparer.Ordinal);
        foreach (var link in links)
        {
            if (link.NoFollow) continue;
            if (!CrawlUrl.TryPrepare(link.Url, null, out var url)) continue;
            if (seen.Add(url)) found.Add(url);
            if (found.Count >= opt.MaxLinksPerPage) break;
        }
        if (found.Count == 0) return;
        if (row.Depth + 1 <= opt.MaxDepth) _index.Enqueue(found, row.Depth + 1, PriorityFor(row.Depth + 1), CrawlOrigin.Crawl, row.Host);
        else _index.AddInlinks(found, row.Host);       // past the depth limit a link is only a vote for a page we already know
    }

    private void RemoveIfIndexed(CrawlRow row)
    {
        if (row.State == CrawlState.Fetched) _index.RemovePage(row.Id);
    }

    // ---------------------------------------------------------------------------------------------------------------------------
    // Helpers
    // ---------------------------------------------------------------------------------------------------------------------------

    public static double PriorityFor(int depth) => 10.0 - 2.0 * depth;

    internal static bool IsHtml(string? contentType) =>
        contentType is null || contentType.Contains("html", StringComparison.OrdinalIgnoreCase);

    private static bool SameSite(string a, string b) =>
        string.Equals(UrlClassifier.RegistrableDomain(CrawlUrl.HostOf(a)), UrlClassifier.RegistrableDomain(CrawlUrl.HostOf(b)), StringComparison.Ordinal);

    /// <summary>The X-Robots-Tag header: "noindex", "nofollow", "none", optionally for one named crawler ("wiisbrowsingbot: noindex").</summary>
    internal static (bool NoIndex, bool NoFollow) ReadRobotsHeader(string? header, string agentToken)
    {
        if (string.IsNullOrWhiteSpace(header)) return (false, false);
        bool noIndex = false, noFollow = false;
        foreach (var raw in header.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
        {
            var part = raw.ToLowerInvariant();
            int colon = part.IndexOf(':');
            if (colon > 0)
            {
                var agent = part[..colon].Trim();
                if (agent == "unavailable_after") continue;
                if (agent != "*" && agent != agentToken.ToLowerInvariant()) continue;       // meant for another crawler
                part = part[(colon + 1)..].Trim();
            }
            if (part == "noindex" || part == "none") noIndex = true;
            if (part == "nofollow" || part == "none") noFollow = true;
        }
        return (noIndex, noFollow);
    }

    private static string Hash(string s) => Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(s)), 0, 16);

    private static int CountWords(string text)
    {
        int n = 0; bool inWord = false;
        foreach (var ch in text)
        {
            if (char.IsLetterOrDigit(ch)) { if (!inWord) { n++; inWord = true; } }
            else inWord = false;
        }
        return n;
    }
}
