using System.Text;
using Microsoft.Data.Sqlite;
using WIISBROWSING.Core.Data;
using WIISBROWSING.Core.Search;
using WIISBROWSING.Core.Util;

namespace WIISBROWSING.Core.Crawl;

public static class CrawlState
{
    public const int Queued = 0;       // waiting to be fetched
    public const int Fetched = 1;      // fetched and (normally) indexed; fetched again when it gets old
    public const int Failed = 2;       // gave up after repeated errors
    public const int Blocked = 3;      // robots.txt says no
    public const int Skipped = 4;      // not a page worth keeping: not HTML, noindex, thin, duplicate, redirect, over the limits
    public const int Gone = 5;         // 404 / 410
    public const int Forgotten = 6;    // the user removed it from the results; never fetched again
}

/// <summary>Why an address is in the queue. Clearing history forgets the queue entries that came from browsing.</summary>
public static class CrawlOrigin
{
    public const int Seed = 0;         // typed in by the user, or the home page of a bookmarked / much-visited site
    public const int Visit = 1;        // a link on a page the user opened
    public const int Crawl = 2;        // a link on a page the crawler fetched
}

public sealed record CrawlRow(long Id, string Url, string Host, int Depth, int State, int Fails, string ETag, string LastModified);

public sealed record CrawlStats(long Pages, long Queued, long Hosts, long Failed, long Words);

/// <summary>A page ready to be stored in the index.</summary>
public sealed record PageToStore(long Id, string Title, string Host, string Text, string Lang, string Hash, int Status, string ETag, string LastModified, long Now, long NextFetchAt);

/// <summary>
/// WIISB Search's own index of the public web: what the crawler found, in a SQLite FTS5 table ranked with BM25 (title counts most,
/// then the site name, then the text) and nudged by how many different sites link to a page. It also holds the crawl queue, so a
/// crawl continues where it stopped after the browser is closed. One file per profile; never touched by private windows.
/// </summary>
public sealed class WebIndex : IDisposable
{
    public const int MaxQueue = 200_000;
    public const int MaxUrlsPerHost = 400;

    private readonly SqliteDb _db;
    private WebIndex(SqliteDb db) { _db = db; }

    public static long NowMs() => DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();

    /// <summary>
    /// Opens (or creates) the index file. It is only a cache of public pages, so a file that can't be opened (damaged, or written by a
    /// newer version) is moved aside and replaced; if even that fails the index lives in memory for this session.
    /// </summary>
    public static WebIndex Open(string path)
    {
        try { return new WebIndex(SqliteDb.Open(path, Schema.WebIndex)); }
        catch (Exception ex) when (ex is SqliteException or InvalidOperationException or IOException or UnauthorizedAccessException)
        {
            AppLog.Warn("web index: can't open " + path + ": " + ex.Message + " — starting a new one");
        }
        try
        {
            if (File.Exists(path)) File.Move(path, path + ".broken-" + DateTime.UtcNow.ToString("yyyyMMddHHmmss"), overwrite: true);
            foreach (var ext in new[] { "-wal", "-shm" }) if (File.Exists(path + ext)) File.Delete(path + ext);
            return new WebIndex(SqliteDb.Open(path, Schema.WebIndex));
        }
        catch (Exception ex) when (ex is SqliteException or InvalidOperationException or IOException or UnauthorizedAccessException)
        {
            AppLog.Warn("web index: using memory only: " + ex.Message);
            return OpenInMemory();
        }
    }

    public static WebIndex OpenInMemory() => new(SqliteDb.Open(":memory:", Schema.WebIndex));

    public void Dispose() => _db.Dispose();

    // ---------------------------------------------------------------------------------------------------------------------------
    // Counts
    // ---------------------------------------------------------------------------------------------------------------------------

