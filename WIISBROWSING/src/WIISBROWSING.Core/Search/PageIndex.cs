using System.Text;

namespace WIISBROWSING.Core.Search;

/// <summary>One page found in the local index. Snippet marks matches with U+0001 (start) and U+0002 (end).</summary>
public sealed record IndexHit(string Url, string Title, string Host, string Snippet, double Score, long IndexedAt);

/// <summary>
/// WIISB Search's own index: the readable text of the pages this profile visited, in a SQLite FTS5 table, ranked with BM25
/// (title counts most, then the address, then the body). It lives in the profile's database, is never filled by private windows
/// and never leaves the computer.
/// </summary>
public sealed class PageIndex
{
    public const int MaxBodyChars = 60_000;
    public const int MaxPages = 5000;
    public const int MarkStart = 1, MarkEnd = 2;

    private readonly Data.SqliteDb _db;
    public PageIndex(Data.SqliteDb db) => _db = db;

    // Pages that are about the person rather than the public web: webmail, chat, sign-in, payment and banking pages are never indexed.
    private static readonly string[] SensitiveHosts =
    {
        "mail.google.com", "outlook.live.com", "outlook.office.com", "outlook.office365.com", "mail.yahoo.com", "mail.proton.me", "proton.me",
        "web.whatsapp.com", "web.telegram.org", "messenger.com", "discord.com", "accounts.google.com", "myaccount.google.com", "login.microsoftonline.com",
        "paypal.com", "web.archive.org",
    };
    private static readonly string[] SensitiveHostPrefixes =
        { "mail.", "webmail.", "accounts.", "account.", "login.", "signin.", "auth.", "sso.", "secure.", "banking.", "onlinebanking.", "pay.", "checkout." };
    private static readonly string[] SensitivePathParts =
        { "/login", "/signin", "/sign-in", "/logon", "/checkout", "/payment", "/billing", "/password", "/oauth", "/2fa", "/account/security" };

    /// <summary>True for pages worth indexing: public-looking http(s) pages, not sign-in/mail/payment pages and not the computer's own servers.</summary>
    public static bool IsIndexable(string? url)
    {
        if (url is null || url.Length > 2048 || !Uri.TryCreate(url, UriKind.Absolute, out var u)) return false;
        if (u.Scheme != Uri.UriSchemeHttp && u.Scheme != Uri.UriSchemeHttps) return false;
        var host = u.Host.ToLowerInvariant();
        if (u.IsLoopback || host.EndsWith(".localhost", StringComparison.Ordinal) || host.EndsWith(".local", StringComparison.Ordinal) || System.Net.IPAddress.TryParse(host.Trim('[', ']'), out _)) return false;
        if (SensitiveHosts.Any(h => host == h || host.EndsWith("." + h, StringComparison.Ordinal))) return false;
        if (SensitiveHostPrefixes.Any(p => host.StartsWith(p, StringComparison.Ordinal))) return false;
        var path = u.AbsolutePath.ToLowerInvariant();
        return !SensitivePathParts.Any(p => path.Contains(p, StringComparison.Ordinal));
    }

    public long Count() => _db.Long("SELECT COUNT(*) FROM page_index");

    public long TotalWords() => _db.Long("SELECT COALESCE(SUM(words), 0) FROM page_index");

    public bool Contains(string url) => _db.Long("SELECT COUNT(*) FROM page_index WHERE url = $u", ("$u", url)) > 0;

    /// <summary>Adds or replaces a page. Returns false for pages that must not be indexed (not http/https, or no text).</summary>
    public bool Upsert(string url, string? title, string? body, long? atMs = null)
    {
        if (!IsIndexable(url)) return false;
        body = Clean(body ?? "");
        title = Clean(title ?? "");
        if (body.Length < 40 && title.Length == 0) return false;
        if (body.Length > MaxBodyChars) body = body[..MaxBodyChars];
        var host = new Uri(url).Host;
        long at = atMs ?? DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
        int words = CountWords(body);
        _db.Transaction(tx =>
        {
            tx.Exec("DELETE FROM page_fts WHERE rowid = (SELECT id FROM page_index WHERE url = $u)", ("$u", url));
            tx.Exec("""
                INSERT INTO page_index(url, title, host, words, indexed_at) VALUES($u, $t, $h, $w, $at)
                ON CONFLICT(url) DO UPDATE SET title = excluded.title, host = excluded.host, words = excluded.words, indexed_at = excluded.indexed_at
                """, ("$u", url), ("$t", title), ("$h", host), ("$w", words), ("$at", at));
            tx.Exec("INSERT INTO page_fts(rowid, title, body, host) SELECT id, $t, $b, $h FROM page_index WHERE url = $u",
                ("$u", url), ("$t", title), ("$b", body), ("$h", host));
            // Keep the index bounded: the oldest pages go first.
            tx.Exec("DELETE FROM page_fts WHERE rowid IN (SELECT id FROM page_index ORDER BY indexed_at DESC LIMIT -1 OFFSET $max)", ("$max", MaxPages));
            tx.Exec("DELETE FROM page_index WHERE id IN (SELECT id FROM page_index ORDER BY indexed_at DESC LIMIT -1 OFFSET $max)", ("$max", MaxPages));
        });
        return true;
    }

