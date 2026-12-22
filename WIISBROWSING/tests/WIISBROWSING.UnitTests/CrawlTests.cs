using System.Net;
using WIISBROWSING.Core.Crawl;

namespace WIISBROWSING.UnitTests;

// WIISB Search's own web index: robots.txt, HTML reading, address rules, the index itself, and the crawler run against a pretend web
// (no network is ever touched; the clock is a number the tests move forward by hand).

public class RobotsTxtTests
{
    private const string Agent = "WIISBROWSINGBot";

    [Fact]
    public void A_missing_or_empty_file_allows_everything_and_DisallowAll_allows_nothing()
    {
        Assert.True(RobotsTxt.Parse(null, Agent).IsAllowed("/anything"));
        Assert.True(RobotsTxt.Parse("   \n  ", Agent).IsAllowed("/x?y=1"));
        Assert.True(RobotsTxt.AllowAll.IsAllowed("/"));
        Assert.False(RobotsTxt.DisallowAll.IsAllowed("/"));
        Assert.False(RobotsTxt.DisallowAll.IsAllowed("/page"));
        Assert.True(RobotsTxt.DisallowAll.IsAllowed("/robots.txt"));      // the rules file itself is always readable
    }

    [Fact]
    public void The_group_naming_this_crawler_beats_the_star_group()
    {
        const string text = "User-agent: *\nDisallow: /private/\n\nUser-agent: WIISBROWSINGBot\nDisallow: /bot-only/\n";
        var mine = RobotsTxt.Parse(text, Agent);
        Assert.True(mine.IsAllowed("/private/page"));        // the star group doesn't apply to a crawler with its own group
        Assert.False(mine.IsAllowed("/bot-only/page"));

        var other = RobotsTxt.Parse(text, "SomeOtherBot");
        Assert.False(other.IsAllowed("/private/page"));
        Assert.True(other.IsAllowed("/bot-only/page"));
    }

    [Fact]
    public void Groups_for_the_same_crawler_are_merged_and_stacked_user_agent_lines_share_rules()
    {
        var merged = RobotsTxt.Parse("User-agent: wiisbrowsingbot\nDisallow: /a/\n\nUser-agent: WIISBROWSINGBOT\nDisallow: /b/\n", Agent);
        Assert.False(merged.IsAllowed("/a/x"));
        Assert.False(merged.IsAllowed("/b/x"));
        Assert.True(merged.IsAllowed("/c/x"));

        var stacked = RobotsTxt.Parse("User-agent: OtherBot\nUser-agent: wiisbrowsingbot\nDisallow: /shared/\n", Agent);
        Assert.False(stacked.IsAllowed("/shared/x"));
    }

    [Fact]
    public void The_longest_rule_wins_and_Allow_wins_a_tie()
    {
        var longest = RobotsTxt.Parse("User-agent: *\nDisallow: /docs/\nAllow: /docs/public/\n", Agent);
        Assert.False(longest.IsAllowed("/docs/internal"));
        Assert.True(longest.IsAllowed("/docs/public/page"));

        var tie1 = RobotsTxt.Parse("User-agent: *\nDisallow: /page\nAllow: /page\n", Agent);
        var tie2 = RobotsTxt.Parse("User-agent: *\nAllow: /page\nDisallow: /page\n", Agent);
        Assert.True(tie1.IsAllowed("/page"));
        Assert.True(tie2.IsAllowed("/page"));
    }

    [Fact]
    public void Wildcards_and_the_end_anchor_work()
    {
        var r = RobotsTxt.Parse("User-agent: *\nDisallow: /*.pdf$\nDisallow: /search*q=\n", Agent);
        Assert.False(r.IsAllowed("/files/a.pdf"));
        Assert.True(r.IsAllowed("/files/a.pdf?download=1"));      // "$" means the address must end there
        Assert.True(r.IsAllowed("/files/a.pdf.html"));
        Assert.False(r.IsAllowed("/search?q=cats"));
        Assert.True(r.IsAllowed("/search?page=2"));
        Assert.True(r.IsAllowed("/searching"));
    }

    [Fact]
    public void An_empty_Disallow_comments_and_Windows_line_endings_are_understood()
    {
        var open = RobotsTxt.Parse("# everyone is welcome\r\nUser-agent: * # all\r\nDisallow:\r\n", Agent);
        Assert.True(open.IsAllowed("/anything"));

        var commented = RobotsTxt.Parse("User-agent: *\r\nDisallow: /tmp/   # scratch files\r\n", Agent);
        Assert.False(commented.IsAllowed("/tmp/x"));
        Assert.True(commented.IsAllowed("/temp/x"));
    }

    [Fact]
    public void Rules_before_any_user_agent_line_and_junk_patterns_are_ignored()
    {
        var r = RobotsTxt.Parse("Disallow: /orphan/\nUser-agent: *\nDisallow: nonsense\nDisallow: /real/\n", Agent);
        Assert.True(r.IsAllowed("/orphan/x"));
        Assert.True(r.IsAllowed("/nonsense"));
        Assert.False(r.IsAllowed("/real/x"));
    }

    [Fact]
    public void Crawl_delay_and_sitemaps_are_read()
    {
        var r = RobotsTxt.Parse("User-agent: *\nCrawl-delay: 10\nDisallow: /x\nSitemap: https://example.com/sitemap.xml\n", Agent);
        Assert.Equal(10_000, r.CrawlDelayMs);
        Assert.Equal(new[] { "https://example.com/sitemap.xml" }, r.Sitemaps);
        Assert.Null(RobotsTxt.Parse("User-agent: *\nDisallow: /x\n", Agent).CrawlDelayMs);
    }
}

public class HtmlExtractorTests
{
    private static ExtractedPage Read(string html, string url = "https://example.com/dir/page") => HtmlExtractor.Extract(html, new Uri(url));

    [Fact]
    public void Title_description_language_canonical_text_and_links_are_read()
    {
        var page = Read("""
            <html lang="EN"><head><title> My   Page &amp; more </title>
            <meta name="description" content="A short description">
            <link rel="canonical" href="/canonical-page">
            <script>var x = "<a href='/not-a-link'>";</script>
            <style>p{color:red}</style></head>
            <body><nav><a href="/menu">Menu</a> Home About</nav>
            <h1>Hello</h1><p>First paragraph with <b>bold</b>text and <a href="/about">about us</a>.</p>
            <p>Second<br>line</p>
            <footer>Copyright junk</footer></body></html>
            """);
        Assert.Equal("My Page & more", page.Title);
        Assert.Equal("A short description", page.Description);
        Assert.Equal("en", page.Lang);
        Assert.Equal("/canonical-page", page.Canonical);
        Assert.Equal("Hello First paragraph with boldtext and about us. Second line", page.Text);
        Assert.Equal(new[] { "https://example.com/menu", "https://example.com/about" }, page.Links.Select(l => l.Url).ToArray());
        Assert.False(page.NoIndex);
        Assert.False(page.NoFollow);
    }

