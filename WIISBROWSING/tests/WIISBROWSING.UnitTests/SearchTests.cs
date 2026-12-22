using System.Text;
using WIISBROWSING.Core.Data;
using WIISBROWSING.Core.Search;
using WIISBROWSING.Core.Urls;

namespace WIISBROWSING.UnitTests;

public class PageIndexTests
{
    private const string Rust = "Rust is a systems programming language focused on safety, speed and concurrency. It has no garbage collector and guarantees memory safety.";
    private const string Cooking = "A simple recipe for tomato soup with basil. Roast the tomatoes, blend with stock and serve warm with bread.";

    [Fact]
    public void Indexed_pages_are_found_by_words_in_the_body_title_or_host()
    {
        using var p = ProfileData.OpenInMemory();
        var ix = p.PageIndex;
        Assert.True(ix.Upsert("https://doc.rust-lang.org/book/", "The Rust Book", Rust));
        Assert.True(ix.Upsert("https://soup.example.com/tomato", "Tomato soup", Cooking));

        Assert.Equal("https://doc.rust-lang.org/book/", ix.Search("garbage collector").Single().Url);   // body
        Assert.Equal("https://soup.example.com/tomato", ix.Search("tomato").First().Url);                 // title
        Assert.Equal("https://doc.rust-lang.org/book/", ix.Search("rust-lang").First().Url);              // host
        Assert.Empty(ix.Search("kubernetes"));
    }

    [Fact]
    public void Matching_uses_word_stems_and_prefixes()
    {
        using var p = ProfileData.OpenInMemory();
        p.PageIndex.Upsert("https://a.example/", "Guide", Rust);
        Assert.Single(p.PageIndex.Search("program"));          // prefix of the last word
        Assert.Single(p.PageIndex.Search("guarantee safe"));   // stems: guarantees / safety
    }

    [Fact]
    public void A_title_match_outranks_a_body_only_match()
    {
        using var p = ProfileData.OpenInMemory();
        p.PageIndex.Upsert("https://body.example/", "Weekly notes", "Today we talked a lot about espresso machines and how grinders matter for espresso quality in the cup every morning.");
        p.PageIndex.Upsert("https://title.example/", "Espresso", "A short page about coffee preparation and what to buy for your kitchen at home.");
        Assert.Equal("https://title.example/", p.PageIndex.Search("espresso")[0].Url);
    }

    [Fact]
    public void Snippets_mark_the_matched_words()
    {
        using var p = ProfileData.OpenInMemory();
        p.PageIndex.Upsert("https://a.example/", "Guide", Rust);
        var hit = p.PageIndex.Search("concurrency").Single();
        Assert.Contains((char)PageIndex.MarkStart + "concurrency" + (char)PageIndex.MarkEnd, hit.Snippet);
    }

    [Fact]
    public void When_not_every_word_matches_any_word_still_finds_the_page_but_ranks_lower()
    {
        using var p = ProfileData.OpenInMemory();
        p.PageIndex.Upsert("https://both.example/", "Both", "Pasta carbonara with guanciale and pecorino, the classic Roman dish.");
        p.PageIndex.Upsert("https://one.example/", "One", "Pasta salad with cucumbers, olives and lemon for the summer table at lunch.");
        var hits = p.PageIndex.Search("pasta pecorino");
        Assert.Equal(2, hits.Count);
        Assert.Equal("https://both.example/", hits[0].Url);
    }

    [Theory]
    [InlineData("\"")]
    [InlineData("NEAR(")]
    [InlineData("a AND OR NOT")]
    [InlineData("col:umn* ^ - ( )")]
    [InlineData("")]
    public void Odd_query_text_never_throws(string q)
    {
        using var p = ProfileData.OpenInMemory();
        p.PageIndex.Upsert("https://a.example/", "Guide", Rust);
        var ex = Record.Exception(() => p.PageIndex.Search(q));
        Assert.Null(ex);
    }

    [Fact]
    public void Updating_a_page_replaces_its_text_and_removing_it_deletes_it()
    {
        using var p = ProfileData.OpenInMemory();
        var ix = p.PageIndex;
        ix.Upsert("https://a.example/", "Old", "The first version talks about zebras and savannah animals at length here.");
        ix.Upsert("https://a.example/", "New", "The second version talks about penguins and arctic birds at some length here.");
        Assert.Equal(1, ix.Count());
        Assert.Empty(ix.Search("zebras"));
        Assert.Single(ix.Search("penguins"));
        ix.Remove("https://a.example/");
        Assert.Equal(0, ix.Count());
        Assert.Empty(ix.Search("penguins"));
    }

