using System.IO;
using System.Net.Http;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.Wpf;
using WIISBROWSING.App.Services;
using WIISBROWSING.Core.Addons;
using WIISBROWSING.Core.Util;

namespace WIISBROWSING.App.Views;

/// <summary>Store pages get an "Add to WIISBROWSING" bar; installed extensions get a toolbar button that opens their windows.</summary>
public partial class MainWindow
{
    private string? _addingExtension;       // id of the one being downloaded

    private void UpdateStoreBar()
    {
        var tab = Tabs.ActiveTab;
        var item = IsPrivate || tab is null ? null : StoreLinks.Parse(tab.Url);
        StoreBar.Visibility = item is null ? Visibility.Collapsed : Visibility.Visible;
        UpdateExtensionsButton();
        if (item is null) return;
        bool installed = ExtensionInstaller.Paths(Data.Settings).ContainsKey(item.Id);
        bool busy = _addingExtension == item.Id;
        StoreTitle.Text = installed ? "This extension is added to WIISBROWSING" : $"Extension from {item.StoreName}";
        StoreText.Text = busy ? "Downloading and checking it…"
            : installed ? "Open it from the puzzle-piece button in the toolbar."
            : "Use this button. The store's own install button only works in its own browser.";
        StoreAdd.Content = installed ? "Manage extensions" : busy ? "Adding…" : "Add to WIISBROWSING";
        StoreAdd.IsEnabled = installed || _addingExtension is null;
    }

    public void RefreshAfterExtensionChange() => UpdateStoreBar();

    private void UpdateExtensionsButton() =>
        ExtensionsBtn.Visibility = !IsPrivate && ExtensionInstaller.Paths(Data.Settings).Count > 0 ? Visibility.Visible : Visibility.Collapsed;

    private async void StoreAdd_Click(object sender, RoutedEventArgs e)
    {
        if (StoreLinks.Parse(Tabs.ActiveTab?.Url) is not { } item) return;
        if (ExtensionInstaller.Paths(Data.Settings).ContainsKey(item.Id)) { OpenInternal("extensions"); return; }
        await AddFromStoreAsync(item);
    }

