using System.Text.Json;
using WIISBROWSING.App.Models;
using WIISBROWSING.App.Views;
using WIISBROWSING.Core.Data;
using WIISBROWSING.Core.Search;
using WIISBROWSING.Core.Urls;
using WIISBROWSING.Core.Util;

namespace WIISBROWSING.App.Services;

/// <summary>The commands of the WIISB Search results page (wiisb://search).</summary>
public static partial class InternalApi
{
    private static async Task<object?> DispatchSearchAsync(MainWindow w, BrowserTab tab, string cmd, JsonElement a)
    {
        var d = w.Data;
        switch (cmd)
        {
            // Fast part: your own pages, bookmarks, history, open tabs, and a calculator. Never touches the network.
            case "search.local":
            {
                var q = Query(a);
                var local = Rank(q, await LocalCandidatesAsync(w, q));
                return new
                {
                    query = q,
                    instant = Instant(q),
                    results = Shape(local),
                    stats = Stats(w),
                    others = OtherEngines(q),
                };
            }

            // Slow part: web sources, merged with the local candidates into one ranking.
            case "search.web":
            {
                var q = Query(a);
                if (!d.Settings.GetBool(SettingKeys.SearchUseWeb)) return new { disabled = true, results = Shape(Rank(q, await LocalCandidatesAsync(w, q))), notes = Array.Empty<string>() };
                var webTask = SearchService.SearchAsync(q);
                var cands = await LocalCandidatesAsync(w, q);
                var web = await webTask;
                cands.AddRange(web.Bing.Select((h, i) => new Candidate(ResultSource.Web, i, h.Url, h.Title, h.Snippet)));
                cands.AddRange(web.Wiki.Select((h, i) => new Candidate(ResultSource.Wiki, i, h.Url, h.Title, h.Snippet)));
                return new
                {
                    disabled = false,
                    results = Shape(Rank(q, cands)),
                    notes = web.Notes,
                    webCount = web.Bing.Count + web.Wiki.Count,
                };
            }

            // The fact box arrives on its own, so the results never wait for it (or for its picture).
            case "search.card":
            {
                var q = Query(a);
                if (!d.Settings.GetBool(SettingKeys.SearchUseWeb)) return null;
                var (card, image) = await SearchService.CardAsync(q);
                return card is null ? null : new { card.Title, card.Description, card.Extract, card.Url, card.Source, image };
            }

            case "search.forget":
            {
                var url = S(a, "url");
                if (!w.IsPrivate) { d.PageIndex.Remove(url); d.WebIndex.Forget(url); }
                return Stats(w);
            }
            case "search.index.clear":
                if (!w.IsPrivate) d.PageIndex.Clear();
                return Stats(w);

            // The browser's own web index (built by its crawler).
            case "search.crawl.status":
                return CrawlStatusOf(w);
            case "search.crawl.addSite":
            {
                var service = AppHost.CrawlerFor(d.Info.Id);
                if (w.IsPrivate || service is null) return new { ok = false, message = "Sites can't be added from a private window.", status = CrawlStatusOf(w) };
                var (ok, message) = service.AddSite(S(a, "site"));
                return new { ok, message, status = CrawlStatusOf(w) };
            }
            case "search.crawl.clear":
                if (!w.IsPrivate) d.WebIndex.Clear();
                return CrawlStatusOf(w);

            default: throw new ApiException("Unknown command.");
        }
    }

    private static string Query(JsonElement a)
    {
        var q = S(a, "q").Trim();
        if (q.Length > 300) q = q[..300];
        return new string(q.Where(c => !char.IsControl(c)).ToArray());
    }

    private static object Stats(MainWindow w) => new
    {
        indexed = w.Data.PageIndex.Count(), words = w.Data.PageIndex.TotalWords(),
        indexOn = w.Data.Settings.GetBool(SettingKeys.SearchIndexPages), webOn = w.Data.Settings.GetBool(SettingKeys.SearchUseWeb),
        isPrivate = w.IsPrivate, crawl = CrawlStatusOf(w),
    };