    [Fact]
    public void Scripts_styles_comments_hidden_parts_and_noscript_are_not_text()
    {
        var page = Read("""
            <p>Visible</p><!-- <p>comment</p> --><script>document.write("<p>script</p>")</script>
            <div hidden>hidden text</div><div aria-hidden="true">aria text</div><noscript>no script text</noscript>
            <textarea>typed text</textarea><style>.a{}</style><p>Also visible</p>
            """);
        Assert.Equal("Visible Also visible", page.Text);
    }

    [Fact]
    public void Entities_are_decoded_and_a_bare_less_than_sign_is_just_text()
    {
        Assert.Equal("a < b & c © d", Read("<p>a &lt; b &amp; c &#169; d</p>").Text);
        Assert.Equal("1 < 2 and 3 > 2", Read("<p>1 < 2 and 3 > 2</p>").Text);
    }

    [Fact]
    public void Robots_meta_tags_are_read()
    {
        Assert.True(Read("""<meta name="robots" content="noindex, nofollow"><p>x</p>""").NoIndex);
        Assert.True(Read("""<meta name="robots" content="noindex, nofollow"><p>x</p>""").NoFollow);
        var onlyNoIndex = Read("""<meta name="robots" content="noindex"><p>x</p>""");
        Assert.True(onlyNoIndex.NoIndex);
        Assert.False(onlyNoIndex.NoFollow);
        Assert.True(Read("""<meta name="WIISBROWSINGBot" content="none"><p>x</p>""").NoIndex);
        Assert.False(Read("""<meta name="googlebot" content="noindex"><p>x</p>""").NoIndex);      // meant for another crawler
    }

    [Fact]
    public void Links_resolve_against_base_and_drop_fragments_and_other_schemes()
    {
        var page = Read("""
            <base href="https://cdn.example.org/base/">
            <a href="rel/page?x=1#frag">one</a><a href="#top">skip</a><a href="mailto:a@b.c">mail</a>
            <a href="javascript:void(0)">js</a><a rel="nofollow" href="/nf">nf</a><a href="/dup">d</a><a href="/dup" rel="nofollow">d2</a>
            <a href="/x" rel="nofollow">x1</a><a href="/x">x2</a><a href="/ugc" rel="ugc">u</a>
            """);
        var byUrl = page.Links.ToDictionary(l => l.Url, l => l.NoFollow);
        Assert.Equal(new[]
        {
            "https://cdn.example.org/base/rel/page?x=1", "https://cdn.example.org/nf", "https://cdn.example.org/dup", "https://cdn.example.org/x", "https://cdn.example.org/ugc",
        }, page.Links.Select(l => l.Url).ToArray());
        Assert.False(byUrl["https://cdn.example.org/base/rel/page?x=1"]);
        Assert.True(byUrl["https://cdn.example.org/nf"]);
        Assert.False(byUrl["https://cdn.example.org/dup"]);      // linked once plainly: a plain link wins
        Assert.False(byUrl["https://cdn.example.org/x"]);        // nofollow first, plain second: still plain
        Assert.True(byUrl["https://cdn.example.org/ugc"]);
    }

    [Fact]
    public void A_navigation_block_that_is_never_closed_does_not_swallow_the_page()
    {
        var page = Read("<html><body><nav><a href=\"/a\">A</a>\n<h1>Welcome</h1><p>This page has a long body of readable content that follows a navigation element "
                        + "which the author never closed, so a naive reader would lose every word of it, and it is far too useful to throw away like that.</p></body></html>");
        Assert.Contains("readable content", page.Text);
    }

    [Fact]
    public void Open_graph_title_is_used_when_there_is_no_title_element()
    {
        Assert.Equal("Shared title", Read("""<meta property="og:title" content="Shared title"><p>text</p>""").Title);
    }

    [Theory]
    [InlineData("")]
    [InlineData("<<<>>>")]
    [InlineData("<a href=\"unterminated")]
    [InlineData("<p")]
    [InlineData("<!-- never closed")]
    [InlineData("<script>never closed")]
    [InlineData("<title>never closed <title>again <title>and again")]
    [InlineData("<div hidden><div><div>never closed")]
    public void Broken_markup_never_throws(string html)
    {
        Assert.Null(Record.Exception(() => Read(html)));
    }

    [Fact]
    public void Huge_and_hostile_pages_are_cut_down_and_do_not_throw()
    {
        var deep = string.Concat(Enumerable.Repeat("<div>", 20_000)) + "deep text" + string.Concat(Enumerable.Repeat("</div>", 20_000));
        Assert.Contains("deep text", Read(deep).Text);

        var longText = "<p>" + string.Concat(Enumerable.Repeat("word ", 40_000)) + "</p>";
        Assert.True(Read(longText).Text.Length <= HtmlExtractor.MaxText + 8);

        var manyLinks = string.Concat(Enumerable.Range(0, 3000).Select(i => $"<a href=\"/p{i}\">x</a>"));
        Assert.Equal(HtmlExtractor.MaxLinks, Read(manyLinks).Links.Count);

        Assert.Null(Record.Exception(() => Read(string.Concat(Enumerable.Repeat("<a ", 100_000)))));
        Assert.Null(Record.Exception(() => Read(string.Concat(Enumerable.Repeat("<title>", 100_000)))));
    }
}

public class CrawlUrlTests
{
    private static string? Prepare(string raw, string? baseUrl = null) =>
        CrawlUrl.TryPrepare(raw, baseUrl is null ? null : new Uri(baseUrl), out var url) ? url : null;

    [Fact]
    public void Addresses_get_one_canonical_spelling()
    {
        Assert.Equal("https://example.com/", Prepare("https://example.com"));
        Assert.Equal("https://example.com/x/a/b?id=5", Prepare("../a/b?utm_source=x&id=5#frag", "https://Example.com/x/y/z"));
        Assert.Equal("http://www.example.com/a/b/c.html", Prepare("http://WWW.Example.com/a/b/c.html"));
        Assert.Equal("https://example.com/blog/2024/my-long-article-title-about-things", Prepare("https://example.com/blog/2024/my-long-article-title-about-things"));
        Assert.Equal("https://example.com/p?page=2", Prepare("https://example.com/p?gclid=abc&page=2&fbclid=zzz"));
    }

