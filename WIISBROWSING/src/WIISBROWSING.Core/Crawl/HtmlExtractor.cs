using System.Net;
using System.Text;

namespace WIISBROWSING.Core.Crawl;

public sealed record ExtractedLink(string Url, bool NoFollow);

/// <summary>What the crawler learns from one HTML page.</summary>
public sealed class ExtractedPage
{
    public string Title { get; init; } = "";
    public string Description { get; init; } = "";
    /// <summary>The readable text: no scripts, styles, navigation or footers, whitespace collapsed.</summary>
    public string Text { get; init; } = "";
    public string Lang { get; init; } = "";
    public string? Canonical { get; init; }
    /// <summary>The page asked (meta robots) not to be indexed.</summary>
    public bool NoIndex { get; init; }
    /// <summary>The page asked (meta robots) that its links not be followed.</summary>
    public bool NoFollow { get; init; }
    /// <summary>Every http(s) link on the page, absolute, without fragments, in page order, each once.</summary>
    public IReadOnlyList<ExtractedLink> Links { get; init; } = Array.Empty<ExtractedLink>();
}

/// <summary>
/// A small, forgiving single-pass HTML reader. Web pages are routinely malformed, so it never throws and never recurses: it walks
/// the text once, skips what isn't content, and collects the title, description, robots/canonical hints and links. No regular
/// expressions, so a hostile page can't make it slow.
/// </summary>
public static class HtmlExtractor
{
    public const int MaxText = 60_000;
    public const int MaxLinks = 500;

    private static readonly HashSet<string> Inline = new(StringComparer.Ordinal)
    {
        "a", "abbr", "acronym", "b", "bdi", "bdo", "big", "cite", "code", "data", "dfn", "em", "font", "i", "kbd", "label", "mark", "q", "s", "samp",
        "small", "span", "strike", "strong", "sub", "sup", "time", "tt", "u", "var",
    };
    private static readonly HashSet<string> Void = new(StringComparer.Ordinal)
        { "area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta", "param", "source", "track", "wbr" };
    private static readonly HashSet<string> AlwaysSkipped = new(StringComparer.Ordinal)
        { "noscript", "template", "svg", "iframe", "object", "canvas", "select", "math" };
    private static readonly HashSet<string> BoilerplateTags = new(StringComparer.Ordinal) { "nav", "footer", "aside" };

    public static ExtractedPage Extract(string? html, Uri pageUrl)
    {
        if (string.IsNullOrEmpty(html)) return new ExtractedPage();
        var (page, unclosed) = Run(html, pageUrl, dropBoilerplate: true);
        // A page whose navigation/footer/aside tag is never closed would lose everything after it: read it again keeping those parts.
        if (unclosed && page.Text.Length < 200)
        {
            var (again, _) = Run(html, pageUrl, dropBoilerplate: false);
            if (again.Text.Length > page.Text.Length) return again;
        }
        return page;
    }