    [Theory]
    [InlineData("wiisb://newtab")]
    [InlineData("about:blank")]
    [InlineData("file:///C:/secret.txt")]
    [InlineData("data:text/html,hello")]
    public void Only_web_pages_are_indexed(string url)
    {
        using var p = ProfileData.OpenInMemory();
        Assert.False(p.PageIndex.Upsert(url, "T", "Some text that is long enough to be indexed if it were allowed here."));
        Assert.Equal(0, p.PageIndex.Count());
    }

    [Fact]
    public void Pages_without_any_text_are_skipped_and_huge_pages_are_cut()
    {
        using var p = ProfileData.OpenInMemory();
        Assert.False(p.PageIndex.Upsert("https://a.example/", "", "   "));
        Assert.True(p.PageIndex.Upsert("https://b.example/", "Big", string.Concat(Enumerable.Repeat("lorem ipsum dolor ", 20000))));
        Assert.True(p.PageIndex.TotalWords() <= PageIndex.MaxBodyChars / 5 + 10);
    }

    [Fact]
    public void The_index_is_bounded_and_forgets_the_oldest_pages_first()
    {
        using var p = ProfileData.OpenInMemory();
        for (int i = 0; i < PageIndex.MaxPages + 5; i++)
            p.PageIndex.Upsert($"https://site{i}.example/", $"Page {i}", $"unique{i}word text that is long enough to be accepted by the index builder number {i}", 1000 + i);
        Assert.Equal(PageIndex.MaxPages, p.PageIndex.Count());
        Assert.False(p.PageIndex.Contains("https://site0.example/"));
        Assert.True(p.PageIndex.Contains($"https://site{PageIndex.MaxPages + 4}.example/"));
    }

    [Fact]
    public void Clear_and_keep_lists_work()
    {
        using var p = ProfileData.OpenInMemory();
        p.PageIndex.Upsert("https://keep.example/", "Keep", "text about gardening and roses that is long enough for the index to accept it.");
        p.PageIndex.Upsert("https://drop.example/", "Drop", "text about gardening and tulips that is long enough for the index to accept it.");
        p.PageIndex.RemoveWhereNotIn(new HashSet<string> { "https://keep.example/" });
        Assert.Equal(1, p.PageIndex.Count());
        p.PageIndex.Clear();
        Assert.Equal(0, p.PageIndex.Count());
        Assert.Empty(p.PageIndex.Search("gardening"));
    }

    [Fact]
    public void A_private_window_reads_the_parent_index_but_the_data_object_is_shared()
    {
        using var parent = ProfileData.OpenInMemory();
        parent.PageIndex.Upsert("https://a.example/", "Guide", Rust);
        using var priv = ProfileData.OpenPrivate(parent);
        Assert.True(priv.IsPrivate);
        Assert.Single(priv.PageIndex.Search("concurrency"));   // reading works; the browser never calls Upsert for private tabs
    }
}

public class CalculatorTests
{
    [Theory]
    [InlineData("2+2", "4")]
    [InlineData("2 + 3 * 4", "14")]
    [InlineData("(2+3)*4", "20")]
    [InlineData("2^10", "1,024")]
    [InlineData("2**3**2", "512")]
    [InlineData("-3 + 5", "2")]
    [InlineData("10 / 4", "2.5")]
    [InlineData("10 % 4", "2")]
    [InlineData("sqrt(144)", "12")]
    [InlineData("1,5 * 2", null)]            // a comma is not a decimal separator inside an expression
    [InlineData("3×4", "12")]
    [InlineData("20÷5", "4")]
    [InlineData("pi*2", "6.2831853072")]
    [InlineData("15% of 80", "12")]
    [InlineData("0.1+0.2", "0.3")]
    [InlineData("1000000*1000000", "1,000,000,000,000")]
    [InlineData("2+2=", "4")]
    public void Arithmetic_is_answered(string input, string? expected) =>
        Assert.Equal(expected, Calculator.TryAnswer(input, out _));

    [Theory]
    [InlineData("iphone 15")]
    [InlineData("2024")]
    [InlineData("best 4k monitors 2025")]
    [InlineData("windows-11")]
    [InlineData("hello world")]
    [InlineData("5/0")]
    [InlineData("sqrt(-4)")]
    [InlineData("2+")]
    [InlineData("((2+3)")]
    [InlineData("system(\"calc\")")]
    [InlineData("alert(1)+2")]
    [InlineData("")]
    public void Anything_else_is_left_as_a_search(string input) =>
        Assert.Null(Calculator.TryAnswer(input, out _));

