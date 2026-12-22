using System.Net;
using WIISBROWSING.Core.Search;

namespace WIISBROWSING.Core.Crawl;

/// <summary>
/// Which addresses the crawler is willing to fetch, and the one canonical spelling of each. Everything that enters the crawl queue
/// goes through <see cref="TryPrepare"/>, so a rule added here protects every route in (links on pages, bookmarks, the "add a site"
/// box). The rules favour safety and variety over completeness: a page that is skipped by mistake costs one result; a page fetched
/// by mistake can cost a person's privacy or hammer a site.
/// </summary>
public static class CrawlUrl
{
    public const int MaxLength = 300;
    private const int MaxSegments = 8;
    private const int MaxQueryParams = 3;

    private static readonly HashSet<string> NonPageExtensions = new(StringComparer.OrdinalIgnoreCase)
    {
        ".jpg", ".jpeg", ".png", ".gif", ".webp", ".svg", ".ico", ".bmp", ".tif", ".tiff", ".avif", ".heic",
        ".pdf", ".zip", ".gz", ".tgz", ".tar", ".rar", ".7z", ".bz2", ".xz", ".exe", ".msi", ".dmg", ".pkg", ".deb", ".rpm", ".apk", ".iso", ".bin", ".torrent",
        ".mp3", ".mp4", ".m4a", ".m4v", ".avi", ".mov", ".mkv", ".webm", ".wav", ".flac", ".ogg", ".wmv", ".mpg", ".mpeg",
        ".doc", ".docx", ".xls", ".xlsx", ".ppt", ".pptx", ".odt", ".ods", ".csv", ".rtf",
        ".css", ".js", ".mjs", ".json", ".xml", ".rss", ".atom", ".woff", ".woff2", ".ttf", ".otf", ".eot", ".map", ".swf",
    };

    // Query parameters that carry a person, a session or a one-off secret. A link that has one is never fetched.
    private static readonly string[] SensitiveParamParts =
    {
        "token", "session", "passw", "secret", "apikey", "api_key", "access_key", "signature", "unsubscribe", "optout", "email", "auth", "jwt", "ticket", "credential",
    };
    private static readonly HashSet<string> SensitiveParamNames = new(StringComparer.Ordinal)
    {
        "sid", "key", "code", "otp", "sig", "pwd", "hash", "reset", "invite", "share", "redirect", "redirect_uri", "return", "returnurl", "return_to", "next",
        "callback", "continue", "goto", "url", "u", "login", "logout", "user", "username", "uid", "mail", "phone",
    };
    private static readonly HashSet<string> TrackingParams = new(StringComparer.Ordinal)
        { "fbclid", "gclid", "msclkid", "mc_cid", "mc_eid", "igshid", "ref_src", "yclid", "_ga", "dclid", "twclid", "wbraid", "gbraid" };

    private static readonly string[] ReservedSuffixes =
        { "localhost", "local", "internal", "lan", "home", "corp", "intranet", "localdomain", "invalid", "test", "example", "onion", "arpa" };