    private static CrawlStatus CrawlStatusOf(MainWindow w)
    {
        if (AppHost.CrawlerFor(w.Data.Info.Id) is { } service) return service.Status();
        var s = w.Data.WebIndex.Stats();
        return new CrawlStatus(false, "off", "", s.Pages, s.Queued, s.Hosts, w.Data.Settings.GetInt(SettingKeys.SearchCrawlMax, 10_000), "", 0);
    }

    private static object? Instant(string q) =>
        Calculator.TryAnswer(q, out var expr) is { } value ? new { kind = "calc", expression = expr, value } : null;

    private static object OtherEngines(string q) =>
        SearchEngines.BuiltIn.Where(e => !SearchEngines.IsWiisb(e)).Select(e => new { e.Id, e.Name, url = SearchEngines.BuildUrl(e, q) });

    private static IReadOnlyList<RankedResult> Rank(string q, IEnumerable<Candidate> cands) => ResultRanker.Rank(q, cands);

    private static IEnumerable<object> Shape(IReadOnlyList<RankedResult> results) =>
        results.Select(r => new { r.Url, r.Title, r.Snippet, r.Host, r.Sources, r.Visits, score = Math.Round(r.Score, 5) });

    /// <summary>
    /// Everything this browser itself knows that matches the query, each source in its own best-first order. The open tabs are
    /// read on the window's thread; the database work happens off it, so the window never stalls while searching.
    /// </summary>
    private static async Task<List<Candidate>> LocalCandidatesAsync(MainWindow w, string q)
    {
        var all = new List<Candidate>();
        if (q.Length == 0) return all;
        var d = w.Data;
        var tabs = w.Tabs.AllTabs.Where(t => t.Url.StartsWith("http", StringComparison.OrdinalIgnoreCase)).Select(t => (t.Url, t.Title)).ToList();

        await Task.Run(() =>
        {
            int rank = 0;
            foreach (var h in d.PageIndex.Search(q, 30)) all.Add(new Candidate(ResultSource.Index, rank++, h.Url, h.Title, h.Snippet));

            rank = 0;
            foreach (var h in d.WebIndex.Search(q, 30)) all.Add(new Candidate(ResultSource.Crawl, rank++, h.Url, h.Title, h.Snippet));

            rank = 0;
            foreach (var b in d.Bookmarks.All()
                         .Select(b => (b, s: Fuzzy.Score(q, b.Title + " " + b.Url))).Where(x => x.s is not null)
                         .OrderByDescending(x => x.s).Take(20))
                all.Add(new Candidate(ResultSource.Bookmark, rank++, b.b.Url, b.b.Title));

            if (d.History is { } hist)
            {
                // All of history (imported included) by words, plus typo-tolerant matching over what was visited lately.
                var words = q.Split(' ', StringSplitOptions.RemoveEmptyEntries);
                rank = 0;
                foreach (var e in hist.Matching(words, 40).Concat(hist.Query(null, null, null, 800))
                             .DistinctBy(e => e.Id)
                             .Select(e => (e, s: Fuzzy.Score(q, e.Title + " " + e.Url))).Where(x => x.s is not null)
                             .OrderByDescending(x => x.s + Math.Min(x.e.VisitCount, 20)).Take(20))
                    all.Add(new Candidate(ResultSource.History, rank++, e.e.Url, e.e.Title, "", e.e.VisitCount));
            }
        });

        int tabRank = 0;
        foreach (var t in tabs.Select(t => (t, s: Fuzzy.Score(q, t.Title + " " + t.Url))).Where(x => x.s is not null).OrderByDescending(x => x.s).Take(10))
            all.Add(new Candidate(ResultSource.Tab, tabRank++, t.t.Url, t.t.Title));
        return all;
    }
}