    [Fact]
    public void Absurdly_long_input_is_refused() =>
        Assert.Null(Calculator.TryAnswer(string.Join("+", Enumerable.Repeat("1", 200)), out _));
}

public class WebParserTests
{
    private static string BingLink(string real)
    {
        var b64 = Convert.ToBase64String(Encoding.UTF8.GetBytes(real)).TrimEnd('=').Replace('+', '-').Replace('/', '_');
        return $"https://www.bing.com/ck/a?!&amp;&amp;p=abc123&amp;ptn=3&amp;ver=2&amp;hsh=4&amp;fclid=1-2-3&amp;u=a1{b64}&amp;ntb=1";
    }

    private static string BingPage(params (string title, string url, string snippet)[] items)
    {
        var sb = new StringBuilder("<html><body><ol id=\"b_results\">");
        sb.Append("<li class=\"b_ans\"><h2>Not a result</h2></li>");
        foreach (var (t, u, s) in items)
            sb.Append($"<li class=\"b_algo\" data-id iid=SERP.1><div class=\"b_tpcn\"><a class=\"tilk\" href=\"{BingLink(u)}\"><cite>{u}</cite></a></div>" +
                      $"<h2><a target=\"_blank\" href=\"{BingLink(u)}\" h=\"ID=SERP,1\">{t}</a></h2><div class=\"b_caption\"><p class=\"b_lineclamp2\">{s}</p></div></li>");
        sb.Append("</ol></body></html>");
        return sb.ToString();
    }

    [Fact]
    public void Bing_results_are_unwrapped_and_cleaned()
    {
        var html = BingPage(
            ("<strong>Rust</strong> Programming Language", "https://www.rust-lang.org/", "A language empowering everyone &amp; everything to build <strong>reliable</strong> software."),
            ("Install Rust", "https://www.rust-lang.org/tools/install?utm_source=x", "Download the installer."));
        var hits = WebParsers.ParseBing(html);
        Assert.Equal(2, hits.Count);
        Assert.Equal("Rust Programming Language", hits[0].Title);
        Assert.Equal("https://www.rust-lang.org/", hits[0].Url);              // not the bing.com/ck/a tracking link
        Assert.Equal("A language empowering everyone & everything to build reliable software.", hits[0].Snippet);
        Assert.Equal("Download the installer.", hits[1].Snippet);
    }

    [Fact]
    public void Bing_links_to_bing_itself_or_to_other_schemes_are_dropped()
    {
        var bad = "<li class=\"b_algo\"><h2><a href=\"https://www.bing.com/images/search?q=x\">Images</a></h2><p>x</p></li>" +
                  "<li class=\"b_algo\"><h2><a href=\"javascript:alert(1)\">Evil</a></h2><p>x</p></li>" +
                  "<li class=\"b_algo\"><h2><a href=\"https://example.org/direct\">Direct link</a></h2><p>ok</p></li>";
        var hits = WebParsers.ParseBing(bad);
        Assert.Single(hits);
        Assert.Equal("https://example.org/direct", hits[0].Url);
    }

    [Theory]
    [InlineData("")]
    [InlineData("<html>captcha</html>")]
    [InlineData("<li class=\"b_algo\">broken")]
    public void Unrecognised_pages_give_no_results_instead_of_throwing(string html) =>
        Assert.Empty(WebParsers.ParseBing(html));

    [Fact]
    public void Bing_unwrap_rejects_a_tampered_target()
    {
        var b64 = Convert.ToBase64String(Encoding.UTF8.GetBytes("javascript:alert(1)")).TrimEnd('=');
        Assert.Null(WebParsers.UnwrapBingUrl($"https://www.bing.com/ck/a?u=a1{b64}"));
        Assert.Null(WebParsers.UnwrapBingUrl("https://www.bing.com/ck/a?u=a1!!notbase64!!"));
        Assert.Null(WebParsers.UnwrapBingUrl("ftp://example.com/x"));
    }

    [Fact]
    public void Wikipedia_search_json_becomes_article_links()
    {
        const string json = """
            {"query":{"search":[{"title":"Rust (programming language)","snippet":"<span class=\"searchmatch\">Rust</span> is a general-purpose language"},
                                {"title":"Rust","snippet":"Rust is an iron oxide"}]}}
            """;
        var hits = WebParsers.ParseWikipediaSearch(json);
        Assert.Equal(2, hits.Count);
        Assert.Equal("https://en.wikipedia.org/wiki/Rust_(programming_language)", hits[0].Url);
        Assert.Equal("Rust is a general-purpose language", hits[0].Snippet);
        Assert.Empty(WebParsers.ParseWikipediaSearch("not json"));
        Assert.Empty(WebParsers.ParseWikipediaSearch("{}"));
    }

