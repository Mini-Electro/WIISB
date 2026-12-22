using Microsoft.Data.Sqlite;
using WIISBROWSING.Core.Data;
using WIISBROWSING.Core.Import;
using WIISBROWSING.Core.Privacy;
using Xunit;

namespace WIISBROWSING.UnitTests;

public sealed class BrowserImportTests : IDisposable
{
    private readonly string _root = Path.Combine(Path.GetTempPath(), "wiisb-import-test-" + Guid.NewGuid().ToString("N"));
    private string Local => Path.Combine(_root, "local");
    private string Roaming => Path.Combine(_root, "roaming");

    public void Dispose()
    {
        try { Directory.Delete(_root, true); } catch (IOException) { }
    }

    private static void Sql(string file, params string[] statements)
    {
        using var c = new SqliteConnection(new SqliteConnectionStringBuilder { DataSource = file, Pooling = false }.ToString());
        c.Open();
        foreach (var s in statements) { using var cmd = c.CreateCommand(); cmd.CommandText = s; cmd.ExecuteNonQuery(); }
    }

    private void MakeChrome(string profileDir, string profileName)
    {
        var root = Path.Combine(Local, @"Google\Chrome\User Data");
        var profile = Path.Combine(root, profileDir);
        Directory.CreateDirectory(profile);
        File.WriteAllText(Path.Combine(root, "Local State"), "{\"profile\":{\"info_cache\":{\"" + profileDir + "\":{\"name\":\"" + profileName + "\"}}}}");
        File.WriteAllText(Path.Combine(profile, "Bookmarks"), """
            {"roots":{
              "bookmark_bar":{"type":"folder","name":"Bookmarks bar","children":[
                {"type":"url","name":"Example","url":"https://example.com/"},
                {"type":"folder","name":"Empty","children":[]},
                {"type":"folder","name":"Games","children":[{"type":"url","name":"Play","url":"https://play.example.org/"}]},
                {"type":"url","name":"Script","url":"javascript:alert(1)"}]},
              "other":{"type":"folder","name":"Other bookmarks","children":[{"type":"url","name":"Later","url":"https://later.example.net/"}]}
            }}
            """);
        // 13_344_473_600_000_000 = microseconds since 1601 for 1 700 000 000 000 ms since 1970.
        Sql(Path.Combine(profile, "History"),
            "CREATE TABLE urls(id INTEGER PRIMARY KEY, url TEXT, title TEXT, visit_count INTEGER, last_visit_time INTEGER, hidden INTEGER DEFAULT 0)",
            "INSERT INTO urls(url,title,visit_count,last_visit_time) VALUES('https://example.com/','Example',7,13344473600000000)",
            "INSERT INTO urls(url,title,visit_count,last_visit_time) VALUES('chrome://settings/','Settings',3,13344473600000000)",
            "INSERT INTO urls(url,title,visit_count,last_visit_time,hidden) VALUES('https://hidden.example/','x',1,13344473600000000,1)");
    }

    [Fact]
    public void Finds_every_profile_with_its_name()
    {
        MakeChrome("Default", "Scott");
        var ff = Path.Combine(Roaming, @"Mozilla\Firefox\Profiles\abc123.default-release");
        Directory.CreateDirectory(ff);
        File.WriteAllText(Path.Combine(ff, "places.sqlite"), "");
        var opera = Path.Combine(Roaming, @"Opera Software\Opera GX Stable");
        Directory.CreateDirectory(opera);
        File.WriteAllText(Path.Combine(opera, "Bookmarks"), "{}");

        var found = BrowserImport.Detect(Local, Roaming);

        Assert.Equal(new[] { "chrome:Default", "operagx:main", "firefox:abc123.default-release" }, found.Select(s => s.Id));
        Assert.Equal("Scott", found[0].Profile);
        Assert.Equal("default-release", found[2].Profile);
        Assert.False(found[1].HasHistory);
    }

    [Fact]
    public void Nothing_installed_finds_nothing() => Assert.Empty(BrowserImport.Detect(Local, Roaming));

