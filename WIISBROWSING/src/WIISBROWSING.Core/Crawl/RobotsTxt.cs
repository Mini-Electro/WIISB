using System.Globalization;

namespace WIISBROWSING.Core.Crawl;

/// <summary>
/// A site's robots.txt, read the way RFC 9309 describes: rules are grouped by user-agent; the group naming this crawler wins over
/// the "*" group; the longest matching rule decides, and Allow beats Disallow when they are equally specific. "*" matches any run of
/// characters and a trailing "$" anchors the end of the address. A missing file allows everything; a file that can't be fetched
/// because the server is failing means "don't crawl yet" (the caller handles that, see <see cref="DisallowAll"/>).
/// </summary>
public sealed class RobotsTxt
{
    private const int MaxChars = 512 * 1024;
    private const int MaxRules = 2000;

    private readonly List<(bool Allow, string Pattern)> _rules;

    public static RobotsTxt AllowAll { get; } = new(new List<(bool, string)>(), null, Array.Empty<string>());
    public static RobotsTxt DisallowAll { get; } = new(new List<(bool, string)> { (false, "/") }, null, Array.Empty<string>());

    /// <summary>The site's requested pause between requests, in milliseconds (not part of RFC 9309 but widely honoured), or null.</summary>
    public int? CrawlDelayMs { get; }
    public IReadOnlyList<string> Sitemaps { get; }

    private RobotsTxt(List<(bool Allow, string Pattern)> rules, int? delayMs, IReadOnlyList<string> sitemaps)
    {
        _rules = rules; CrawlDelayMs = delayMs; Sitemaps = sitemaps;
    }

    private sealed class Group
    {
        public readonly List<string> Agents = new();
        public readonly List<(bool Allow, string Pattern)> Rules = new();
        public double? DelaySeconds;
    }

    public static RobotsTxt Parse(string? text, string agentToken)
    {
        if (string.IsNullOrWhiteSpace(text)) return AllowAll;
        if (text.Length > MaxChars) text = text[..MaxChars];

        var groups = new List<Group>();
        var sitemaps = new List<string>();
        Group? current = null;
        bool lastWasAgent = false;
        foreach (var rawLine in text.Split('\n'))
        {
            var line = rawLine;
            int hash = line.IndexOf('#');
            if (hash >= 0) line = line[..hash];
            line = line.Trim();
            if (line.Length == 0) continue;
            int colon = line.IndexOf(':');
            if (colon <= 0) continue;
            var field = line[..colon].Trim().ToLowerInvariant();
            var value = line[(colon + 1)..].Trim();

            switch (field)
            {
                case "user-agent":
                    if (!lastWasAgent || current is null) { current = new Group(); groups.Add(current); }
                    current.Agents.Add(value.ToLowerInvariant());
                    lastWasAgent = true;
                    break;
                case "allow":
                case "disallow":
                    lastWasAgent = false;
                    if (current is null || value.Length == 0) break;             // "Disallow:" with nothing after it disallows nothing
                    if (value[0] != '/' && value[0] != '*') break;               // not a path pattern: ignore
                    if (current.Rules.Count < MaxRules) current.Rules.Add((field == "allow", value));
                    break;
                case "crawl-delay":
                    lastWasAgent = false;
                    if (current is not null && double.TryParse(value, NumberStyles.Float, CultureInfo.InvariantCulture, out var secs) && secs >= 0 && secs < 3600)
                        current.DelaySeconds = secs;
                    break;
                case "sitemap":
                    if (value.StartsWith("http", StringComparison.OrdinalIgnoreCase) && sitemaps.Count < 20) sitemaps.Add(value);
                    break;
            }
        }

        var token = agentToken.ToLowerInvariant();
        var specific = groups.Where(g => g.Agents.Any(a => a != "*" && a.Length > 0 && (a == token || (a.Length >= 5 && token.StartsWith(a, StringComparison.Ordinal))))).ToList();
        var chosen = specific.Count > 0 ? specific : groups.Where(g => g.Agents.Contains("*")).ToList();
        if (chosen.Count == 0) return new RobotsTxt(new List<(bool, string)>(), null, sitemaps);

        var rules = chosen.SelectMany(g => g.Rules).ToList();
        double? delay = null;
        foreach (var g in chosen)
            if (g.DelaySeconds is { } d) delay = delay is null ? d : Math.Max(delay.Value, d);
        return new RobotsTxt(rules, delay is null ? null : (int)Math.Round(delay.Value * 1000), sitemaps);
    }

    /// <summary>Whether this crawler may fetch the given path (with query), such as "/docs/page?x=1".</summary>
    public bool IsAllowed(string? pathAndQuery)
    {
        var path = string.IsNullOrEmpty(pathAndQuery) ? "/" : pathAndQuery;
        if (path[0] != '/') path = "/" + path;
        if (path == "/robots.txt") return true;

        int bestLength = -1;
        bool allowed = true;
        foreach (var (allow, pattern) in _rules)
        {
            if (!Matches(pattern, path)) continue;
            int length = pattern.Length;
            if (length > bestLength || (length == bestLength && allow)) { bestLength = length; allowed = allow; }
        }
        return allowed;
    }

    /// <summary>Pattern match with "*" (any run of characters) and a trailing "$" (end of address). Always anchored at the start.</summary>
    internal static bool Matches(string pattern, string path)
    {
        bool anchored = pattern.EndsWith('$');
        if (anchored) pattern = pattern[..^1];
        var parts = pattern.Split('*');
        if (!path.StartsWith(parts[0], StringComparison.Ordinal)) return false;
        int pos = parts[0].Length;
        for (int i = 1; i < parts.Length; i++)
        {
            var part = parts[i];
            bool last = i == parts.Length - 1;
            if (last && anchored)
            {
                if (part.Length == 0) return true;                               // "...*$": anything may follow
                return path.Length - part.Length >= pos && path.EndsWith(part, StringComparison.Ordinal);
            }
            if (part.Length == 0) continue;
            int at = path.IndexOf(part, pos, StringComparison.Ordinal);
            if (at < 0) return false;
            pos = at + part.Length;
        }
        return !anchored || pos == path.Length;
    }
}
