using System.Diagnostics;
using System.IO;
using System.Net.Http;
using System.Text.Json;
using Microsoft.Data.Sqlite;
using Microsoft.Web.WebView2.Core;
using WIISBROWSING.App.Models;
using WIISBROWSING.App.Views;
using WIISBROWSING.Core.Addons;
using WIISBROWSING.Core.Import;
using WIISBROWSING.Core.Data;
using WIISBROWSING.Core.Themes;
using WIISBROWSING.Core.Urls;
using WIISBROWSING.Core.Util;

namespace WIISBROWSING.App.Services;

public static partial class InternalApi
{
    private static readonly HttpClient Download = new() { Timeout = TimeSpan.FromSeconds(60) };

    private static async Task<object?> DispatchExtraAsync(MainWindow w, BrowserTab tab, string cmd, JsonElement a)
    {
        var d = w.Data;
        switch (cmd)
        {
            case "about.info":
            {
                var asm = typeof(InternalApi).Assembly.GetName().Version?.ToString(3);
                return new
                {
                    version = asm, engine = AppHost.WebView2Version, dotnet = System.Runtime.InteropServices.RuntimeInformation.FrameworkDescription,
                    os = System.Runtime.InteropServices.RuntimeInformation.OSDescription, data = AppHost.Paths.Root, logs = AppHost.Paths.Logs, profile = w.Profile.Name,
                    profileFolder = AppHost.Profiles.FolderPath(w.Profile),
                };
            }
            case "update.info": return new { auto = UpdateService.AutoEnabled, version = typeof(InternalApi).Assembly.GetName().Version?.ToString(3), staged = UpdateService.Staged?.Offer.Version.ToString() };
            case "update.setAuto": UpdateService.SetAuto(B(a, "value")); return true;
            case "update.check": return await UpdateService.CheckNowAsync();
            case "about.openFolder": ShellOpenFolder(S(a, "which") == "logs" ? AppHost.Paths.Logs : AppHost.Paths.Root); return true;

            // ---- performance (WIISB Control) ----------------------------------------------------------------------------------------------
            case "perf.get": return ResourceMonitor.Snapshot(AppHost.Windows, w);
            case "perf.sleepTab":
                if (w.Tabs.Find(S(a, "id")) is { } t1) await w.SleepTabAsync(t1);
                return true;
            case "perf.tabs":
                return w.Tabs.AllTabs.Select(t => new
                {
                    t.Id, title = t.DisplayTitle, url = t.DisplayUrl, workspace = w.Tabs.Workspaces.FirstOrDefault(x => x.Id == t.WorkspaceId)?.Name,
                    state = t.IsSleeping ? "sleeping" : t.View is null ? "not loaded" : t == w.Tabs.ActiveTab ? "active" : "background", audible = t.IsAudible,
                    idleMinutes = (int)(DateTime.UtcNow - t.LastActive).TotalMinutes, canSleep = w.CanSleep(t), exempt = t.SleepExempt,
                });
            case "perf.wakeAll": return true;

            // ---- profiles -------------------------------------------------------------------------------------------------------------------------------
            case "profiles.list":
                return AppHost.Profiles.List().Select(p => new { p.Id, p.Name, p.Color, current = p.Id == w.Profile.Id, open = AppHost.IsProfileInUse(p.Id), p.CreatedAt });
            case "profiles.create":
            {
                var p = AppHost.Profiles.Create(S(a, "name"), S(a, "color", "#8B5CF6"));
                return new { id = p.Id };
            }
            case "profiles.rename": AppHost.Profiles.Rename(S(a, "id"), S(a, "name")); return true;
            case "profiles.open":
            {
                var p = AppHost.Profiles.Get(S(a, "id")) ?? throw new ApiException("That profile doesn't exist.");
                var existing = AppHost.Windows.FirstOrDefault(x => !x.IsPrivate && x.Profile.Id == p.Id);
                if (existing is not null) existing.BringToFront(); else AppHost.OpenWindow(p, false);
                return true;
            }
            case "profiles.delete":
            {
                var id = S(a, "id");
                if (AppHost.IsProfileInUse(id)) throw new ApiException("Close that profile's windows first.");
                AppHost.CloseProfile(id);
                AppHost.Profiles.Delete(id, B(a, "deleteData", true));
                return true;
            }

            // ---- extensions: from the Chrome and Edge stores, or an unpacked folder ----------------------------------------------------------------
            case "extensions.addFromStore":
            {
                var item = StoreLinks.Parse(S(a, "url")) ?? throw new ApiException("Paste the address of an extension's page in the Chrome Web Store or Microsoft Edge Add-ons.");
                if (ExtensionInstaller.Paths(d.Settings).ContainsKey(item.Id)) throw new ApiException("That extension is already added.");
                var name = await w.AddFromStoreAsync(item);
                return name is null ? null : new { name };
            }
            case "extensions.open":
            {
                var ext = await FindExtensionAsync(w, S(a, "id")) ?? throw new ApiException("Extension not found.");
                if (!ExtensionInstaller.Paths(d.Settings).TryGetValue(ext.Id, out var folder) || MainWindow.ReadExtension(folder) is not { } m) throw new ApiException("That extension has no page to open.");
                bool settings = B(a, "settings");
                var page = (settings ? m.OptionsPage : m.PopupPage) ?? throw new ApiException("That extension has no page to open.");
                await w.OpenExtensionPageAsync(ext.Name, ext.Id, page, !settings);
                return true;
            }
            case "extensions.list": return await ListExtensionsAsync(w);
            case "extensions.add":
            {
                var dlg = new Microsoft.Win32.OpenFolderDialog { Title = "Choose an unpacked extension folder (the one that contains manifest.json)" };
                if (dlg.ShowDialog(w) != true) return null;
                var manifest = Path.Combine(dlg.FolderName, "manifest.json");
                if (!File.Exists(manifest)) throw new ApiException("That folder has no manifest.json.");
                var info = new FileInfo(manifest);
                if (info.Length > 1_000_000) throw new ApiException("That manifest is too large.");
                using var mdoc = JsonDocument.Parse(await File.ReadAllTextAsync(manifest));
                if (!mdoc.RootElement.TryGetProperty("manifest_version", out var mv) || mv.ValueKind != JsonValueKind.Number || mv.GetInt32() is not (2 or 3))
                    throw new ApiException("Only extensions with manifest version 2 or 3 can be added.");
                var core = ProfileCore(w) ?? throw new ApiException("Open a web page first, then add the extension.");
                var ext = await core.Profile.AddBrowserExtensionAsync(dlg.FolderName);
                var paths = d.Settings.GetJson<Dictionary<string, string>>("ext.paths") ?? new();
                paths[ext.Id] = dlg.FolderName;
                d.Settings.SetJson("ext.paths", paths);
                w.RefreshAfterExtensionChange();
                return new { id = ext.Id, name = ext.Name };
            }
            case "extensions.enable":
            {
                var ext = await FindExtensionAsync(w, S(a, "id")) ?? throw new ApiException("Extension not found.");
                await ext.EnableAsync(B(a, "enabled"));
                return true;
            }
            case "extensions.remove":
            {
                var ext = await FindExtensionAsync(w, S(a, "id")) ?? throw new ApiException("Extension not found.");
                await ext.RemoveAsync();
                ExtensionInstaller.Forget(ext.Id, AppHost.Profiles.FolderPath(w.Profile), d.Settings);
                w.RefreshAfterExtensionChange();
                return true;
            }

            // ---- import from other browsers & backup -------------------------------------------------------------------------------------------------
            case "import.detect":
                return (await Task.Run(BrowserImporter.Detect)).Select(x => new { x.Id, x.Browser, x.Profile, bookmarks = x.HasBookmarks, history = x.HasHistory });
            case "import.run":
            {
                if (w.IsPrivate) throw new ApiException("Importing isn't available in a private window.");
                var ids = a.ValueKind == JsonValueKind.Object && a.TryGetProperty("ids", out var list) && list.ValueKind == JsonValueKind.Array
                    ? list.EnumerateArray().Where(x => x.ValueKind == JsonValueKind.String).Select(x => x.GetString()!).Take(40).ToArray() : Array.Empty<string>();
                if (ids.Length == 0) throw new ApiException("Pick at least one browser profile.");
                bool marks = B(a, "bookmarks", true), history = B(a, "history", true);
                var results = await Task.Run(() => BrowserImporter.Run(ids, marks, history, d));   // off the UI thread: large histories take a while
                AppHost.AppSettings.SetBool(BrowserImporter.DoneKey, true);
                w.RefreshAfterImport();
                return results;
            }
            case "import.dismiss":
                AppHost.AppSettings.SetBool(BrowserImporter.DoneKey, true);
                return true;
            case "backup.export": return await ExportBackupAsync(w);
            case "backup.import": return await ImportBackupAsync(w);

            default: return await DispatchSearchAsync(w, tab, cmd, a);
        }
    }