    [Theory]
    [InlineData("ftp://example.com/")]
    [InlineData("mailto:someone@example.com")]
    [InlineData("https://user:pw@example.com/")]
    [InlineData("https://example.com:8443/")]
    [InlineData("https://localhost/")]
    [InlineData("https://192.168.1.10/")]
    [InlineData("https://10.0.0.1/x")]
    [InlineData("https://[::1]/")]
    [InlineData("https://intranet.corp/x")]
    [InlineData("https://router.local/")]
    [InlineData("https://example.com/file.pdf")]
    [InlineData("https://example.com/photo.JPG")]
    [InlineData("https://example.com/a/b/a/b/a/b")]
    [InlineData("https://example.com/share/3f2b8c1a-9d4e-4b7a-8c1d-2e5f6a7b8c9d")]
    [InlineData("https://example.com/doc/Zx9aB3kQ7mP2vL8nR5tY1")]
    [InlineData("https://example.com/?token=abc")]
    [InlineData("https://example.com/page?session=1")]
    [InlineData("https://example.com/page?email=a@b.c")]
    [InlineData("https://example.com/page?redirect=https://other.example.net")]
    [InlineData("https://example.com/page?ref=3f2b8c1a-9d4e-4b7a-8c1d-2e5f6a7b8c9d")]
    [InlineData("https://example.com/?a=1&b=2&c=3&d=4")]
    public void Addresses_the_crawler_must_not_touch_are_refused(string raw)
    {
        Assert.Null(Prepare(raw));
    }

    [Fact]
    public void Over_long_addresses_are_refused()
    {
        Assert.Null(Prepare("https://example.com/" + new string('a', 400)));
        Assert.Null(Prepare("https://example.com/p?q=" + new string('a', 150)));
        Assert.Null(Prepare(null!));
        Assert.Null(Prepare("   "));
    }

    [Fact]
    public void Secret_looking_pieces_are_recognised_without_catching_ordinary_words()
    {
        Assert.False(CrawlUrl.LooksLikeSecret("short"));
        Assert.True(CrawlUrl.LooksLikeSecret("3f2b8c1a-9d4e-4b7a-8c1d-2e5f6a7b8c9d"));
        Assert.True(CrawlUrl.LooksLikeSecret("abcdefghij1234567890ABCDE"));
        Assert.False(CrawlUrl.LooksLikeSecret("hello-world-this-is-a-plain-sentence-slug"));
        Assert.False(CrawlUrl.LooksLikeSecret("internationalizationandlocalization"));      // letters only
        Assert.False(CrawlUrl.LooksLikeSecret("12345678901234567890123"));                  // digits only
    }

    [Fact]
    public void Only_real_public_looking_host_names_pass()
    {
        Assert.True(CrawlUrl.IsPublicHostName("example.com"));
        Assert.True(CrawlUrl.IsPublicHostName("sub.domain.example.co.uk"));
        Assert.True(CrawlUrl.IsPublicHostName("xn--bcher-kva.example.org"));
        Assert.False(CrawlUrl.IsPublicHostName("localhost"));
        Assert.False(CrawlUrl.IsPublicHostName("a"));
        Assert.False(CrawlUrl.IsPublicHostName("-bad.com"));
        Assert.False(CrawlUrl.IsPublicHostName("exa_mple.com"));
        Assert.False(CrawlUrl.IsPublicHostName("8.8.8.8"));
        Assert.False(CrawlUrl.IsPublicHostName("host.internal"));
        Assert.False(CrawlUrl.IsPublicHostName("x.onion"));
    }

    [Fact]
    public void RootOf_gives_the_front_page_of_the_site()
    {
        Assert.Equal("https://sub.example.com/", CrawlUrl.RootOf("https://Sub.Example.com/a/b?x=1"));
        Assert.Equal("http://example.com/", CrawlUrl.RootOf("http://example.com/z"));
        Assert.Equal("", CrawlUrl.RootOf("ftp://example.com/"));
        Assert.Equal("", CrawlUrl.RootOf("https://example.com:8080/"));
        Assert.Equal("", CrawlUrl.RootOf("not an address"));
    }
}

public class IpGuardTests
{
    [Theory]
    [InlineData("8.8.8.8")]
    [InlineData("1.1.1.1")]
    [InlineData("93.184.216.34")]
    [InlineData("172.15.255.255")]
    [InlineData("172.32.0.1")]
    [InlineData("100.63.255.255")]
    [InlineData("100.128.0.1")]
    [InlineData("2606:4700:4700::1111")]
    [InlineData("2a00:1450:4001:81b::200e")]
    public void Public_addresses_pass(string ip) => Assert.True(IpGuard.IsPublic(IPAddress.Parse(ip)));

    [Theory]
    [InlineData("0.0.0.0")]
    [InlineData("127.0.0.1")]
    [InlineData("10.1.2.3")]
    [InlineData("172.16.0.1")]
    [InlineData("172.31.255.255")]
    [InlineData("192.168.0.1")]
    [InlineData("169.254.169.254")]
    [InlineData("100.64.0.1")]
    [InlineData("198.18.0.1")]
    [InlineData("192.0.2.5")]
    [InlineData("203.0.113.9")]
    [InlineData("224.0.0.1")]
    [InlineData("255.255.255.255")]
    [InlineData("::")]
    [InlineData("::1")]
    [InlineData("fe80::1")]
    [InlineData("fc00::1")]
    [InlineData("fd12:3456::1")]
    [InlineData("ff02::1")]
    [InlineData("2001:db8::1")]
    [InlineData("::ffff:10.0.0.1")]
    [InlineData("::ffff:127.0.0.1")]
    [InlineData("::ffff:169.254.169.254")]
    public void Local_private_reserved_and_mapped_addresses_are_refused(string ip) => Assert.False(IpGuard.IsPublic(IPAddress.Parse(ip)));
}

public class CrawlSeedsTests
{
    [Theory]
    [InlineData("example.com", "https://example.com/")]
    [InlineData("  www.example.org  ", "https://www.example.org/")]
    [InlineData("https://Example.com/docs/x?y=1", "https://example.com/")]
    [InlineData("http://example.net/page", "http://example.net/")]
    public void A_typed_site_becomes_its_front_page(string typed, string expected)
    {
        Assert.True(CrawlSeeds.TryParseSite(typed, out var root));
        Assert.Equal(expected, root);
    }

    [Theory]
    [InlineData("")]
    [InlineData("   ")]
    [InlineData("localhost")]
    [InlineData("192.168.1.1")]
    [InlineData("not a site")]
    [InlineData("ftp://example.com")]
    [InlineData("javascript:alert(1)")]
    [InlineData("http://example.com:8080")]
    public void Things_that_are_not_public_sites_are_refused(string typed)
    {
        Assert.False(CrawlSeeds.TryParseSite(typed, out var root));
        Assert.Equal("", root);
    }

