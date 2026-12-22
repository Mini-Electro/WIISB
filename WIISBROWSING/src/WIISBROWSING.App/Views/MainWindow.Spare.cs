using System.Windows.Threading;
using WIISBROWSING.App.Browser;
using WIISBROWSING.App.Models;
using WIISBROWSING.App.Services;
using WIISBROWSING.Core.Util;

namespace WIISBROWSING.App.Views;

/// <summary>
/// One new-tab page is loaded ahead of time, so opening a tab only has to show it. Starting a fresh web view took most of a
/// second. The spare belongs to no workspace and records nothing until a real tab takes it over.
/// </summary>
public partial class MainWindow
{
    private const string NewTabUrl = "wiisb://newtab";
    private BrowserTab? _spareTab;
    private DispatcherTimer? _spareTimer;

    private void PrimeSpareSoon(int milliseconds = 700)
    {
        _spareTimer ??= NewSpareTimer();
        _spareTimer.Stop();
        _spareTimer.Interval = TimeSpan.FromMilliseconds(milliseconds);
        _spareTimer.Start();
    }

    private DispatcherTimer NewSpareTimer()
    {
        var timer = new DispatcherTimer(DispatcherPriority.ApplicationIdle);
        timer.Tick += async (_, _) => { timer.Stop(); await PrimeSpareAsync(); };
        return timer;
    }

    private async Task PrimeSpareAsync()
    {
        if (_spareTab is not null || Environment is null || _closingForReal) return;
        var spare = new BrowserTab { IsPrivate = IsPrivate, Url = NewTabUrl };
        var view = new TabWebView(spare, this);
        spare.View = view;
        _spareTab = spare;
        WebHost.Children.Add(view.Control);
        try
        {
            await view.InitializeAsync(Environment);
            if (_spareTab == spare) view.Navigate(NewTabUrl + "/");
        }
        catch (Exception ex)
        {
            AppLog.Warn("spare tab: " + ex.Message);
            if (_spareTab == spare) DropSpare();
        }
    }

    /// <summary>Gives the loaded page to <paramref name="tab"/> if it is a new-tab page and the spare is ready.</summary>
    private bool TryUseSpare(BrowserTab tab)
    {
        if (tab.View is not null || (tab.Url.Length > 0 && tab.Url.TrimEnd('/') != NewTabUrl)) return false;
        if (_spareTab?.View is not { IsReady: true } view || view.Core is not { } core || _spareTab.IsLoading) return false;
        _spareTab.View = null;
        _spareTab = null;
        view.Adopt(tab);
        tab.View = view;
        tab.Url = NewTabUrl;
        tab.Title = core.DocumentTitle;
        tab.Security = SecurityState.Internal;
        tab.Lifecycle = TabLifecycle.Background;
        view.PostJson("{\"event\":\"shown\"}");
        return true;
    }

    /// <summary>Shows imported bookmarks and history straight away.</summary>
    public void RefreshAfterImport()
    {
        foreach (var window in AppHost.Windows)
        {
            window.UpdateBookmarkBar();
            window.UpdateToolbar();
            window.DropSpare();
            window.PrimeSpareSoon();
        }
    }

    private void DropSpare()
    {
        if (_spareTab is not { } spare) return;
        _spareTab = null;
        if (spare.View is not { } view) return;
        spare.View = null;
        WebHost.Children.Remove(view.Control);
        view.Dispose();
    }
}