    private static CoreWebView2? ProfileCore(MainWindow w) =>
        w.Tabs.AllTabs.Select(t => t.View?.Core).FirstOrDefault(c => c is not null);

    private static async Task<IReadOnlyList<CoreWebView2BrowserExtension>> ExtensionsAsync(MainWindow w)
    {
        var core = ProfileCore(w);
        return core is null ? Array.Empty<CoreWebView2BrowserExtension>() : await core.Profile.GetBrowserExtensionsAsync();
    }

    private static async Task<CoreWebView2BrowserExtension?> FindExtensionAsync(MainWindow w, string id) =>
        (await ExtensionsAsync(w)).FirstOrDefault(e => e.Id == id);

    private static async Task<object> ListExtensionsAsync(MainWindow w)
    {
        var paths = ExtensionInstaller.Paths(w.Data.Settings);
        var list = new List<object>();
        foreach (var e in await ExtensionsAsync(w))
        {
            var m = paths.TryGetValue(e.Id, out var folder) ? MainWindow.ReadExtension(folder) : null;
            if (m is null && !paths.ContainsKey(e.Id)) continue;       // the engine's own built-in components aren't the user's
            list.Add(new
            {
                e.Id, e.Name, enabled = e.IsEnabled, version = m?.Version ?? "", permissions = m?.Warnings ?? (IReadOnlyList<string>)Array.Empty<string>(),
                popup = m?.PopupPage is not null, settings = m?.OptionsPage is not null,
            });
        }
        return new { extensions = list, available = ProfileCore(w) is not null };
    }