    [Fact]
    public void Only_front_pages_are_queued_from_bookmarks_and_history()
    {
        using var ix = WebIndex.OpenInMemory();
        var added = CrawlSeeds.AddSites(ix, new[]
        {
            "https://a.example.org/private/path?x=1", "https://a.example.org/other", "https://b.example.org/", "https://localhost/", "not a url",
        }, CrawlSeeds.ProfilePriority);
        Assert.Equal(2, added);
        Assert.True(ix.Knows("https://a.example.org/"));
        Assert.True(ix.Knows("https://b.example.org/"));
        Assert.False(ix.Knows("https://a.example.org/private/path?x=1"));
        Assert.Equal(2, ix.QueuedCount());
    }

    [Fact]
    public void Sites_taken_from_history_leave_the_queue_with_the_history_but_bookmarked_and_typed_ones_stay()
    {
        using var ix = WebIndex.OpenInMemory();
        CrawlSeeds.AddSites(ix, new[] { "https://typed.example.org/" }, CrawlSeeds.UserPriority);
        CrawlSeeds.AddSites(ix, new[] { "https://bookmarked.example.org/page" }, CrawlSeeds.ProfilePriority);
        CrawlSeeds.AddSites(ix, new[] { "https://often-visited.example.org/page" }, CrawlSeeds.ProfilePriority, CrawlOrigin.Visit);
        ix.ClearQueue();
        Assert.True(ix.Knows("https://typed.example.org/"));
        Assert.True(ix.Knows("https://bookmarked.example.org/"));
        Assert.False(ix.Knows("https://often-visited.example.org/"));
    }

    [Fact]
    public void Links_of_a_page_you_read_are_queued_and_count_as_votes_from_other_sites()
    {
        using var ix = WebIndex.OpenInMemory();
        var added = CrawlSeeds.FromVisit(ix, "https://news.example.com/story", new[]
        {
            "https://other.example.org/a", "https://other.example.org/a?utm_source=feed", "https://news.example.com/story2", "https://x.example.net/?token=1",
        });
        Assert.Equal(2, added);                                                          // the duplicate spelling and the token link are not counted
        Assert.Equal(1, ix.InHostsOf("https://other.example.org/a"));                    // a link from another site is a vote
        Assert.Equal(0, ix.InHostsOf("https://news.example.com/story2"));                // a link from the same site is not
        Assert.False(ix.Knows("https://x.example.net/"));
    }

    [Fact]
    public void One_page_adds_at_most_sixty_links()
    {
        using var ix = WebIndex.OpenInMemory();
        var links = Enumerable.Range(0, 100).Select(i => $"https://t{i}.example.org/").ToArray();
        Assert.Equal(CrawlSeeds.MaxLinksPerVisit, CrawlSeeds.FromVisit(ix, "https://news.example.com/story", links));
    }
}

public class WebIndexTests
{
    private const string Rust = "Rust is a systems programming language focused on safety, speed and concurrency. It has no garbage collector and guarantees memory safety for everyone.";

    private static CrawlRow Take(WebIndex ix, long now = 1_000, IReadOnlyCollection<string>? cooling = null) =>
        ix.PickNext(now, cooling ?? Array.Empty<string>(), 100, false)!;

    private static void Store(WebIndex ix, CrawlRow row, string title, string text, string hash = "") =>
        ix.StorePage(new PageToStore(row.Id, title, row.Host, text, "en", hash, 200, "", "", 1_000, 5_000));

    [Fact]
    public void The_queue_hands_out_the_most_important_address_first_and_skips_resting_hosts()
    {
        using var ix = WebIndex.OpenInMemory();
        Assert.Equal(1, ix.Enqueue(new[] { "https://low.example.org/" }, 0, 1, CrawlOrigin.Seed, null));
        Assert.Equal(1, ix.Enqueue(new[] { "https://high.example.org/" }, 0, 50, CrawlOrigin.Seed, null));
        Assert.Equal(0, ix.Enqueue(new[] { "https://high.example.org/" }, 0, 50, CrawlOrigin.Seed, null));       // already known
        Assert.Equal(2, ix.QueuedCount());

        Assert.Equal("https://high.example.org/", Take(ix).Url);
        Assert.Equal("https://low.example.org/", Take(ix, cooling: new[] { "high.example.org" }).Url);
        Assert.Null(ix.PickNext(1_000, new[] { "high.example.org", "low.example.org" }, 100, false));
    }

    [Fact]
    public void A_blocked_host_is_left_alone_until_the_block_ends()
    {
        using var ix = WebIndex.OpenInMemory();
        ix.Enqueue(new[] { "https://slow.example.org/" }, 0, 1, CrawlOrigin.Seed, null);
        ix.BlockHost("slow.example.org", 10_000);
        Assert.Null(ix.PickNext(5_000, Array.Empty<string>(), 100, false));
        Assert.Equal("https://slow.example.org/", ix.PickNext(20_000, Array.Empty<string>(), 100, false)!.Url);
        Assert.Equal(10_000, ix.BlockedUntil("slow.example.org"));
    }

    [Fact]
    public void A_site_cannot_fill_the_queue()
    {
        using var ix = WebIndex.OpenInMemory();
        var urls = Enumerable.Range(0, WebIndex.MaxUrlsPerHost + 50).Select(i => $"https://big.example.org/p{i}").ToArray();
        Assert.Equal(WebIndex.MaxUrlsPerHost, ix.Enqueue(urls, 1, 1, CrawlOrigin.Crawl, null));
    }

    [Fact]
    public void Stored_pages_are_found_by_body_title_and_host_with_snippets()
    {
        using var ix = WebIndex.OpenInMemory();
        ix.Enqueue(new[] { "https://doc.rust-lang.org/book/" }, 0, 5, CrawlOrigin.Seed, null);
        var row = Take(ix);
        Store(ix, row, "The Rust Book", Rust);

        Assert.True(ix.HasPage("https://doc.rust-lang.org/book/"));
        Assert.Equal(1, ix.PageCount());
        var hit = ix.Search("garbage collector").Single();
        Assert.Equal("https://doc.rust-lang.org/book/", hit.Url);
        Assert.Equal("The Rust Book", hit.Title);
        Assert.Contains('\u0001', hit.Snippet);                       // the matched words are marked
        Assert.Equal("https://doc.rust-lang.org/book/", ix.Search("rust-lang").First().Url);   // host
        Assert.Equal("https://doc.rust-lang.org/book/", ix.Search("program").First().Url);     // prefix of the last word
        Assert.Empty(ix.Search("kubernetes"));
        Assert.Empty(ix.Search("   "));
    }