    [Fact]
    public void Wikipedia_summary_becomes_a_card_but_only_for_real_articles()
    {
        const string ok = """
            {"type":"standard","title":"Rust","description":"Programming language","extract":"Rust is a language.",
             "content_urls":{"desktop":{"page":"https://en.wikipedia.org/wiki/Rust"}},
             "thumbnail":{"source":"https://upload.wikimedia.org/x.png"}}
            """;
        var card = WebParsers.ParseWikipediaSummary(ok)!;
        Assert.Equal("Rust", card.Title);
        Assert.Equal("https://upload.wikimedia.org/x.png", card.ThumbnailUrl);
        Assert.Null(WebParsers.ParseWikipediaSummary(ok.Replace("standard", "disambiguation")));
        Assert.Null(WebParsers.ParseWikipediaSummary(ok.Replace("https://en.wikipedia.org/wiki/Rust", "javascript:alert(1)")));
        Assert.Null(WebParsers.ParseWikipediaSummary("[]"));
        // A thumbnail from anywhere but Wikimedia is ignored.
        Assert.Null(WebParsers.ParseWikipediaSummary(ok.Replace("upload.wikimedia.org", "evil.example"))!.ThumbnailUrl);
    }

    [Theory]
    [InlineData("rust language", "Rust (programming language)", true)]
    [InlineData("albert einstein", "Albert Einstein", true)]
    [InlineData("einstein", "Albert Einstein", true)]
    [InlineData("weather in paris tomorrow", "Paris", false)]
    [InlineData("best pizza near me", "Pizza", false)]
    [InlineData("moon", "Moon", true)]
    [InlineData("the", "The", false)]
    public void Knowledge_cards_need_the_article_to_be_what_was_asked_for(string query, string title, bool expected) =>
        Assert.Equal(expected, WebParsers.IsGoodArticleMatch(query, title));
}

public class ResultRankerTests
{
    [Fact]
    public void The_same_page_from_several_sources_is_merged_and_ranks_above_a_single_source()
    {
        var results = ResultRanker.Rank("rust book", new[]
        {
            new Candidate(ResultSource.Web, 0, "https://example.com/other", "Something else about rust"),
            new Candidate(ResultSource.Web, 1, "https://doc.rust-lang.org/book/", "The Rust Programming Language", "web snippet"),
            new Candidate(ResultSource.Bookmark, 0, "http://www.doc.rust-lang.org/book", "Rust book"),
            new Candidate(ResultSource.Index, 0, "https://doc.rust-lang.org/book/#intro", "The Rust Book", "indexed snippet that is longer", 7),
        });
        Assert.Equal(2, results.Count);
        var top = results[0];
        Assert.Equal("https://doc.rust-lang.org/book/", top.Url);                 // the https spelling wins
        Assert.Equal("The Rust Programming Language", top.Title);                  // the longest title
        Assert.Equal("indexed snippet that is longer", top.Snippet);
        Assert.Equal(new[] { ResultSource.Web, ResultSource.Bookmark, ResultSource.Index }, top.Sources.OrderBy(s => s == ResultSource.Web ? 0 : s == ResultSource.Bookmark ? 1 : 2));
        Assert.Equal(7, top.Visits);
    }

    [Theory]
    [InlineData("https://www.Example.com/a/?utm_source=x&b=1&fbclid=z", "https://example.com/a?b=1")]
    [InlineData("http://example.com/a/", "https://example.com/a")]
    [InlineData("https://example.com/a#section", "https://example.com/a")]
    [InlineData("https://example.com:8443/a", "https://example.com:8443/a")]
    public void Addresses_are_compared_without_scheme_www_fragment_or_tracking(string a, string b) =>
        Assert.Equal(ResultRanker.NormalizeUrl(b), ResultRanker.NormalizeUrl(a));

    [Fact]
    public void Different_pages_stay_different()
    {
        Assert.NotEqual(ResultRanker.NormalizeUrl("https://example.com/a?id=1"), ResultRanker.NormalizeUrl("https://example.com/a?id=2"));
        Assert.NotEqual(ResultRanker.NormalizeUrl("https://example.com:8443/a"), ResultRanker.NormalizeUrl("https://example.com/a"));
    }