    private static (ExtractedPage, bool) Run(string html, Uri pageUrl, bool dropBoilerplate)
    {
        var text = new StringBuilder(Math.Min(html.Length, MaxText) + 16);
        string title = "", ogTitle = "", description = "", lang = "";
        string? canonical = null, baseHref = null;
        bool noIndex = false, noFollow = false, pendingSpace = false;
        var rawLinks = new List<(string Href, bool NoFollow)>();
        string? skipTag = null;
        int skipDepth = 0;
        int i = 0, n = html.Length;
        long scanBudget = 20L * n + 200_000;      // characters the tag scanner may look at in total: hostile markup can't make this slow
        bool titleUnclosed = false;               // a "<title>" with no "</title>" anywhere is looked for once, not again for every later one

        void AddText(string chunk)
        {
            if (text.Length >= MaxText) return;
            if (chunk.IndexOf('&') >= 0) chunk = WebUtility.HtmlDecode(chunk);
            foreach (var ch in chunk)
            {
                if (char.IsWhiteSpace(ch) || char.IsControl(ch) || ch == ' ') { pendingSpace = text.Length > 0; continue; }
                if (pendingSpace) { text.Append(' '); pendingSpace = false; }
                text.Append(ch);
                if (text.Length >= MaxText) return;
            }
        }
        void Break() { if (text.Length > 0) pendingSpace = true; }

        while (i < n)
        {
            int lt = html.IndexOf('<', i);
            if (lt < 0) { if (skipTag is null) AddText(html.Substring(i)); break; }
            if (lt > i && skipTag is null) AddText(html.Substring(i, lt - i));
            i = lt;

            if (string.CompareOrdinal(html, i, "<!--", 0, 4) == 0)
            {
                int end = html.IndexOf("-->", i + 4, StringComparison.Ordinal);
                i = end < 0 ? n : end + 3;
                continue;
            }
            if (i + 1 < n && (html[i + 1] == '!' || html[i + 1] == '?'))
            {
                int end = html.IndexOf('>', i + 1);
                i = end < 0 ? n : end + 1;
                continue;
            }

            bool closing = i + 1 < n && html[i + 1] == '/';
            int nameStart = i + (closing ? 2 : 1);
            int j = nameStart;
            while (j < n && (char.IsAsciiLetterOrDigit(html[j]) || html[j] == '-' || html[j] == ':')) j++;
            if (j == nameStart)
            {
                // A "<" that doesn't start a tag ("a < b") is ordinary text.
                if (skipTag is null) AddText("<");
                i++;
                continue;
            }
            var name = html.Substring(nameStart, j - nameStart).ToLowerInvariant();

            // Find the ">" that ends the tag, honouring quoted attribute values (which may contain ">").
            int k = j;
            char quote = '\0';
            while (k < n && k - j < 8000)
            {
                char c = html[k];
                if (quote != '\0') { if (c == quote) quote = '\0'; }
                else if (c == '"' || c == '\'') quote = c;
                else if (c == '>') break;
                k++;
            }
            scanBudget -= k - j;
            if (scanBudget < 0) break;                                // hopeless markup: keep what has been read so far
            if (k >= n || html[k] != '>')
            {
                if (skipTag is null) AddText("<");                    // unterminated tag: treat the "<" as text and move on
                i++;
                continue;
            }
            var attrText = html.Substring(j, k - j);
            i = k + 1;
            bool selfClosing = attrText.EndsWith('/');

            // ---- inside a skipped subtree: follow nesting of the same tag, keep reading links, ignore everything else ----
            if (skipTag is not null)
            {
                if (closing)
                {
                    if (name == skipTag && --skipDepth == 0) skipTag = null;
                }
                else if (name == "script" || name == "style") i = SkipRaw(html, i, name);
                else
                {
                    if (name == skipTag && !selfClosing) skipDepth++;
                    if (name == "a" && rawLinks.Count < MaxLinks)
                    {
                        var attrs = ParseAttrs(attrText);
                        if (attrs.TryGetValue("href", out var href)) rawLinks.Add((href, IsNoFollow(attrs)));
                    }
                }
                continue;
            }

            if (closing)
            {
                if (!Inline.Contains(name)) Break();
                continue;
            }

            // ---- raw-text elements: their contents are not markup ----
            if (name == "script" || name == "style" || name == "textarea")
            {
                i = SkipRaw(html, i, name);
                if (name == "textarea") Break();
                continue;
            }
            if (name == "title" && !titleUnclosed)
            {
                int end = html.IndexOf("</title", i, StringComparison.OrdinalIgnoreCase);
                if (end < 0) titleUnclosed = true;
                var raw = end < 0 ? html.Substring(i, Math.Min(300, n - i)) : html.Substring(i, end - i);
                if (title.Length == 0) title = Collapse(WebUtility.HtmlDecode(raw), 200);
                if (end < 0) i += raw.Length;
                else { int gt = html.IndexOf('>', end); i = gt < 0 ? n : gt + 1; }
                continue;
            }

            // ---- tags whose attributes matter ----
            bool needAttrs = name is "a" or "meta" or "link" or "html" or "base"
                             || attrText.Contains("hidden", StringComparison.OrdinalIgnoreCase)
                             || (dropBoilerplate && attrText.Contains("role", StringComparison.OrdinalIgnoreCase));
            Dictionary<string, string>? a2 = needAttrs ? ParseAttrs(attrText) : null;

            switch (name)
            {
                case "html":
                    if (a2 is not null && a2.TryGetValue("lang", out var l) && lang.Length == 0) lang = l.Trim().ToLowerInvariant();
                    break;
                case "base":
                    if (a2 is not null && baseHref is null && a2.TryGetValue("href", out var bh)) baseHref = bh;
                    break;
                case "meta":
                    if (a2 is not null) ReadMeta(a2, ref description, ref ogTitle, ref noIndex, ref noFollow);
                    break;
                case "link":
                    if (a2 is not null && canonical is null && a2.TryGetValue("rel", out var rel)
                        && rel.Split(' ', StringSplitOptions.RemoveEmptyEntries).Any(r => r.Equals("canonical", StringComparison.OrdinalIgnoreCase))
                        && a2.TryGetValue("href", out var ch)) canonical = ch;
                    break;
                case "a":
                    if (a2 is not null && rawLinks.Count < MaxLinks && a2.TryGetValue("href", out var h)) rawLinks.Add((h, IsNoFollow(a2)));
                    break;
            }

            if (Void.Contains(name)) { Break(); continue; }

            bool skip = AlwaysSkipped.Contains(name)
                        || (dropBoilerplate && BoilerplateTags.Contains(name))
                        || (a2 is not null && (a2.ContainsKey("hidden") || IsTrue(a2, "aria-hidden")
                                               || (dropBoilerplate && a2.TryGetValue("role", out var role) && (role is "navigation" or "contentinfo" or "complementary"))));
            if (skip)
            {
                if (!selfClosing) { skipTag = name; skipDepth = 1; }
                continue;
            }
            if (!Inline.Contains(name)) Break();
        }

        var baseUri = pageUrl;
        if (baseHref is not null && Uri.TryCreate(pageUrl, baseHref, out var b) && (b.Scheme == Uri.UriSchemeHttp || b.Scheme == Uri.UriSchemeHttps)) baseUri = b;

        var links = new List<ExtractedLink>();
        var seen = new HashSet<string>(StringComparer.Ordinal);
        foreach (var (href, nofollow) in rawLinks)
        {
            var h = href.Trim();
            if (h.Length == 0 || h[0] == '#' || h.Length > 2000) continue;
            if (!Uri.TryCreate(baseUri, h, out var abs)) continue;
            if (abs.Scheme != Uri.UriSchemeHttp && abs.Scheme != Uri.UriSchemeHttps) continue;
            var clean = abs.GetLeftPart(UriPartial.Query);
            if (seen.Add(clean)) links.Add(new ExtractedLink(clean, nofollow));
            else if (!nofollow)
            {
                // The same address linked twice, once with nofollow: a plain link wins.
                int at = links.FindIndex(x => x.Url == clean);
                if (at >= 0 && links[at].NoFollow) links[at] = new ExtractedLink(clean, false);
            }
        }

        var page = new ExtractedPage
        {
            Title = title.Length > 0 ? title : Collapse(ogTitle, 200),
            Description = Collapse(description, 400),
            Text = text.ToString().Trim(),
            Lang = lang.Length > 12 ? lang[..12] : lang,
            Canonical = canonical,
            NoIndex = noIndex,
            NoFollow = noFollow,
            Links = links,
        };
        return (page, skipTag is not null);
    }