    public long PageCount() => _db.Long("SELECT COUNT(*) FROM web_page");
    public long QueuedCount() => _db.Long("SELECT COUNT(*) FROM crawl_url WHERE state = 0");
    public long HostPages(string host) => _db.Long("SELECT COUNT(*) FROM web_page WHERE host = $h", ("$h", host));
    public bool Knows(string url) => _db.Long("SELECT COUNT(*) FROM crawl_url WHERE norm = $n", ("$n", CrawlUrl.Key(url))) > 0;
    public bool HasPage(string url) => _db.Long("SELECT COUNT(*) FROM crawl_url u JOIN web_page p ON p.id = u.id WHERE u.norm = $n", ("$n", CrawlUrl.Key(url))) > 0;
    public int StateOf(string url) => (int)_db.Long("SELECT COALESCE((SELECT state FROM crawl_url WHERE norm = $n), -1)", ("$n", CrawlUrl.Key(url)));
    public long InHostsOf(string url) => _db.Long("SELECT COALESCE((SELECT inhosts FROM crawl_url WHERE norm = $n), 0)", ("$n", CrawlUrl.Key(url)));

    public CrawlStats Stats() => new(
        PageCount(), QueuedCount(),
        _db.Long("SELECT COUNT(DISTINCT host) FROM web_page"),
        _db.Long("SELECT COUNT(*) FROM crawl_url WHERE state = 2"),
        _db.Long("SELECT COALESCE(SUM(words), 0) FROM web_page"));

    // ---------------------------------------------------------------------------------------------------------------------------
    // The queue
    // ---------------------------------------------------------------------------------------------------------------------------

    /// <summary>
    /// Adds addresses (already canonical, see <see cref="CrawlUrl.TryPrepare"/>) to the queue. An address that is already known is not
    /// added again, but a link from a different site still counts towards its popularity. Returns how many were new.
    /// </summary>
    public int Enqueue(IReadOnlyList<string> urls, int depth, double priority, int origin, string? fromHost)
    {
        if (urls.Count == 0) return 0;
        var entries = urls.Select(u => (Url: u, Norm: CrawlUrl.Key(u), Host: CrawlUrl.HostOf(u))).Where(e => e.Host.Length > 0).ToList();
        if (entries.Count == 0) return 0;

        // Counts are read before the transaction opens (inside it only writes are allowed).
        var perHost = entries.Select(e => e.Host).Distinct().ToDictionary(h => h, h => _db.Long("SELECT COUNT(*) FROM crawl_url WHERE host = $h", ("$h", h)));
        long queued = QueuedCount();
        long now = NowMs();
        int added = 0;
        _db.Transaction(tx =>
        {
            foreach (var e in entries)
            {
                bool isNew = false;
                if (queued + added < MaxQueue && perHost[e.Host] < MaxUrlsPerHost)
                {
                    isNew = tx.Exec("""
                        INSERT INTO crawl_url(url, norm, host, depth, origin, priority, added_at) VALUES($u, $n, $h, $d, $o, $p, $t)
                        ON CONFLICT(norm) DO NOTHING
                        """, ("$u", e.Url), ("$n", e.Norm), ("$h", e.Host), ("$d", depth), ("$o", origin), ("$p", priority), ("$t", now)) > 0;
                    if (isNew) { added++; perHost[e.Host]++; }
                }
                // A link from another site is a vote for the page, whether the page was new or already known.
                if (fromHost is not null && fromHost.Length > 0 && !string.Equals(fromHost, e.Host, StringComparison.Ordinal))
                {
                    int linked = tx.Exec("INSERT OR IGNORE INTO crawl_link(url_id, from_host) SELECT id, $f FROM crawl_url WHERE norm = $n", ("$f", fromHost), ("$n", e.Norm));
                    if (linked > 0)
                        tx.Exec("UPDATE crawl_url SET inhosts = inhosts + 1, priority = priority + CASE WHEN inhosts < 10 THEN 0.7 ELSE 0 END WHERE norm = $n", ("$n", e.Norm));
                }
            }
        });
        return added;
    }