    [Fact]
    public void A_stored_page_is_checked_again_only_when_it_is_due()
    {
        using var ix = WebIndex.OpenInMemory();
        ix.Enqueue(new[] { "https://a.example.org/" }, 0, 5, CrawlOrigin.Seed, null);
        Store(ix, Take(ix), "Title", Rust);
        Assert.Null(ix.PickNext(2_000, Array.Empty<string>(), 100, false));                                   // due at 5,000
        Assert.Equal("https://a.example.org/", ix.PickNext(6_000, Array.Empty<string>(), 100, true)!.Url);   // a re-check, even when the index is full
    }

    [Fact]
    public void A_title_match_outranks_a_body_only_match()
    {
        using var ix = WebIndex.OpenInMemory();
        ix.Enqueue(new[] { "https://body.example.org/", "https://title.example.org/" }, 0, 5, CrawlOrigin.Seed, null);
        var first = Take(ix);
        var second = Take(ix, cooling: new[] { first.Host });
        var (bodyRow, titleRow) = first.Host == "body.example.org" ? (first, second) : (second, first);
        Store(ix, bodyRow, "Weekly notes", "Today we talked a lot about espresso machines and how grinders matter for espresso quality in the cup every morning.");
        Store(ix, titleRow, "Espresso", "A short page about coffee preparation and what to buy for your kitchen at home.");
        Assert.Equal("https://title.example.org/", ix.Search("espresso")[0].Url);
    }

    [Fact]
    public void A_page_many_sites_link_to_ranks_above_an_equally_good_page_nobody_links_to()
    {
        using var ix = WebIndex.OpenInMemory();
        const string popular = "https://popular.example.org/", lonely = "https://lonely.example.org/";
        ix.Enqueue(new[] { popular, lonely }, 0, 5, CrawlOrigin.Seed, null);
        foreach (var from in new[] { "one.example.net", "two.example.net", "three.example.net" })
            ix.Enqueue(new[] { popular }, 1, 1, CrawlOrigin.Visit, from);
        Assert.Equal(3, ix.InHostsOf(popular));
        ix.Enqueue(new[] { popular }, 1, 1, CrawlOrigin.Visit, "one.example.net");                          // the same site again is not a second vote
        Assert.Equal(3, ix.InHostsOf(popular));

        for (int i = 0; i < 2; i++)
        {
            var row = ix.PickNext(1_000, Array.Empty<string>(), 100, false)!;
            Store(ix, row, "Espresso guide", "Everything about espresso: grinders, tamping, water and the machines that make a good cup.");
        }
        var hits = ix.Search("espresso");
        Assert.Equal(2, hits.Count);
        Assert.Equal(popular, hits[0].Url);
    }

    [Fact]
    public void Forgetting_a_page_removes_it_and_keeps_it_from_coming_back()
    {
        using var ix = WebIndex.OpenInMemory();
        const string url = "https://a.example.org/page";
        ix.Enqueue(new[] { url }, 0, 5, CrawlOrigin.Seed, null);
        Store(ix, Take(ix), "Title", Rust);
        Assert.True(ix.Forget(url));
        Assert.False(ix.HasPage(url));
        Assert.Empty(ix.Search("rust"));
        Assert.Equal(CrawlState.Forgotten, ix.StateOf(url));

        Assert.Equal(0, ix.Enqueue(new[] { url }, 0, 5, CrawlOrigin.Seed, null));                    // links to it don't revive it
        Assert.Null(ix.PickNext(99_999_999, Array.Empty<string>(), 100, false));
        Assert.False(ix.Forget("https://never.example.org/seen"));

        ix.Requeue(url, 100);                                                                        // but the user asking for it by hand does
        Assert.Equal(CrawlState.Queued, ix.StateOf(url));
        Assert.Equal(url, ix.PickNext(1_000, Array.Empty<string>(), 100, false)!.Url);
    }

    [Fact]
    public void Clearing_history_drops_queued_browsing_but_keeps_what_the_user_asked_for()
    {
        using var ix = WebIndex.OpenInMemory();
        ix.Enqueue(new[] { "https://seed.example.org/" }, 0, 5, CrawlOrigin.Seed, null);
        ix.Enqueue(new[] { "https://visit.example.org/" }, 1, 5, CrawlOrigin.Visit, "x.example.net");
        ix.Enqueue(new[] { "https://crawl.example.org/" }, 2, 5, CrawlOrigin.Crawl, null);
        ix.ClearQueue();
        Assert.Equal(1, ix.QueuedCount());
        Assert.True(ix.Knows("https://seed.example.org/"));
    }

    [Fact]
    public void Clear_empties_everything()
    {
        using var ix = WebIndex.OpenInMemory();
        ix.Enqueue(new[] { "https://a.example.org/" }, 0, 5, CrawlOrigin.Seed, null);
        Store(ix, Take(ix), "Title", Rust);
        ix.SaveRobots("a.example.org", "User-agent: *", 1);
        ix.Clear();
        Assert.Equal(0, ix.PageCount());
        Assert.Equal(0, ix.QueuedCount());
        Assert.Empty(ix.Search("rust"));
        Assert.Null(ix.GetRobots("a.example.org"));
        Assert.Equal(0, ix.Stats().Pages);
    }

    [Fact]
    public void Robots_text_is_kept_per_host()
    {
        using var ix = WebIndex.OpenInMemory();
        Assert.Null(ix.GetRobots("a.example.org"));
        ix.SaveRobots("a.example.org", "User-agent: *\nDisallow: /x", 123);
        ix.SaveRobots("a.example.org", "User-agent: *\nDisallow: /y", 456);
        var stored = ix.GetRobots("a.example.org")!.Value;
        Assert.Equal("User-agent: *\nDisallow: /y", stored.Text);
        Assert.Equal(456, stored.At);
    }

    [Fact]
    public void The_index_survives_closing_and_a_damaged_file_is_replaced()
    {
        var dir = Path.Combine(Path.GetTempPath(), "wiisb-webindex-" + Guid.NewGuid().ToString("N"));
        try
        {
            var file = Path.Combine(dir, "webindex.db");
            using (var ix = WebIndex.Open(file))
            {
                ix.Enqueue(new[] { "https://a.example.org/" }, 0, 5, CrawlOrigin.Seed, null);
                Store(ix, Take(ix), "Title", Rust);
            }
            using (var again = WebIndex.Open(file))
            {
                Assert.Equal(1, again.PageCount());
                Assert.Single(again.Search("garbage"));
            }

            File.WriteAllText(file, new string('x', 4096));
            foreach (var extra in new[] { file + "-wal", file + "-shm" }) if (File.Exists(extra)) File.Delete(extra);
            using (var fresh = WebIndex.Open(file))
            {
                Assert.Equal(0, fresh.PageCount());
                Assert.Equal(1, fresh.Enqueue(new[] { "https://b.example.org/" }, 0, 5, CrawlOrigin.Seed, null));
            }
            Assert.Single(Directory.GetFiles(dir, "webindex.db.broken-*"));
        }
        finally
        {
            try { Directory.Delete(dir, true); } catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        }
    }
}