    /// <summary>
    /// Turns a link (absolute, or relative to <paramref name="baseUri"/>) into the canonical address the crawler will use, or returns
    /// false if it must not be crawled.
    /// </summary>
    public static bool TryPrepare(string? raw, Uri? baseUri, out string url)
    {
        url = "";
        if (string.IsNullOrWhiteSpace(raw)) return false;
        raw = raw.Trim();
        if (raw.Length > 2000) return false;

        Uri? u;
        if (baseUri is not null) { if (!Uri.TryCreate(baseUri, raw, out u)) return false; }
        else if (!Uri.TryCreate(raw, UriKind.Absolute, out u)) return false;

        if (u.Scheme != Uri.UriSchemeHttp && u.Scheme != Uri.UriSchemeHttps) return false;
        if (u.UserInfo.Length > 0 || !u.IsDefaultPort) return false;
        var host = u.IdnHost.ToLowerInvariant().TrimEnd('.');
        if (!IsPublicHostName(host)) return false;

        var path = u.AbsolutePath;
        if (path.Length == 0) path = "/";
        if (path.Length > 200) return false;
        var segments = path.Split('/', StringSplitOptions.RemoveEmptyEntries);
        if (segments.Length > MaxSegments) return false;
        var seen = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
        foreach (var s in segments)
        {
            seen[s] = seen.GetValueOrDefault(s) + 1;
            if (seen[s] >= 3) return false;                       // /a/b/a/b/a/b: a link loop, not a site
            if (LooksLikeSecret(Uri.UnescapeDataString(s))) return false;
        }
        if (segments.Length > 0)
        {
            var last = segments[^1];
            int dot = last.LastIndexOf('.');
            if (dot >= 0 && NonPageExtensions.Contains(last[dot..])) return false;
        }

        var kept = new List<string>();
        var rawQuery = u.Query;
        if (rawQuery.Length > 1)
        {
            foreach (var pair in rawQuery[1..].Split('&', StringSplitOptions.RemoveEmptyEntries))
            {
                int eq = pair.IndexOf('=');
                var name = Uri.UnescapeDataString(eq < 0 ? pair : pair[..eq]).ToLowerInvariant();
                var value = eq < 0 ? "" : Uri.UnescapeDataString(pair[(eq + 1)..]);
                if (name.StartsWith("utm_", StringComparison.Ordinal) || TrackingParams.Contains(name)) continue;
                if (SensitiveParamNames.Contains(name) || SensitiveParamParts.Any(p => name.Contains(p, StringComparison.Ordinal))) return false;
                if (LooksLikeSecret(value)) return false;
                kept.Add(pair);
            }
        }
        if (kept.Count > MaxQueryParams) return false;
        var query = kept.Count == 0 ? "" : "?" + string.Join("&", kept);
        if (query.Length > 120) return false;

        var canonical = u.Scheme + "://" + host + path + query;
        if (canonical.Length > MaxLength) return false;
        if (!PageIndex.IsIndexable(canonical)) return false;     // webmail, sign-in, payment and banking pages, loopback, IP addresses
        url = canonical;
        return true;
    }

    /// <summary>A real, public-looking internet name: at least two labels, letters/digits/hyphens, no IP address, no reserved suffix.</summary>
    public static bool IsPublicHostName(string host)
    {
        if (host.Length == 0 || host.Length > 253) return false;
        if (IPAddress.TryParse(host.Trim('[', ']'), out _)) return false;
        var labels = host.Split('.');
        if (labels.Length < 2) return false;
        foreach (var label in labels)
        {
            if (label.Length == 0 || label.Length > 63 || label[0] == '-' || label[^1] == '-') return false;
            foreach (var ch in label)
                if (!(char.IsAsciiLetterLower(ch) || char.IsAsciiDigit(ch) || ch == '-')) return false;
        }
        if (labels[^1].All(char.IsAsciiDigit)) return false;      // an oddly written IP address
        foreach (var suffix in ReservedSuffixes)
            if (host == suffix || host.EndsWith("." + suffix, StringComparison.Ordinal)) return false;
        return true;
    }

    /// <summary>
    /// True for path or query pieces that look like a capability link or a secret (a share id, a UUID, an access token): fetching
    /// "unlisted" links people were sent would be wrong even though the crawler only ever reads what an anonymous visitor could.
    /// </summary>
    public static bool LooksLikeSecret(string piece)
    {
        if (piece.Length < 20) return false;
        if (piece.Length == 36 && piece[8] == '-' && piece[13] == '-' && piece[18] == '-' && piece[23] == '-') return true;     // UUID
        foreach (var chunk in piece.Split('-', '_', '.', '/'))
        {
            if (chunk.Length < 20) continue;
            bool digit = false, letter = false, other = false;
            foreach (var ch in chunk)
            {
                if (char.IsAsciiDigit(ch)) digit = true;
                else if (char.IsAsciiLetter(ch)) letter = true;
                else { other = true; break; }                      // spaces, punctuation, non-Latin text: ordinary words, not a token
            }
            if (!other && digit && letter) return true;            // a long unbroken run mixing letters and digits: an id or token, not a word
        }
        return false;
    }

    /// <summary>The key two spellings of one page share (scheme, "www.", trailing slash, tracking parameters ignored).</summary>
    public static string Key(string url) => ResultRanker.NormalizeUrl(url);

    public static string HostOf(string url) => Uri.TryCreate(url, UriKind.Absolute, out var u) ? u.IdnHost.ToLowerInvariant() : "";

    /// <summary>The home page of the site an address belongs to, as a raw (not yet prepared) address; "" if it isn't a web address.</summary>
    public static string RootOf(string url)
    {
        if (!Uri.TryCreate(url, UriKind.Absolute, out var u) || (u.Scheme != Uri.UriSchemeHttp && u.Scheme != Uri.UriSchemeHttps) || !u.IsDefaultPort) return "";
        return u.Scheme + "://" + u.IdnHost.ToLowerInvariant() + "/";
    }
}