    /// <summary>
    /// The next address worth fetching: queued before re-checks, highest priority first, never from a host that is cooling down, backing
    /// off, or already has its share of pages. With <paramref name="recrawlOnly"/> only pages that are due to be re-checked qualify.
    /// </summary>
    public CrawlRow? PickNext(long now, IReadOnlyCollection<string> coolingHosts, int perHostCap, bool recrawlOnly)
    {
        var args = new List<(string, object?)> { ("$now", now) };
        var sql = new StringBuilder(
            "SELECT u.id, u.url, u.host, u.depth, u.state, u.fails, u.etag, u.last_mod FROM crawl_url u " +
            "WHERE u.next_at <= $now AND u.state IN (0, 1) " +
            "AND u.host NOT IN (SELECT host FROM crawl_host WHERE blocked_until > $now)");
        if (recrawlOnly) sql.Append(" AND u.state = 1");
        else
        {
            sql.Append(" AND (u.state = 1 OR u.host NOT IN (SELECT host FROM web_page GROUP BY host HAVING COUNT(*) >= $cap))");
            args.Add(("$cap", perHostCap));
        }
        int i = 0;
        foreach (var h in coolingHosts.Take(300))
        {
            sql.Append(i == 0 ? " AND u.host NOT IN ($c0" : ",$c" + i);
            args.Add(("$c" + i, h));
            i++;
        }
        if (i > 0) sql.Append(')');
        sql.Append(" ORDER BY (u.state = 1), u.priority DESC, u.id LIMIT 1");
        var rows = _db.Query(sql.ToString(),
            r => new CrawlRow(r.GetInt64(0), r.GetString(1), r.GetString(2), r.GetInt32(3), r.GetInt32(4), r.GetInt32(5), r.GetString(6), r.GetString(7)),
            args.ToArray());
        return rows.Count == 0 ? null : rows[0];
    }

    public void MarkState(long id, int state, int httpStatus = 0) =>
        _db.Exec("UPDATE crawl_url SET state = $s, http_status = $h WHERE id = $i", ("$s", state), ("$h", httpStatus), ("$i", id));

    /// <summary>The page moved to another spelling of the same address (http→https, www, trailing slash): fetch the new one next time.</summary>
    public void Retarget(long id, string newUrl, int fails) =>
        _db.Exec("UPDATE crawl_url SET url = $u, fails = $f, next_at = 0 WHERE id = $i", ("$u", newUrl), ("$f", fails), ("$i", id));

    /// <summary>
    /// Counts links from <paramref name="fromHost"/> as votes for pages that are already known (used for links beyond the crawl depth
    /// limit, which are not queued themselves). Links to the same site don't count.
    /// </summary>
    public void AddInlinks(IReadOnlyList<string> urls, string fromHost)
    {
        if (urls.Count == 0 || fromHost.Length == 0) return;
        _db.Transaction(tx =>
        {
            foreach (var url in urls)
            {
                if (string.Equals(CrawlUrl.HostOf(url), fromHost, StringComparison.Ordinal)) continue;
                var norm = CrawlUrl.Key(url);
                int linked = tx.Exec("INSERT OR IGNORE INTO crawl_link(url_id, from_host) SELECT id, $f FROM crawl_url WHERE norm = $n", ("$f", fromHost), ("$n", norm));
                if (linked > 0)
                    tx.Exec("UPDATE crawl_url SET inhosts = inhosts + 1, priority = priority + CASE WHEN inhosts < 10 THEN 0.7 ELSE 0 END WHERE norm = $n", ("$n", norm));
            }
        });
    }