/// <summary>A pretend web and a clock the tests move by hand, wired to a real <see cref="Crawler"/> and an in-memory <see cref="WebIndex"/>.</summary>
internal sealed class Rig : IPageFetcher, IDisposable
{
    public const string Site = "https://site.example.org";

    public long Now = 1_000_000_000;
    public readonly WebIndex Index = WebIndex.OpenInMemory();
    public readonly Dictionary<string, Func<FetchOptions, FetchResult>> Routes = new(StringComparer.Ordinal);
    public readonly List<(string Url, long At, FetchOptions Options)> Log = new();
    public readonly Crawler Crawler;

    public Rig(CrawlOptions? options = null) { Crawler = new Crawler(Index, this, options, () => Now); }

    public void Dispose() => Index.Dispose();

    public IEnumerable<string> Requested => Log.Select(l => l.Url);

    public Task<FetchResult> FetchAsync(Uri url, FetchOptions options, CancellationToken ct)
    {
        Log.Add((url.AbsoluteUri, Now, options));
        var result = Routes.TryGetValue(url.AbsoluteUri, out var route)
            ? route(options)
            : new FetchResult { Status = 404, ContentType = "text/html", Body = "Not found" };
        return Task.FromResult(result);
    }

    public Rig Html(string url, string html, string? etag = null, string? xRobots = null)
    {
        Routes[url] = _ => new FetchResult { Status = 200, ContentType = "text/html; charset=utf-8", Body = html, ETag = etag, XRobotsTag = xRobots };
        return this;
    }

    public Rig Respond(string url, FetchResult result) { Routes[url] = _ => result; return this; }

    public Rig Robots(string text, string site = Site) => Respond(site + "/robots.txt", new FetchResult { Status = 200, ContentType = "text/plain", Body = text });

    public Rig Seed(params string[] urls) { Index.Enqueue(urls, 0, CrawlSeeds.UserPriority, CrawlOrigin.Seed, null); return this; }

    /// <summary>Steps the crawler, moving the clock forward as needed, until it has nothing left to do right now.</summary>
    public async Task<List<StepOutcome>> RunAsync(int maxSteps = 400)
    {
        var outcomes = new List<StepOutcome>();
        for (int i = 0; i < maxSteps; i++)
        {
            var outcome = await Crawler.StepAsync(CancellationToken.None);
            outcomes.Add(outcome);
            if (outcome is StepOutcome.Idle or StepOutcome.LimitReached) return outcomes;
            Now += outcome == StepOutcome.Waiting ? Crawler.WaitMs + 1 : 50;
        }
        throw new InvalidOperationException("The crawl did not settle.");
    }

    // Enough words to pass the "thin page" filter, different for every topic so pages aren't duplicates of each other.
    public static string Words(string topic) =>
        $"The {topic} article explains many details about {topic} for curious readers who want to learn more about {topic} and the ideas around it, " +
        $"with plenty of ordinary words so that this page is long enough to be kept and found again when somebody searches for {topic} later on.";

    public static string Page(string title, string topic, params string[] links) =>
        $"<html><head><title>{title}</title></head><body><h1>{title}</h1><p>{Words(topic)}</p>"
        + string.Concat(links.Select(l => $"<a href=\"{l}\">link</a> ")) + "</body></html>";
}

public class CrawlerTests
{
    private const string Site = Rig.Site;

    [Fact]
    public async Task It_follows_links_across_sites_reads_robots_once_per_site_and_waits_between_requests()
    {
        using var web = new Rig();
        web.Html(Site + "/", Rig.Page("Home", "alpha", "/a", "/b", "https://other.example.net/"))
           .Html(Site + "/a", Rig.Page("Page A", "bravo", "/c"))
           .Html(Site + "/b", Rig.Page("Page B", "zebra"))
           .Html(Site + "/c", Rig.Page("Page C", "charlie"))
           .Html("https://other.example.net/", Rig.Page("Elsewhere", "delta"))
           .Seed(Site + "/");
        await web.RunAsync();

        foreach (var url in new[] { Site + "/", Site + "/a", Site + "/b", Site + "/c", "https://other.example.net/" })
            Assert.True(web.Index.HasPage(url), url);
        Assert.Equal(5, web.Index.PageCount());
        Assert.Equal(Site + "/b", web.Index.Search("zebra").Single().Url);

        Assert.Equal(2, web.Requested.Count(u => u.EndsWith("/robots.txt")));
        foreach (var site in web.Log.GroupBy(l => new Uri(l.Url).Host))
        {
            var times = site.Select(l => l.At).ToList();
            for (int i = 1; i < times.Count; i++)
                Assert.True(times[i] - times[i - 1] >= 4_000, $"{site.Key}: requests only {times[i] - times[i - 1]} ms apart");
            Assert.EndsWith("/robots.txt", site.First().Url);                    // the rules are read before anything else on a site
        }
    }

    [Fact]
    public async Task Pages_that_robots_txt_forbids_are_never_requested()
    {
        using var web = new Rig();
        web.Robots("User-agent: *\nDisallow: /hidden/\n")
           .Html(Site + "/", Rig.Page("Home", "alpha", "/hidden/page", "/open/page"))
           .Html(Site + "/open/page", Rig.Page("Open", "bravo"))
           .Html(Site + "/hidden/page", Rig.Page("Hidden", "charlie"))
           .Seed(Site + "/", Site + "/hidden/direct");
        await web.RunAsync();

        Assert.DoesNotContain(web.Requested, u => u.Contains("/hidden/"));
        Assert.Equal(CrawlState.Blocked, web.Index.StateOf(Site + "/hidden/page"));
        Assert.Equal(CrawlState.Blocked, web.Index.StateOf(Site + "/hidden/direct"));
        Assert.True(web.Index.HasPage(Site + "/open/page"));
        Assert.False(web.Index.HasPage(Site + "/hidden/page"));
    }

    [Fact]
    public async Task A_server_error_on_robots_txt_leaves_the_site_alone()
    {
        using var web = new Rig();
        web.Respond(Site + "/robots.txt", new FetchResult { Status = 503 })
           .Html(Site + "/", Rig.Page("Home", "alpha"))
           .Seed(Site + "/");
        await web.RunAsync();

        Assert.DoesNotContain(web.Requested, u => u == Site + "/");              // rules unreadable: no pages
        Assert.False(web.Index.HasPage(Site + "/"));
        Assert.True(web.Index.BlockedUntil("site.example.org") > web.Now);
    }