    private static void ShellOpenFolder(string path)
    {
        try { Process.Start(new ProcessStartInfo("explorer.exe", $"\"{path}\"") { UseShellExecute = true }); }
        catch (Exception ex) when (ex is System.ComponentModel.Win32Exception or InvalidOperationException) { }
    }

    // ---- filter lists ---------------------------------------------------------------------------------------------------------------------

    /// <summary>Downloads the public EasyList / EasyPrivacy lists when the user asks. They are saved untouched in the browser's data folder.</summary>
    private static async Task<object> UpdateFilterListsAsync()
    {
        var results = new List<object>();
        foreach (var (name, url) in new[] { ("easylist.txt", "https://easylist.to/easylist/easylist.txt"), ("easyprivacy.txt", "https://easylist.to/easylist/easyprivacy.txt") })
        {
            try
            {
                using var resp = await Download.GetAsync(url);
                resp.EnsureSuccessStatusCode();
                var text = await resp.Content.ReadAsStringAsync();
                if (text.Length < 1000 || text.Length > 20_000_000 || !text.Contains("Adblock", StringComparison.OrdinalIgnoreCase)) throw new InvalidDataException("Unexpected file.");
                await File.WriteAllTextAsync(Path.Combine(AppHost.Paths.AdBlockLists, name), text);
                results.Add(new { name, ok = true, bytes = text.Length });
            }
            catch (Exception ex) when (ex is HttpRequestException or TaskCanceledException or InvalidDataException or IOException)
            {
                results.Add(new { name, ok = false, error = ex.Message });
            }
        }
        AppHost.ReloadAdBlock();
        foreach (var window in AppHost.Windows)
            foreach (var t in window.Tabs.AllTabs) t.View?.RefreshBlockFilters();
        return new { results, rules = AppHost.AdBlock.RuleCount, unsupported = AppHost.AdBlock.UnsupportedLines };
    }

    /// <summary>Clearing history also empties the part of the crawler's to-do list that came from browsing (links on pages read, much-visited sites).</summary>
    private static void ForgetBrowsingQueue(MainWindow w)
    {
        if (!w.IsPrivate) w.Data.WebIndex.ClearQueue();
    }

    private static async Task<object> ClearBrowsingDataAsync(MainWindow w, string kind)
    {
        var d = w.Data;
        if (kind == "history") { d.History?.Clear(); ForgetBrowsingQueue(w); }
        var core = ProfileCore(w);
        if (core is null) return new { ok = kind == "history", note = "Open a page first to clear engine data." };
        var kinds = kind switch
        {
            "cookies" => CoreWebView2BrowsingDataKinds.Cookies,
            "cache" => CoreWebView2BrowsingDataKinds.DiskCache | CoreWebView2BrowsingDataKinds.CacheStorage,
            "sitedata" => CoreWebView2BrowsingDataKinds.AllSite,
            "all" => CoreWebView2BrowsingDataKinds.AllSite | CoreWebView2BrowsingDataKinds.DiskCache | CoreWebView2BrowsingDataKinds.CacheStorage | CoreWebView2BrowsingDataKinds.BrowsingHistory,
            _ => (CoreWebView2BrowsingDataKinds)0,
        };
        if (kind == "all") { d.History?.Clear(); ForgetBrowsingQueue(w); }
        if (kinds != 0) await core.Profile.ClearBrowsingDataAsync(kinds);
        return new { ok = true };
    }