    public void Remove(string url) => _db.Transaction(tx =>
    {
        tx.Exec("DELETE FROM page_fts WHERE rowid = (SELECT id FROM page_index WHERE url = $u)", ("$u", url));
        tx.Exec("DELETE FROM page_index WHERE url = $u", ("$u", url));
    });

    /// <summary>Removes pages whose address is no longer in the history (used when the history is cleared).</summary>
    public void RemoveWhereNotIn(IReadOnlySet<string> keep)
    {
        var all = _db.Query("SELECT url FROM page_index", r => r.GetString(0));
        foreach (var url in all) if (!keep.Contains(url)) Remove(url);
    }

    public void Clear()
    {
        _db.Transaction(tx => { tx.Exec("DELETE FROM page_fts"); tx.Exec("DELETE FROM page_index"); });
        _db.Vacuum();
    }

    /// <summary>Best matches first. Every word must match (the last one as a prefix); if that finds almost nothing, any word may match.</summary>
    public IReadOnlyList<IndexHit> Search(string query, int limit = 20)
    {
        var tokens = Tokenize(query);
        if (tokens.Count == 0) return Array.Empty<IndexHit>();
        limit = Math.Clamp(limit, 1, 100);
        var hits = Run(BuildMatch(tokens, " "), limit);
        if (hits.Count < 3 && tokens.Count > 1)
        {
            var seen = hits.Select(h => h.Url).ToHashSet();
            // Down-weight the looser matches so every-word matches stay on top.
            foreach (var h in Run(BuildMatch(tokens, " OR "), limit))
                if (seen.Add(h.Url)) hits.Add(h with { Score = h.Score * 0.4 });
        }
        return hits.OrderByDescending(h => h.Score).Take(limit).ToList();
    }

    private List<IndexHit> Run(string match, int limit) => _db.Query("""
        SELECT p.url, p.title, p.host, snippet(page_fts, 1, char(1), char(2), '…', 26), bm25(page_fts, 10.0, 1.0, 4.0), p.indexed_at
        FROM page_fts JOIN page_index p ON p.id = page_fts.rowid
        WHERE page_fts MATCH $m
        ORDER BY bm25(page_fts, 10.0, 1.0, 4.0)
        LIMIT $n
        """, r => new IndexHit(r.GetString(0), r.GetString(1), r.GetString(2), r.GetString(3), -r.GetDouble(4), r.GetInt64(5)),
        ("$m", match), ("$n", limit));

    /// <summary>The words of a query: letters and digits only, lower-cased, at most eight. Nothing a user types can be FTS syntax.</summary>
    public static List<string> Tokenize(string? query)
    {
        var tokens = new List<string>();
        var sb = new StringBuilder();
        foreach (var ch in (query ?? "") + " ")
        {
            if (char.IsLetterOrDigit(ch)) sb.Append(char.ToLowerInvariant(ch));
            else if (sb.Length > 0)
            {
                if (tokens.Count < 8 && !tokens.Contains(sb.ToString())) tokens.Add(sb.ToString());
                sb.Clear();
            }
        }
        return tokens;
    }

    internal static string BuildMatch(IReadOnlyList<string> tokens, string joiner)
    {
        var parts = tokens.Select((t, i) => i == tokens.Count - 1 ? $"\"{t}\"*" : $"\"{t}\"");
        return string.Join(joiner, parts);
    }

    private static string Clean(string text)
    {
        var sb = new StringBuilder(text.Length);
        bool space = false;
        foreach (var ch in text)
        {
            if (char.IsWhiteSpace(ch) || char.IsControl(ch)) { space = sb.Length > 0; continue; }
            if (space) { sb.Append(' '); space = false; }
            sb.Append(ch);
        }
        return sb.ToString();
    }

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