    [Fact]
    public async Task A_page_that_disappears_is_dropped_from_the_index()
    {
        using var web = new Rig();
        web.Html(Site + "/", Rig.Page("Home", "alpha")).Seed(Site + "/");
        await web.RunAsync();
        Assert.True(web.Index.HasPage(Site + "/"));

        web.Respond(Site + "/", new FetchResult { Status = 404, ContentType = "text/html", Body = "gone" });
        web.Now += (long)TimeSpan.FromDays(22).TotalMilliseconds;
        await web.RunAsync();

        Assert.False(web.Index.HasPage(Site + "/"));
        Assert.Equal(CrawlState.Gone, web.Index.StateOf(Site + "/"));
        Assert.Empty(web.Index.Search("alpha"));
    }

    [Fact]
    public async Task A_page_the_server_says_is_unchanged_stays_and_the_check_is_conditional()
    {
        using var web = new Rig();
        web.Html(Site + "/", Rig.Page("Home", "alpha"), etag: "\"v1\"").Seed(Site + "/");
        await web.RunAsync();
        web.Routes[Site + "/"] = o => o.IfNoneMatch == "\"v1\"" ? new FetchResult { Status = 304 } : new FetchResult { Status = 200, ContentType = "text/html", Body = "changed" };
        web.Now += (long)TimeSpan.FromDays(22).TotalMilliseconds;
        await web.RunAsync();

        Assert.True(web.Index.HasPage(Site + "/"));
        Assert.Equal("\"v1\"", web.Log.Last(l => l.Url == Site + "/").Options.IfNoneMatch);
        Assert.Single(web.Index.Search("alpha"));
    }

    [Fact]
    public async Task A_redirect_to_another_address_queues_that_address()
    {
        using var web = new Rig();
        web.Respond(Site + "/old", new FetchResult { Status = 301, Location = Site + "/new" })
           .Html(Site + "/new", Rig.Page("New", "alpha"));
        web.Index.Enqueue(new[] { Site + "/old" }, 0, 10, CrawlOrigin.Seed, null);
        await web.RunAsync();

        Assert.True(web.Index.HasPage(Site + "/new"));
        Assert.False(web.Index.HasPage(Site + "/old"));
        Assert.Equal(CrawlState.Skipped, web.Index.StateOf(Site + "/old"));
    }

    [Fact]
    public async Task A_redirect_to_the_same_page_under_another_spelling_is_followed_not_looped()
    {
        using var web = new Rig();
        web.Respond("http://site.example.org/", new FetchResult { Status = 301, Location = "https://site.example.org/" })
           .Html("https://site.example.org/", Rig.Page("Home", "alpha"));
        web.Index.Enqueue(new[] { "http://site.example.org/" }, 0, 10, CrawlOrigin.Seed, null);
        await web.RunAsync();

        Assert.True(web.Index.HasPage("https://site.example.org/"));
        Assert.Contains("https://site.example.org/", web.Requested);

        // Two spellings that redirect to each other end after a few rounds instead of running forever.
        using var loop = new Rig();
        loop.Respond("http://site.example.org/", new FetchResult { Status = 301, Location = "https://site.example.org/" })
            .Respond("https://site.example.org/", new FetchResult { Status = 301, Location = "http://site.example.org/" });
        loop.Index.Enqueue(new[] { "http://site.example.org/" }, 0, 10, CrawlOrigin.Seed, null);
        await loop.RunAsync();
        Assert.Equal(CrawlState.Failed, loop.Index.StateOf("http://site.example.org/"));
    }

    [Fact]
    public async Task A_site_that_says_slow_down_is_left_alone_until_it_says_otherwise()
    {
        using var web = new Rig();
        web.Respond(Site + "/", new FetchResult { Status = 429, RetryAfterMs = 120_000 }).Seed(Site + "/");
        var outcomes = await web.RunAsync();

        Assert.Contains(StepOutcome.Backoff, outcomes);
        Assert.Equal(1, web.Requested.Count(u => u == Site + "/"));              // asked once, not hammered
        Assert.True(web.Index.BlockedUntil("site.example.org") > web.Now);

        web.Html(Site + "/", Rig.Page("Home", "alpha"));
        web.Now += 130_000;
        await web.RunAsync();
        Assert.True(web.Index.HasPage(Site + "/"));
    }

    [Fact]
    public async Task Failing_pages_are_retried_a_few_times_then_given_up_on()
    {
        using var web = new Rig();
        web.Respond(Site + "/", new FetchResult { Status = 500, ContentType = "text/html" }).Seed(Site + "/");
        for (int round = 0; round < 4; round++)
        {
            await web.RunAsync();
            web.Now += (long)TimeSpan.FromHours(8).TotalMilliseconds;
        }
        Assert.Equal(3, web.Requested.Count(u => u == Site + "/"));
        Assert.Equal(CrawlState.Failed, web.Index.StateOf(Site + "/"));
    }

    [Fact]
    public async Task Unreachable_sites_count_as_failures_too()
    {
        using var web = new Rig();
        web.Respond(Site + "/robots.txt", new FetchResult { Status = 404 })
           .Respond(Site + "/", FetchResult.Failure("timed out")).Seed(Site + "/");
        var outcomes = await web.RunAsync();
        Assert.Contains(StepOutcome.Failed, outcomes);
        Assert.False(web.Index.HasPage(Site + "/"));
        Assert.Equal(CrawlState.Queued, web.Index.StateOf(Site + "/"));         // will be tried again later
    }

    [Fact]
    public async Task The_index_never_grows_past_the_page_limit()
    {
        using var web = new Rig(new CrawlOptions { MaxPages = 3 });
        web.Html(Site + "/", Rig.Page("Home", "alpha", "/p1", "/p2", "/p3", "/p4", "/p5", "/p6"));
        foreach (var i in Enumerable.Range(1, 6)) web.Html(Site + "/p" + i, Rig.Page("Page " + i, "topic" + i));
        web.Seed(Site + "/");
        var outcomes = await web.RunAsync();

        Assert.Equal(3, web.Index.PageCount());
        Assert.Equal(StepOutcome.LimitReached, outcomes[^1]);
    }