    /// <summary>A fetch failed: try again later, and give up after too many failures (a page already in the index stays in it).</summary>
    public void RecordFailure(CrawlRow row, int httpStatus, int fails, long retryAt, bool giveUp)
    {
        if (row.State == CrawlState.Fetched)
            _db.Exec("UPDATE crawl_url SET fails = $f, next_at = $n, http_status = $h WHERE id = $i", ("$f", fails), ("$n", retryAt), ("$h", httpStatus), ("$i", row.Id));
        else
            _db.Exec("UPDATE crawl_url SET fails = $f, next_at = $n, http_status = $h, state = $s WHERE id = $i",
                ("$f", fails), ("$n", retryAt), ("$h", httpStatus), ("$s", giveUp ? CrawlState.Failed : CrawlState.Queued), ("$i", row.Id));
    }

    /// <summary>The server said "not modified": keep the stored page and look again later.</summary>
    public void Touch(long id, long now, long nextAt, int httpStatus) =>
        _db.Exec("UPDATE crawl_url SET fetched_at = $t, next_at = $n, http_status = $h, fails = 0 WHERE id = $i", ("$t", now), ("$n", nextAt), ("$h", httpStatus), ("$i", id));

    // ---------------------------------------------------------------------------------------------------------------------------
    // Hosts: robots.txt cache and back-off
    // ---------------------------------------------------------------------------------------------------------------------------

    public (string Text, long At)? GetRobots(string host)
    {
        var rows = _db.Query("SELECT robots, robots_at FROM crawl_host WHERE host = $h AND robots IS NOT NULL", r => (r.GetString(0), r.GetInt64(1)), ("$h", host));
        return rows.Count == 0 ? null : rows[0];
    }

    public void SaveRobots(string host, string text, long now) =>
        _db.Exec("INSERT INTO crawl_host(host, robots, robots_at) VALUES($h, $r, $t) ON CONFLICT(host) DO UPDATE SET robots = excluded.robots, robots_at = excluded.robots_at",
            ("$h", host), ("$r", text), ("$t", now));

    public void BlockHost(string host, long until) =>
        _db.Exec("INSERT INTO crawl_host(host, blocked_until) VALUES($h, $u) ON CONFLICT(host) DO UPDATE SET blocked_until = excluded.blocked_until", ("$h", host), ("$u", until));

    public long BlockedUntil(string host) => _db.Long("SELECT COALESCE((SELECT blocked_until FROM crawl_host WHERE host = $h), 0)", ("$h", host));

    // ---------------------------------------------------------------------------------------------------------------------------
    // Pages
    // ---------------------------------------------------------------------------------------------------------------------------

    public bool IsDuplicate(string hash, long id) =>
        hash.Length > 0 && _db.Long("SELECT COUNT(*) FROM web_page WHERE hash = $h AND id <> $i", ("$h", hash), ("$i", id)) > 0;

    public void StorePage(PageToStore p)
    {
        int words = CountWords(p.Text);
        _db.Transaction(tx =>
        {
            tx.Exec("DELETE FROM web_fts WHERE rowid = $i", ("$i", p.Id));
            tx.Exec("""
                INSERT INTO web_page(id, title, host, words, lang, hash, indexed_at) VALUES($i, $t, $h, $w, $l, $x, $at)
                ON CONFLICT(id) DO UPDATE SET title = excluded.title, host = excluded.host, words = excluded.words, lang = excluded.lang, hash = excluded.hash, indexed_at = excluded.indexed_at
                """, ("$i", p.Id), ("$t", p.Title), ("$h", p.Host), ("$w", words), ("$l", p.Lang), ("$x", p.Hash), ("$at", p.Now));
            tx.Exec("INSERT INTO web_fts(rowid, title, body, host) VALUES($i, $t, $b, $h)", ("$i", p.Id), ("$t", p.Title), ("$b", p.Text), ("$h", p.Host));
            tx.Exec("UPDATE crawl_url SET state = 1, fetched_at = $now, next_at = $next, http_status = $s, etag = $e, last_mod = $m, fails = 0 WHERE id = $i",
                ("$now", p.Now), ("$next", p.NextFetchAt), ("$s", p.Status), ("$e", p.ETag), ("$m", p.LastModified), ("$i", p.Id));
        });
    }

