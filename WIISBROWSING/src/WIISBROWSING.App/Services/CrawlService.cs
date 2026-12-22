using System.Net;
using System.Net.NetworkInformation;
using WIISBROWSING.Core.Crawl;
using WIISBROWSING.Core.Data;
using WIISBROWSING.Core.Util;

namespace WIISBROWSING.App.Services;

/// <summary>What the results page shows about the crawler. <see cref="State"/> is off | starting | crawling | idle | paused | full | error.</summary>
public sealed record CrawlStatus(bool On, string State, string Reason, long Pages, long Queued, long Hosts, long Max, string LastHost, long LastAt);

/// <summary>
/// Runs one profile's crawler in the background. It is off until the user turns it on; it starts a little after the browser has
/// finished starting, fetches one page at a time (and waits several seconds before it asks the same site again), and steps aside
/// whenever the user is gaming, offline, or has set a proxy (the crawler never goes around a proxy the user asked for).
/// Addresses and page text are never written to the log.
/// </summary>
public sealed class CrawlService : IDisposable
{
    private static readonly TimeSpan HeadStart = TimeSpan.FromSeconds(20);
    private static readonly TimeSpan SeedEvery = TimeSpan.FromHours(24);
    private const int MaxSeedsFromBookmarks = 500;
    private const int MaxSeedsFromHistory = 300;
    private const int MinVisitsToSeed = 3;

    private readonly ProfileData _data;
    private readonly HttpPageFetcher _fetcher = new();
    private readonly Crawler _crawler;
    private readonly CancellationTokenSource _cts = new();
    private readonly SemaphoreSlim _wake = new(0, 1);
    private readonly object _gate = new();
    private Task? _loop;
    private bool _disposed;
    private readonly long _created = Environment.TickCount64;
    private long _lastSeed;
    private long _proxyCheckedAt;
    private bool _proxyInUse;

    private volatile string _state = "off";
    private volatile string _reason = "";

    public CrawlService(ProfileData data)
    {
        _data = data;
        _crawler = new Crawler(data.WebIndex, _fetcher, new CrawlOptions { AgentToken = "WIISBROWSINGBot" });
        _data.Settings.Changed += OnSettingChanged;
    }

    private bool Wanted => !_data.IsPrivate && _data.Settings.GetBool(SettingKeys.SearchCrawl);
    private int MaxPages => Math.Clamp(_data.Settings.GetInt(SettingKeys.SearchCrawlMax, 10_000), 1_000, 100_000);

    private void OnSettingChanged(string key)
    {
        if (key is SettingKeys.SearchCrawl or SettingKeys.SearchCrawlMax) Apply();
    }

    /// <summary>Starts or stops the crawler to match the setting. Cheap; safe to call from any thread, any number of times.</summary>
    public void Apply()
    {
        lock (_gate)
        {
            if (_disposed) return;
            _crawler.Options = _crawler.Options with { MaxPages = MaxPages };
            if (Wanted && _loop is null) _loop = Task.Run(() => RunAsync(_cts.Token));
            if (!Wanted) _state = "off";
            else if (_state == "off") _state = "starting";
            try { _wake.Release(); } catch (Exception ex) when (ex is SemaphoreFullException or ObjectDisposedException) { }
        }
    }

    public CrawlStatus Status()
    {
        var s = _data.WebIndex.Stats();
        return new CrawlStatus(Wanted, Wanted ? _state : "off", _reason, s.Pages, s.Queued, s.Hosts, MaxPages, _crawler.LastHost, _crawler.LastAt);
    }

    /// <summary>The user named a site to add to the index. Returns what to tell them.</summary>
    public (bool Ok, string Message) AddSite(string input)
    {
        if (_data.IsPrivate) return (false, "Sites can't be added from a private window.");
        if (!CrawlSeeds.TryParseSite(input, out var root)) return (false, "Enter the address of a public website, like example.com.");
        CrawlSeeds.AddSites(_data.WebIndex, new[] { root }, CrawlSeeds.UserPriority);
        _data.WebIndex.Requeue(root, CrawlSeeds.UserPriority);
        try { _wake.Release(); } catch (Exception ex) when (ex is SemaphoreFullException or ObjectDisposedException) { }
        return (true, Wanted ? "Added. It will be read soon." : "Added. Turn on crawling to have it read.");
    }

    // ---- the loop -----------------------------------------------------------------------------------------------------------------