    private static void ReadMeta(Dictionary<string, string> a, ref string description, ref string ogTitle, ref bool noIndex, ref bool noFollow)
    {
        a.TryGetValue("name", out var name);
        if (string.IsNullOrEmpty(name)) a.TryGetValue("property", out name);
        a.TryGetValue("content", out var content);
        if (string.IsNullOrEmpty(name) || content is null) return;
        switch (name.ToLowerInvariant())
        {
            case "description":
            case "og:description":
                if (description.Length == 0) description = content;
                break;
            case "og:title":
                if (ogTitle.Length == 0) ogTitle = content;
                break;
            case "robots":
            case "wiisbrowsingbot":
                foreach (var token in content.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
                {
                    var t = token.ToLowerInvariant();
                    if (t == "noindex" || t == "none") noIndex = true;
                    if (t == "nofollow" || t == "none") noFollow = true;
                }
                break;
        }
    }

    private static bool IsNoFollow(Dictionary<string, string> a) =>
        a.TryGetValue("rel", out var rel)
        && (rel.Contains("nofollow", StringComparison.OrdinalIgnoreCase) || rel.Contains("ugc", StringComparison.OrdinalIgnoreCase) || rel.Contains("sponsored", StringComparison.OrdinalIgnoreCase));

    private static bool IsTrue(Dictionary<string, string> a, string key) =>
        a.TryGetValue(key, out var v) && v.Trim().Equals("true", StringComparison.OrdinalIgnoreCase);

    /// <summary>Position just after the closing tag of a raw-text element (script, style, textarea), or the end of the document.</summary>
    private static int SkipRaw(string html, int from, string name)
    {
        int end = html.IndexOf("</" + name, from, StringComparison.OrdinalIgnoreCase);
        if (end < 0) return html.Length;
        int gt = html.IndexOf('>', end);
        return gt < 0 ? html.Length : gt + 1;
    }

    private static string Collapse(string s, int max)
    {
        var sb = new StringBuilder(Math.Min(s.Length, max));
        bool space = false;
        foreach (var ch in s)
        {
            if (char.IsWhiteSpace(ch) || char.IsControl(ch)) { space = sb.Length > 0; continue; }
            if (space) { sb.Append(' '); space = false; }
            sb.Append(ch);
            if (sb.Length >= max) break;
        }
        return sb.ToString().Trim();
    }

    /// <summary>Reads the attributes of one tag. Names are case-insensitive; values are entity-decoded; the first of a repeated name wins.</summary>
    internal static Dictionary<string, string> ParseAttrs(string s)
    {
        var d = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        int i = 0, n = s.Length;
        while (i < n)
        {
            while (i < n && (char.IsWhiteSpace(s[i]) || s[i] == '/')) i++;
            int ns = i;
            while (i < n && !char.IsWhiteSpace(s[i]) && s[i] != '=' && s[i] != '/') i++;
            if (i == ns) { i++; continue; }
            var name = s.Substring(ns, i - ns);
            while (i < n && char.IsWhiteSpace(s[i])) i++;
            string val = "";
            if (i < n && s[i] == '=')
            {
                i++;
                while (i < n && char.IsWhiteSpace(s[i])) i++;
                if (i < n && (s[i] == '"' || s[i] == '\''))
                {
                    char q = s[i++];
                    int vs = i;
                    while (i < n && s[i] != q) i++;
                    val = s.Substring(vs, i - vs);
                    if (i < n) i++;
                }
                else
                {
                    int vs = i;
                    while (i < n && !char.IsWhiteSpace(s[i])) i++;
                    val = s.Substring(vs, i - vs);
                }
            }
            if (!d.ContainsKey(name)) d[name] = val.IndexOf('&') >= 0 ? WebUtility.HtmlDecode(val) : val;
        }
        return d;
    }
}