    public void RemovePage(long id) => _db.Transaction(tx =>
    {
        tx.Exec("DELETE FROM web_fts WHERE rowid = $i", ("$i", id));
        tx.Exec("DELETE FROM web_page WHERE id = $i", ("$i", id));
    });

    /// <summary>The user removed this result: drop the page and never fetch the address again.</summary>
    public bool Forget(string url)
    {
        var norm = CrawlUrl.Key(url);
        var ids = _db.Query("SELECT id FROM crawl_url WHERE norm = $n", r => r.GetInt64(0), ("$n", norm));
        if (ids.Count == 0) return false;
        RemovePage(ids[0]);
        MarkState(ids[0], CrawlState.Forgotten);
        return true;
    }

    /// <summary>
    /// The user asked for this address by hand: whatever happened to it before (forgotten, blocked, gone, given up on) is set aside and
    /// it goes to the front of the queue. A page that is already indexed is left as it is.
    /// </summary>
    public void Requeue(string url, double priority) =>
        _db.Exec("UPDATE crawl_url SET state = 0, fails = 0, next_at = 0, priority = MAX(priority, $p) WHERE norm = $n AND state IN (2, 3, 4, 5, 6)",
            ("$p", priority), ("$n", CrawlUrl.Key(url)));

    /// <summary>Forget the part of the queue that came from browsing (used when history is cleared). Seeds the user chose stay.</summary>
    public void ClearQueue() => _db.Exec("DELETE FROM crawl_url WHERE state = 0 AND origin <> 0");

    public void Clear()
    {
        _db.Transaction(tx =>
        {
            tx.Exec("DELETE FROM web_fts");
            tx.Exec("DELETE FROM crawl_url");     // web_page and crawl_link go with it (cascade)
            tx.Exec("DELETE FROM crawl_host");
        });
        _db.Vacuum();
    }

    // ---------------------------------------------------------------------------------------------------------------------------
    // Search
    // ---------------------------------------------------------------------------------------------------------------------------

    /// <summary>
    /// Best matches first. Every word must match (the last one as a prefix); if that finds almost nothing, any word may match. Pages
    /// that many different sites link to are lifted a little above equally good pages nobody links to.
    /// </summary>
    public IReadOnlyList<IndexHit> Search(string query, int limit = 20)
    {
        var tokens = PageIndex.Tokenize(query);
        if (tokens.Count == 0) return Array.Empty<IndexHit>();
        limit = Math.Clamp(limit, 1, 100);
        var hits = Run(PageIndex.BuildMatch(tokens, " "), limit * 3);
        if (hits.Count < 3 && tokens.Count > 1)
        {
            var seen = hits.Select(h => h.Url).ToHashSet();
            foreach (var h in Run(PageIndex.BuildMatch(tokens, " OR "), limit * 3))
                if (seen.Add(h.Url)) hits.Add(h with { Score = h.Score * 0.4 });
        }
        return hits.OrderByDescending(h => h.Score).Take(limit).ToList();
    }

    private List<IndexHit> Run(string match, int limit) => _db.Query("""
        SELECT u.url, p.title, p.host, snippet(web_fts, 1, char(1), char(2), '…', 26), bm25(web_fts, 10.0, 1.0, 4.0), p.indexed_at, u.inhosts
        FROM web_fts
        JOIN web_page p ON p.id = web_fts.rowid
        JOIN crawl_url u ON u.id = p.id
        WHERE web_fts MATCH $m
        ORDER BY bm25(web_fts, 10.0, 1.0, 4.0)
        LIMIT $n
        """, r => new IndexHit(r.GetString(0), r.GetString(1), r.GetString(2), r.GetString(3),
            -r.GetDouble(4) * (1.0 + 0.2 * Math.Log(1.0 + r.GetInt64(6))), r.GetInt64(5)),
        ("$m", match), ("$n", limit));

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