    [Fact]
    public void Chromium_bookmarks_keep_folders_and_importing_twice_adds_nothing()
    {
        MakeChrome("Default", "Me");
        var source = BrowserImport.Detect(Local, Roaming).Single();
        using var data = ProfileData.OpenInMemory();

        var first = data.Bookmarks.ImportTree("Imported from Chrome", BrowserImport.ReadBookmarks(source));
        var second = data.Bookmarks.ImportTree("Imported from Chrome", BrowserImport.ReadBookmarks(source));

        Assert.Equal((3, 1), first);      // the javascript: entry is left out
        Assert.Equal(0, second.Added);
        var root = data.Bookmarks.Folders(null).Single(f => f.Name == "Imported from Chrome");
        Assert.Equal(new[] { "Games", "Other bookmarks" }, data.Bookmarks.Folders(root.Id).Select(f => f.Name));
        Assert.Equal("https://example.com/", data.Bookmarks.InFolder(root.Id).Single().Url);
    }

    [Fact]
    public void Chromium_history_converts_times_and_skips_internal_and_hidden_pages()
    {
        MakeChrome("Default", "Me");
        var visits = BrowserImport.ReadHistory(BrowserImport.Detect(Local, Roaming).Single());

        var only = Assert.Single(visits);
        Assert.Equal(("https://example.com/", "Example", 7, 1_700_000_000_000L), (only.Url, only.Title, only.Visits, only.LastVisitMs));
    }

    [Fact]
    public void Firefox_bookmarks_and_history_are_read()
    {
        var ff = Path.Combine(Roaming, @"Mozilla\Firefox\Profiles\x.default");
        Directory.CreateDirectory(ff);
        Sql(Path.Combine(ff, "places.sqlite"),
            "CREATE TABLE moz_places(id INTEGER PRIMARY KEY, url TEXT, title TEXT, visit_count INTEGER, last_visit_date INTEGER, hidden INTEGER DEFAULT 0)",
            "CREATE TABLE moz_bookmarks(id INTEGER PRIMARY KEY, parent INTEGER, type INTEGER, title TEXT, fk INTEGER, position INTEGER)",
            "INSERT INTO moz_places VALUES(1,'https://mozilla.example/','Fox',2,1700000000000000,0)",
            "INSERT INTO moz_bookmarks VALUES(1,0,2,'root',NULL,0)",
            "INSERT INTO moz_bookmarks VALUES(2,1,2,'toolbar',NULL,0)",
            "INSERT INTO moz_bookmarks VALUES(3,2,1,'Fox page',1,0)");
        var source = BrowserImport.Detect(Local, Roaming).Single();

        var tree = BrowserImport.ReadBookmarks(source);
        var visit = Assert.Single(BrowserImport.ReadHistory(source));

        Assert.Equal("https://mozilla.example/", tree.Single().Children.Single().Url);
        Assert.Equal(1_700_000_000_000L, visit.LastVisitMs);
    }

    [Fact]
    public void Importing_history_twice_changes_nothing_and_keeps_newer_local_data()
    {
        using var data = ProfileData.OpenInMemory();
        var history = data.History!;
        history.RecordVisit("https://a.example/", "Mine", 5_000);
        var incoming = new List<ImportedVisit>
        {
            new("https://a.example/", "Theirs", 9, 1_000),
            new("https://b.example/search", "Blue kettle reviews", 2, 2_000),
        };

        Assert.Equal(1, history.Import(incoming));
        Assert.Equal(0, history.Import(incoming));

        var a = history.Query("a.example").Single();
        Assert.Equal(("Mine", 9, 5_000L), (a.Title, a.VisitCount, a.LastVisit));
        Assert.Single(history.Matching(new[] { "kettle", "blue" }));
        history.DeleteRange(1_500, 2_500);
        Assert.Empty(history.Query("b.example"));
    }

    [Fact]
    public void Only_listed_domains_are_asked_about_until_the_list_is_very_long()
    {
        var engine = new AdBlockEngine();
        engine.Load(new[] { "||ads.example^" });
        Assert.Equal(new[] { "*://*.ads.example/*", "*://ads.example/*" }, engine.RequestPatterns()!.OrderBy(p => p, StringComparer.Ordinal));

        engine.Load(Enumerable.Range(0, AdBlockEngine.MaxPatternDomains + 1).Select(i => $"||tracker{i}.example^"));
        Assert.Null(engine.RequestPatterns());
    }
}