    // ---- backup -----------------------------------------------------------------------------------------------------------------------------

    private sealed class Backup
    {
        public int Version { get; set; } = 1;
        public string App { get; set; } = "WIISBROWSING";
        public List<BackupFolder> Folders { get; set; } = new();
        public List<BackupBookmark> Bookmarks { get; set; } = new();
        public List<SpeedDialEntry> SpeedDial { get; set; } = new();
        public List<Note> Notes { get; set; } = new();
        public List<ThemeDef> Themes { get; set; } = new();
        public List<WorkspaceRecord> Workspaces { get; set; } = new();
    }

    private sealed record BackupFolder(long Id, long? ParentId, string Name);
    private sealed record BackupBookmark(long? FolderId, string Url, string Title);

    private static async Task<object> ExportBackupAsync(MainWindow w)
    {
        var d = w.Data;
        var b = new Backup
        {
            Folders = d.Bookmarks.AllFolders().Select(f => new BackupFolder(f.Id, f.ParentId, f.Name)).ToList(),
            Bookmarks = d.Bookmarks.All().Select(x => new BackupBookmark(x.FolderId, x.Url, x.Title)).ToList(),
            SpeedDial = d.SpeedDial.List().ToList(), Notes = d.Notes.List().ToList(), Themes = AppHost.Theme.Custom.ToList(),
            Workspaces = w.Tabs.Workspaces.Select((x, i) => new WorkspaceRecord(x.Id, x.Name, x.Icon, x.Color, i, x.Hidden)).ToList(),
        };
        var dlg = new Microsoft.Win32.SaveFileDialog { Filter = "WIISBROWSING backup (*.wiisbbackup)|*.wiisbbackup", FileName = $"WIISBROWSING backup {DateTime.Now:yyyy-MM-dd}" };
        if (dlg.ShowDialog(w) != true) return new { saved = false };
        await File.WriteAllTextAsync(dlg.FileName, JsonSerializer.Serialize(b, new JsonSerializerOptions { WriteIndented = true }));
        return new { saved = true, bookmarks = b.Bookmarks.Count, notes = b.Notes.Count, themes = b.Themes.Count, note = "The backup has bookmarks, notes, Speed Dial, workspaces and custom themes. It does not contain cookies, passwords or history." };
    }

    private static async Task<object?> ImportBackupAsync(MainWindow w)
    {
        var d = w.Data;
        var dlg = new Microsoft.Win32.OpenFileDialog { Filter = "WIISBROWSING backup (*.wiisbbackup)|*.wiisbbackup", Title = "Restore from a backup" };
        if (dlg.ShowDialog(w) != true) return null;
        var info = new FileInfo(dlg.FileName);
        if (info.Length > 50_000_000) throw new ApiException("That file is too large to be a backup.");
        Backup? b;
        try { b = JsonSerializer.Deserialize<Backup>(await File.ReadAllTextAsync(dlg.FileName)); }
        catch (JsonException) { throw new ApiException("That isn't a valid WIISBROWSING backup."); }
        if (b is null || b.App != "WIISBROWSING" || b.Version != 1) throw new ApiException("That backup isn't from a compatible version.");

        // Merge, never overwrite: existing items stay untouched.
        var map = new Dictionary<long, long>();
        foreach (var f in b.Folders.OrderBy(f => f.ParentId is null ? 0 : 1))
            map[f.Id] = d.Bookmarks.AddFolder(f.Name, f.ParentId is { } p && map.TryGetValue(p, out var np) ? np : null);
        int added = 0;
        foreach (var bm in b.Bookmarks)
        {
            if (!BookmarkStore.IsValidUrl(bm.Url) || d.Bookmarks.IsBookmarked(bm.Url)) continue;
            d.Bookmarks.Add(bm.Url, bm.Title, bm.FolderId is { } fid && map.TryGetValue(fid, out var nf) ? nf : null);
            added++;
        }
        var haveUrls = d.SpeedDial.List().Select(s => s.Url).ToHashSet();
        foreach (var s in b.SpeedDial.Where(s => !haveUrls.Contains(s.Url) && BookmarkStore.IsValidUrl(s.Url))) d.SpeedDial.Add(s.Title, s.Url);
        foreach (var n in b.Notes) d.Notes.Add(n.Title, n.Body, n.Url);
        int themes = 0;
        foreach (var t in b.Themes) { if (ThemeCatalog.TryValidate(t, out _)) { t.Id = ""; AppHost.Theme.SaveCustom(t); themes++; } }
        return new { bookmarks = added, notes = b.Notes.Count, themes };
    }
}