    [Fact]
    public async Task A_single_site_cannot_take_over_the_index()
    {
        using var web = new Rig(new CrawlOptions { MaxPagesPerHost = 2 });
        web.Html(Site + "/", Rig.Page("Home", "alpha", "/p1", "/p2", "/p3"));
        foreach (var i in Enumerable.Range(1, 3)) web.Html(Site + "/p" + i, Rig.Page("Page " + i, "topic" + i));
        web.Seed(Site + "/");
        await web.RunAsync();
        Assert.Equal(2, web.Index.PageCount());
    }

    [Fact]
    public async Task Links_are_followed_only_to_the_depth_limit()
    {
        using var web = new Rig();
        web.Html(Site + "/", Rig.Page("Home", "alpha", "/l1"))
           .Html(Site + "/l1", Rig.Page("L1", "bravo", "/l2"))
           .Html(Site + "/l2", Rig.Page("L2", "charlie", "/l3"))
           .Html(Site + "/l3", Rig.Page("L3", "delta", "/l4"))
           .Html(Site + "/l4", Rig.Page("L4", "echo"))
           .Seed(Site + "/");
        await web.RunAsync();

        Assert.True(web.Index.HasPage(Site + "/l3"));            // depth 3 is the last that is read
        Assert.False(web.Index.Knows(Site + "/l4"));
        Assert.DoesNotContain(web.Requested, u => u.EndsWith("/l4"));
    }

    [Fact]
    public async Task Pages_that_ask_not_to_be_indexed_are_not_kept_and_pages_that_ask_not_to_be_followed_are_not_followed()
    {
        using var web = new Rig();
        string Meta(string content, string topic, string link) =>
            $"<html><head><title>{topic}</title><meta name=\"robots\" content=\"{content}\"></head><body><p>{Rig.Words(topic)}</p><a href=\"{link}\">next</a></body></html>";
        web.Html(Site + "/", Rig.Page("Home", "alpha", "/noindex-page", "/nofollow-page", "/header-noindex"))
           .Html(Site + "/noindex-page", Meta("noindex", "bravo", "/after-noindex"))
           .Html(Site + "/after-noindex", Rig.Page("After", "charlie"))
           .Html(Site + "/nofollow-page", Meta("noindex, nofollow", "delta", "/after-nofollow"))
           .Html(Site + "/after-nofollow", Rig.Page("After", "echo"))
           .Html(Site + "/header-noindex", Rig.Page("Header", "foxtrot"), xRobots: "noindex")
           .Seed(Site + "/");
        await web.RunAsync();

        Assert.True(web.Index.HasPage(Site + "/"));
        Assert.False(web.Index.HasPage(Site + "/noindex-page"));
        Assert.True(web.Index.HasPage(Site + "/after-noindex"));            // noindex alone still lets its links be followed
        Assert.False(web.Index.HasPage(Site + "/nofollow-page"));
        Assert.False(web.Index.Knows(Site + "/after-nofollow"));
        Assert.False(web.Index.HasPage(Site + "/header-noindex"));
    }

    [Fact]
    public async Task Thin_pages_duplicates_and_non_html_are_left_out()
    {
        using var web = new Rig();
        web.Html(Site + "/", Rig.Page("Home", "alpha", "/dup1", "/dup2", "/thin", "/doc"))
           .Html(Site + "/dup1", Rig.Page("Same", "bravo"))
           .Html(Site + "/dup2", Rig.Page("Same", "bravo"))
           .Html(Site + "/thin", "<html><head><title>Thin</title></head><body><p>Just a few words here.</p></body></html>")
           .Respond(Site + "/doc", new FetchResult { Status = 200, ContentType = "application/pdf", Body = "%PDF-1.7 " + Rig.Words("pdf") })
           .Seed(Site + "/");
        await web.RunAsync();

        Assert.True(web.Index.HasPage(Site + "/dup1") ^ web.Index.HasPage(Site + "/dup2"));      // exactly one of the two copies
        Assert.Equal(2, web.Index.PageCount());                                                  // home and one copy
        Assert.False(web.Index.HasPage(Site + "/thin"));
        Assert.Equal(CrawlState.Skipped, web.Index.StateOf(Site + "/thin"));
        Assert.Equal(CrawlState.Skipped, web.Index.StateOf(Site + "/doc"));
    }

    [Fact]
    public async Task A_page_that_names_another_address_as_canonical_is_replaced_by_that_address()
    {
        using var web = new Rig();
        web.Html(Site + "/", Rig.Page("Home", "alpha", "/a?page=2"))
           .Html(Site + "/a?page=2", "<html><head><title>A</title><link rel=\"canonical\" href=\"/a\"></head><body><p>" + Rig.Words("bravo") + "</p></body></html>")
           .Html(Site + "/a", Rig.Page("A", "bravo"))
           .Seed(Site + "/");
        await web.RunAsync();

        Assert.True(web.Index.HasPage(Site + "/a"));
        Assert.False(web.Index.HasPage(Site + "/a?page=2"));
    }

    [Fact]
    public async Task Links_to_private_networks_secrets_and_files_are_never_requested()
    {
        using var web = new Rig();
        web.Html(Site + "/", Rig.Page("Home", "alpha",
            "http://localhost/admin", "http://192.168.0.1/", "http://intranet.corp/x", "https://site.example.org:8443/", "https://user:pw@site.example.org/",
            "https://site.example.org/share/3f2b8c1a-9d4e-4b7a-8c1d-2e5f6a7b8c9d", "https://site.example.org/file.pdf", "ftp://site.example.org/",
            "https://site.example.org/page?token=abc", "/ok-page"))
           .Seed(Site + "/");
        await web.RunAsync();

        Assert.Equal(new[] { Site + "/robots.txt", Site + "/", Site + "/ok-page" }, web.Requested.ToArray());
    }

    [Fact]
    public async Task A_page_the_user_forgot_is_not_fetched_or_queued_again()
    {
        using var web = new Rig();
        web.Html(Site + "/", Rig.Page("Home", "alpha", "/a")).Html(Site + "/a", Rig.Page("A", "bravo")).Seed(Site + "/");
        await web.RunAsync();
        Assert.True(web.Index.Forget(Site + "/a"));
        int before = web.Requested.Count(u => u == Site + "/a");

        web.Now += (long)TimeSpan.FromDays(22).TotalMilliseconds;           // the home page is re-read and links to /a again
        await web.RunAsync();

        Assert.False(web.Index.HasPage(Site + "/a"));
        Assert.Equal(before, web.Requested.Count(u => u == Site + "/a"));
        Assert.Equal(CrawlState.Forgotten, web.Index.StateOf(Site + "/a"));
    }

    [Fact]
    public async Task An_empty_queue_is_idle()
    {
        using var web = new Rig();
        Assert.Equal(StepOutcome.Idle, await web.Crawler.StepAsync(CancellationToken.None));
        Assert.Empty(web.Log);
    }
}