    /// <summary>Download, check, ask, install. Returns the extension's name, or null if the user said no or it failed.</summary>
    public async Task<string?> AddFromStoreAsync(StoreItem item)
    {
        if (IsPrivate) { ShowToast("Extensions can't be added from a private window."); return null; }
        if (_addingExtension is not null) { ShowToast("Another extension is still being added."); return null; }
        _addingExtension = item.Id;
        UpdateStoreBar();
        PreparedExtension? prepared = null;
        try
        {
            var core = AnyCore() ?? throw new InvalidOperationException("Open a web page first, then add the extension.");
            var folder = AppHost.Profiles.FolderPath(Profile);
            prepared = await ExtensionInstaller.FetchAsync(item, core.Environment.BrowserVersionString, folder);
            if (!ConfirmExtension(prepared.Manifest, item)) return null;
            core = AnyCore() ?? throw new InvalidOperationException("Open a web page first, then add the extension.");   // tabs may have closed meanwhile
            var added = await ExtensionInstaller.InstallAsync(core.Profile, prepared, folder, Data.Settings);
            prepared = null;
            ShowToast($"Added “{added.Name}”. Open it from the puzzle-piece button.");
            return added.Name;
        }
        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or HttpRequestException or TaskCanceledException or IOException or UnauthorizedAccessException or COMException or ArgumentException)
        {
            AppLog.Error("adding an extension", ex);
            var why = ex switch
            {
                HttpRequestException or TaskCanceledException => "The store couldn't be reached. Check your internet connection.",
                COMException or ArgumentException => "The browser engine couldn't load it. It probably needs features this engine doesn't have.",
                _ => ex.Message,
            };
            Dialogs.Confirm(this, "That extension wasn't added", why, "OK", "Close");
            return null;
        }
        finally
        {
            if (prepared is not null) ExtensionInstaller.Discard(prepared);
            _addingExtension = null;
            UpdateStoreBar();
        }
    }

    private bool ConfirmExtension(ExtensionManifest m, StoreItem item)
    {
        var can = m.Warnings.Count == 0 ? "It asks for no special permissions." : "It can:\n" + string.Join("\n", m.Warnings.Select(w => "•  " + w));
        return Dialogs.Confirm(this, $"Add “{m.Name}”?",
            $"Version {m.Version} from {item.StoreName}.\n\n{can}\n\nWIISBROWSING's engine doesn't have everything Chrome and Edge have, so some extensions work only partly or not at all.",
            "Add extension", "Cancel");
    }

    private CoreWebView2? AnyCore() => Tabs.AllTabs.Select(t => t.View?.Core).FirstOrDefault(c => c is not null);

    // ---- the toolbar button: an extension's popup and settings -----------------------------------------------------------------

    private async void Extensions_Click(object sender, RoutedEventArgs e)
    {
        var menu = new ContextMenu { PlacementTarget = ExtensionsBtn };
        try
        {
            var installed = AnyCore() is { } core ? await core.Profile.GetBrowserExtensionsAsync() : null;
            var paths = ExtensionInstaller.Paths(Data.Settings);
            foreach (var extension in installed ?? (IReadOnlyList<CoreWebView2BrowserExtension>)Array.Empty<CoreWebView2BrowserExtension>())
            {
                if (!paths.TryGetValue(extension.Id, out var folder) || ReadExtension(folder) is not { } m) continue;
                var id = extension.Id;
                var name = extension.Name;
                var entry = new MenuItem { Header = name + (extension.IsEnabled ? "" : " (off)"), IsEnabled = extension.IsEnabled && (m.PopupPage ?? m.OptionsPage) is not null };
                if (m.PopupPage is not null && m.OptionsPage is not null)
                {
                    entry.Items.Add(Item("Open", () => _ = OpenExtensionPageAsync(name, id, m.PopupPage, popup: true)));
                    entry.Items.Add(Item("Settings", () => _ = OpenExtensionPageAsync(name, id, m.OptionsPage, popup: false)));
                }
                else entry.Click += (_, _) => _ = OpenExtensionPageAsync(name, id, (m.PopupPage ?? m.OptionsPage)!, m.PopupPage is not null);
                menu.Items.Add(entry);
            }
        }
        catch (Exception ex) when (ex is InvalidOperationException or COMException) { AppLog.Error("listing extensions", ex); }
        if (menu.Items.Count > 0) menu.Items.Add(new Separator());
        menu.Items.Add(Item("Manage extensions", () => OpenInternal("extensions")));
        menu.IsOpen = true;
    }

    public static ExtensionManifest? ReadExtension(string folder)
    {
        try { return ExtensionPackage.ReadManifest(folder); }
        catch (Exception e) when (e is InvalidDataException or IOException or UnauthorizedAccessException) { return null; }
    }

    /// <summary>Shows a page from inside an extension in its own small window, sharing the profile with the tabs.</summary>
    public async Task<Window?> OpenExtensionPageAsync(string title, string id, string page, bool popup)
    {
        var view = new WebView2();
        var window = new Window
        {
            Title = title, Owner = this, Content = view, ShowInTaskbar = false, WindowStartupLocation = WindowStartupLocation.CenterOwner,
            Width = popup ? 420 : 900, Height = popup ? 620 : 700,
        };
        window.SetResourceReference(BackgroundProperty, "BackgroundPrimaryBrush");
        window.Closed += (_, _) => view.Dispose();
        window.Show();
        try
        {
            await view.EnsureCoreWebView2Async(RequireEnvironment());
            var core = view.CoreWebView2;
            core.WindowCloseRequested += (_, _) => window.Close();
            core.NewWindowRequested += (_, args) => { args.Handled = true; OpenExtensionLink(args.Uri, id, title); };
            // In its own window a popup would take itself for the current page; point it at the tab behind it instead.
            if (popup && Tabs.ActiveTab?.View?.Core is { } behind) await core.AddScriptToExecuteOnDocumentCreatedAsync(CurrentTabScript(behind.Source, behind.DocumentTitle));
            core.Navigate($"chrome-extension://{id}/{page}");
            return window;
        }
        catch (Exception ex) when (ex is InvalidOperationException or COMException or ObjectDisposedException)
        {
            AppLog.Error("opening an extension page", ex);
            window.Close();
            ShowToast("That extension page couldn't be opened.");
            return null;
        }
    }

    /// <summary>Makes "which tab is active?" inside an extension popup answer with the browser's tab, found by address and title.</summary>
    private static string CurrentTabScript(string url, string title) => """
        (() => {
          if (location.protocol !== 'chrome-extension:') return;
          const url = URL, title = TITLE;
          for (const api of new Set([globalThis.chrome, globalThis.browser])) {
            const tabs = api && api.tabs;
            if (!tabs || !tabs.query) continue;
            const real = tabs.query.bind(tabs);
            const ask = (info) => new Promise((done) => real(info, done));
            tabs.query = function (info, callback) {
              const result = info && info.active === true
                ? ask({}).then((all) => { const same = all.filter((t) => t.url === url); const hit = same.find((t) => t.title === title) || same[0]; return hit ? [hit] : ask(info); })
                : ask(info);
              if (typeof callback !== 'function') return result;
              result.then(callback);
            };
          }
        })();
        """.Replace("= URL,", "= " + JsonSerializer.Serialize(url) + ",").Replace("= TITLE;", "= " + JsonSerializer.Serialize(title) + ";");

    private void OpenExtensionLink(string uri, string id, string title)
    {
        var prefix = $"chrome-extension://{id}/";
        if (uri.StartsWith(prefix, StringComparison.OrdinalIgnoreCase)) _ = OpenExtensionPageAsync(title, id, uri[prefix.Length..], popup: false);
        else OpenUrlInNewTab(uri, false, null);
    }
}