/// <summary>Measures the browser's own processes (the app plus the WebView2 processes it started).</summary>
public static class ResourceMonitor
{
    private static readonly Dictionary<int, (TimeSpan Cpu, DateTime At)> Last = new();

    public static object Snapshot(IEnumerable<MainWindow> windows, MainWindow current)
    {
        var now = DateTime.UtcNow;
        var pids = new Dictionary<int, string> { [Environment.ProcessId] = "Browser app" };
        foreach (var env in windows.Select(x => x.Environment).Where(e => e is not null).Distinct())
        {
            try { foreach (var p in env!.GetProcessInfos()) pids[p.ProcessId] = p.Kind.ToString(); }
            catch (Exception ex) when (ex is InvalidOperationException or System.Runtime.InteropServices.COMException) { }
        }
        long totalMem = 0; double totalCpu = 0;
        var rows = new List<object>();
        foreach (var (pid, kind) in pids)
        {
            try
            {
                using var proc = Process.GetProcessById(pid);
                long mem = proc.WorkingSet64;
                double cpu = 0;
                var cpuTime = proc.TotalProcessorTime;
                if (Last.TryGetValue(pid, out var prev) && now > prev.At)
                    cpu = Math.Max(0, (cpuTime - prev.Cpu).TotalSeconds / (now - prev.At).TotalSeconds / Environment.ProcessorCount * 100);
                Last[pid] = (cpuTime, now);
                totalMem += mem; totalCpu += cpu;
                rows.Add(new { pid, kind, memoryMb = Math.Round(mem / 1048576.0, 1), cpu = Math.Round(cpu, 1) });
            }
            catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or System.ComponentModel.Win32Exception) { Last.Remove(pid); }
        }
        var all = windows.SelectMany(x => x.Tabs.AllTabs).ToList();
        return new
        {
            memoryMb = Math.Round(totalMem / 1048576.0, 0), cpu = Math.Round(totalCpu, 1), processes = rows.Count, processList = rows,
            tabs = all.Count, tabsActive = all.Count(t => t.View is not null), tabsSleeping = all.Count(t => t.IsSleeping), windows = windows.Count(),
            downloads = current.Downloads.ActiveCount, adblockTotal = AppHost.AdBlock.Counters.Total,
            mode = current.Data.Settings.Get(SettingKeys.PerfMode), sleepMinutes = current.Data.Settings.GetInt(SettingKeys.SleepMinutes, 30), gaming = current.Data.Settings.GetBool(SettingKeys.GamingMode),
            cores = Environment.ProcessorCount,
        };
    }
}

/// <summary>Brings bookmarks and history over from the other browsers on this PC. The reading is done by <see cref="BrowserImport"/>.</summary>
public static class BrowserImporter
{
    public const string DoneKey = "import.done";     // set once the user has imported or said no thanks

    public static IReadOnlyList<ImportSource> Detect() => BrowserImport.Detect(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
        Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData));

    public sealed record Result(string Name, int Bookmarks, int History, string Error);

    public static List<Result> Run(IReadOnlyCollection<string> ids, bool bookmarks, bool history, ProfileData data)
    {
        var results = new List<Result>();
        var found = Detect();
        foreach (var source in found.Where(s => ids.Contains(s.Id)))
        {
            var name = found.Count(s => s.Browser == source.Browser) > 1 ? $"{source.Browser} ({source.Profile})" : source.Browser;
            int added = 0, pages = 0;
            string error = "";
            try
            {
                if (bookmarks && source.HasBookmarks) added = data.Bookmarks.ImportTree("Imported from " + name, BrowserImport.ReadBookmarks(source)).Added;
                if (history && source.HasHistory && data.History is { } store) pages = store.Import(BrowserImport.ReadHistory(source));
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException or JsonException or SqliteException)
            {
                AppLog.Warn($"import from {source.Id}: {ex.Message}");
                error = $"Couldn't read it. Close {source.Browser} and try again.";
            }
            results.Add(new Result(name, added, pages, error));
        }
        return results;
    }
}