    private async Task RunAsync(CancellationToken ct)
    {
        try
        {
            // Not while the browser is still starting; but a user who has just switched it on shouldn't wait for nothing.
            var remaining = HeadStart - TimeSpan.FromMilliseconds(Environment.TickCount64 - _created);
            if (remaining > TimeSpan.Zero) await Task.Delay(remaining, ct).ConfigureAwait(false);
            int errors = 0;
            while (!ct.IsCancellationRequested)
            {
                if (!Wanted) { _state = "off"; _reason = ""; await SleepAsync(TimeSpan.FromMinutes(1), ct).ConfigureAwait(false); continue; }

                var pause = PauseReason();
                if (pause is not null) { _state = "paused"; _reason = pause; await SleepAsync(TimeSpan.FromSeconds(30), ct).ConfigureAwait(false); continue; }

                SeedFromProfileIfDue();
                _crawler.Options = _crawler.Options with { MaxPages = MaxPages };

                StepOutcome outcome;
                try
                {
                    outcome = await _crawler.StepAsync(ct).ConfigureAwait(false);
                    errors = 0;
                }
                catch (OperationCanceledException) when (ct.IsCancellationRequested) { break; }
                catch (Exception ex)    // a background worker must never take the browser down; only the kind of problem is logged
                {
                    AppLog.Warn("web index crawler step failed: " + ex.GetType().Name);
                    if (++errors >= 5)
                    {
                        _state = "error"; _reason = "The web index could not be used. It will try again later.";
                        errors = 0;
                        await SleepAsync(TimeSpan.FromMinutes(10), ct).ConfigureAwait(false);
                    }
                    else await SleepAsync(TimeSpan.FromSeconds(5), ct).ConfigureAwait(false);
                    continue;
                }

                _reason = "";
                switch (outcome)
                {
                    case StepOutcome.Idle:
                        _state = "idle";
                        await SleepAsync(TimeSpan.FromSeconds(20), ct).ConfigureAwait(false);
                        break;
                    case StepOutcome.LimitReached:
                        _state = "full";
                        await SleepAsync(TimeSpan.FromSeconds(60), ct).ConfigureAwait(false);
                        break;
                    case StepOutcome.Waiting:
                        _state = "crawling";
                        await SleepAsync(TimeSpan.FromMilliseconds(Math.Clamp(_crawler.WaitMs, 200, 5000)), ct).ConfigureAwait(false);
                        break;
                    default:
                        _state = "crawling";
                        await SleepAsync(TimeSpan.FromMilliseconds(1000), ct).ConfigureAwait(false);   // one request a second at most, across all sites
                        break;
                }
            }
        }
        catch (OperationCanceledException) { }
    }

    /// <summary>Sleeps, but wakes early when the settings change or a site is added.</summary>
    private async Task SleepAsync(TimeSpan time, CancellationToken ct) =>
        await _wake.WaitAsync(time, ct).ConfigureAwait(false);

    private string? PauseReason()
    {
        if (_data.Settings.GetBool(SettingKeys.GamingMode)) return "Gaming mode is on.";
        if (!NetworkInterface.GetIsNetworkAvailable()) return "There is no network connection.";
        var mode = _data.Settings.Get(SettingKeys.ProxyMode);
        if (mode == "custom") return "A custom proxy is set, and the crawler never goes around a proxy.";
        if (mode == "system" && SystemProxyInUse()) return "Windows is set to use a proxy, and the crawler never goes around a proxy.";
        return null;
    }

    private bool SystemProxyInUse()
    {
        long now = Environment.TickCount64;
        if (now - _proxyCheckedAt < 60_000) return _proxyInUse;
        _proxyCheckedAt = now;
        try { _proxyInUse = !HttpClient.DefaultProxy.IsBypassed(new Uri("https://example.com/")); }
        catch (Exception ex) when (ex is InvalidOperationException or NotSupportedException or WebException or System.ComponentModel.Win32Exception) { _proxyInUse = true; }   // can't tell, so don't go direct
        return _proxyInUse;
    }

    /// <summary>
    /// Once a day: the front pages of bookmarked sites and of sites visited several times. Only the site's own front page is queued,
    /// never the pages that were visited (those may have been private links).
    /// </summary>
    private void SeedFromProfileIfDue()
    {
        long now = Environment.TickCount64;
        if (_lastSeed != 0 && now - _lastSeed < (long)SeedEvery.TotalMilliseconds) return;
        _lastSeed = now == 0 ? 1 : now;
        try
        {
            var index = _data.WebIndex;
            CrawlSeeds.AddSites(index, _data.Bookmarks.All().Take(MaxSeedsFromBookmarks).Select(b => b.Url), CrawlSeeds.ProfilePriority);
            if (_data.History is { } history)
                CrawlSeeds.AddSites(index, history.TopSites(MaxSeedsFromHistory).Where(e => e.VisitCount >= MinVisitsToSeed).Select(e => e.Url), CrawlSeeds.ProfilePriority, CrawlOrigin.Visit);     // from browsing: dropped when history is cleared
        }
        catch (Exception ex) when (ex is Microsoft.Data.Sqlite.SqliteException or InvalidOperationException or ObjectDisposedException)
        {
            AppLog.Warn("seeding the web index failed: " + ex.GetType().Name);
        }
    }

    public void Dispose()
    {
        Task? loop;
        lock (_gate)
        {
            if (_disposed) return;
            _disposed = true;
            loop = _loop;
        }
        _data.Settings.Changed -= OnSettingChanged;
        _cts.Cancel();
        bool finished = true;
        try { finished = loop is null || loop.Wait(TimeSpan.FromSeconds(3)); }
        catch (AggregateException) { }
        if (finished) { _cts.Dispose(); _wake.Dispose(); }     // a step still running keeps its resources; the process is ending anyway
        _fetcher.Dispose();
    }
}