    [Fact]
    public void One_site_cannot_fill_the_first_page()
    {
        var cands = Enumerable.Range(0, 8).Select(i => new Candidate(ResultSource.Web, i, $"https://docs.big.com/p{i}", $"Big page {i}"))
            .Append(new Candidate(ResultSource.Web, 8, "https://small.org/", "Small site"))
            .Append(new Candidate(ResultSource.Web, 9, "https://other.net/", "Other site"));
        var results = ResultRanker.Rank("page", cands, maxPerHost: 3);
        var firstFive = results.Take(5).Select(r => r.Host).ToList();
        Assert.Equal(3, firstFive.Count(h => h == "docs.big.com"));
        Assert.Contains("small.org", firstFive);
        Assert.Contains("other.net", firstFive);
        Assert.Equal(10, results.Count);   // nothing is dropped, only moved down
    }

    [Fact]
    public void A_bookmark_beats_an_unknown_web_result_at_the_same_rank()
    {
        var r = ResultRanker.Rank("news", new[]
        {
            new Candidate(ResultSource.Web, 0, "https://random.example/news", "News"),
            new Candidate(ResultSource.Bookmark, 0, "https://my.example/news", "News"),
        });
        Assert.Equal("https://my.example/news", r[0].Url);
    }

    [Fact]
    public void Ranking_is_deterministic_and_handles_empty_input()
    {
        Assert.Empty(ResultRanker.Rank("x", Array.Empty<Candidate>()));
        var cands = Enumerable.Range(0, 6).Select(i => new Candidate(ResultSource.Web, 0, $"https://s{i}.example/", "Same")).ToList();
        Assert.Equal(ResultRanker.Rank("same", cands).Select(r => r.Url), ResultRanker.Rank("same", cands.AsEnumerable().Reverse()).Select(r => r.Url));
    }
}

public class WiisbEngineTests
{
    [Fact]
    public void WIISB_Search_is_a_built_in_engine_and_the_default()
    {
        Assert.Equal("wiisb", SearchEngines.Default.Id);
        Assert.Equal("wiisb", SettingsStore.Defaults[SettingKeys.SearchEngine]);
        Assert.Contains(SearchEngines.BuiltIn, e => e.Id == "google");
    }

    [Fact]
    public void Typing_a_search_opens_the_internal_results_page_with_the_query_escaped()
    {
        var t = UrlClassifier.Classify("rust & c++ #1", SearchEngines.Default);
        Assert.Equal(NavKind.Search, t.Kind);
        Assert.Equal("wiisb://search?q=rust%20%26%20c%2B%2B%20%231", t.Url);
    }

    [Fact]
    public void The_results_page_is_a_known_internal_page_and_keeps_its_query()
    {
        var t = UrlClassifier.Classify("wiisb://search?q=hello%20world", SearchEngines.ById("google"));
        Assert.Equal(NavKind.Internal, t.Kind);
        Assert.Equal("wiisb://search?q=hello%20world", t.Url);
    }
}

public class IndexPrivacyTests
{
    [Theory]
    [InlineData("https://en.wikipedia.org/wiki/Rust", true)]
    [InlineData("http://example.com/", true)]
    [InlineData("https://mail.google.com/mail/u/0/", false)]
    [InlineData("https://outlook.live.com/mail/", false)]
    [InlineData("https://webmail.example.org/inbox", false)]
    [InlineData("https://accounts.google.com/signin", false)]
    [InlineData("https://shop.example.com/checkout/step2", false)]
    [InlineData("https://example.com/user/login?next=/", false)]
    [InlineData("https://discord.com/channels/1/2", false)]
    [InlineData("https://paypal.com/myaccount", false)]
    [InlineData("http://localhost:3000/", false)]
    [InlineData("http://192.168.1.10/admin", false)]
    [InlineData("https://nas.local/files", false)]
    [InlineData("wiisb://history", false)]
    [InlineData("file:///C:/x.html", false)]
    public void Sensitive_and_local_pages_are_never_indexed(string url, bool indexable) =>
        Assert.Equal(indexable, PageIndex.IsIndexable(url));

    [Fact]
    public void Upsert_refuses_a_sensitive_page_even_if_asked()
    {
        using var p = ProfileData.OpenInMemory();
        Assert.False(p.PageIndex.Upsert("https://mail.google.com/mail/", "Inbox", "Your private messages are listed here in this long enough body of text."));
        Assert.Equal(0, p.PageIndex.Count());
    }
}
