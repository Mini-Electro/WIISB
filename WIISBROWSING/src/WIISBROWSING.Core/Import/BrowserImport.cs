using System.Text.Json;
using Microsoft.Data.Sqlite;

namespace WIISBROWSING.Core.Import;

/// <summary>One profile of another browser found on this PC.</summary>
public sealed record ImportSource(string Id, string Browser, string Profile, string Folder, bool Firefox, bool HasBookmarks, bool HasHistory);

/// <summary>A bookmark (it has an address) or a folder (it has children).</summary>
public sealed record ImportedNode(string Name, string? Url, IReadOnlyList<ImportedNode> Children);

public sealed record ImportedVisit(string Url, string Title, int Visits, long LastVisitMs);

/// <summary>
/// Reads bookmarks and history from other browsers' own files. Their files are never changed: each one is copied to a temporary
/// file, the copy is read and then deleted. Passwords and cookies are never touched; other browsers lock those to themselves.
/// </summary>
public static class BrowserImport
{
    public const int MaxHistory = 20_000;
    private const int MaxDepth = 24;
    private const long MaxBookmarkFile = 50_000_000;

    private static readonly (string Id, string Name, bool Roaming, string Path, bool SingleProfile)[] Chromium =
    {
        ("chrome", "Google Chrome", false, @"Google\Chrome\User Data", false),
        ("edge", "Microsoft Edge", false, @"Microsoft\Edge\User Data", false),
        ("brave", "Brave", false, @"BraveSoftware\Brave-Browser\User Data", false),
        ("vivaldi", "Vivaldi", false, @"Vivaldi\User Data", false),
        ("chromium", "Chromium", false, @"Chromium\User Data", false),
        ("opera", "Opera", true, @"Opera Software\Opera Stable", true),
        ("operagx", "Opera GX", true, @"Opera Software\Opera GX Stable", true),
    };

    public static IReadOnlyList<ImportSource> Detect(string localAppData, string roamingAppData)
    {
        var found = new List<ImportSource>();
        foreach (var b in Chromium)
        {
            var root = Path.Combine(b.Roaming ? roamingAppData : localAppData, b.Path);
            if (!Directory.Exists(root)) continue;
            var names = ProfileNames(Path.Combine(root, "Local State"));
            var folders = new List<(string Key, string Folder)>();
            if (b.SingleProfile)
            {
                // Opera keeps its one profile in the folder itself (older versions) or in "Default", plus optional side profiles.
                folders.Add(("main", root));
                folders.Add(("Default", Path.Combine(root, "Default")));
                folders.AddRange(Subfolders(Path.Combine(root, "_side_profiles")).Select(p => (Path.GetFileName(p), p)));
            }
            else
            {
                folders.AddRange(Subfolders(root)
                    .Where(p => Path.GetFileName(p) is var n && (n == "Default" || n.StartsWith("Profile ", StringComparison.Ordinal)))
                    .Select(p => (Path.GetFileName(p), p)));
            }
            foreach (var (key, folder) in folders)
            {
                bool marks = File.Exists(Path.Combine(folder, "Bookmarks"));
                bool history = File.Exists(Path.Combine(folder, "History"));
                if (!marks && !history) continue;
                var profile = names.GetValueOrDefault(key) ?? (key is "main" or "Default" ? "Main profile" : key);
                found.Add(new ImportSource(b.Id + ":" + key, b.Name, profile, folder, false, marks, history));
            }
        }

        foreach (var folder in Subfolders(Path.Combine(roamingAppData, @"Mozilla\Firefox\Profiles")))
        {
            if (!File.Exists(Path.Combine(folder, "places.sqlite"))) continue;
            var dir = Path.GetFileName(folder);
            var name = dir.Contains('.') ? dir[(dir.IndexOf('.') + 1)..] : dir;     // "a1b2c3d4.default-release"
            found.Add(new ImportSource("firefox:" + dir, "Mozilla Firefox", name, folder, true, true, true));
        }
        return found;
    }

    private static IEnumerable<string> Subfolders(string path)
    {
        try { return Directory.Exists(path) ? Directory.GetDirectories(path) : Array.Empty<string>(); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { return Array.Empty<string>(); }
    }

    private static Dictionary<string, string> ProfileNames(string localState)
    {
        var names = new Dictionary<string, string>();
        try
        {
            if (!File.Exists(localState) || new FileInfo(localState).Length > MaxBookmarkFile) return names;
            using var doc = JsonDocument.Parse(ReadShared(localState));
            if (doc.RootElement.TryGetProperty("profile", out var p) && p.TryGetProperty("info_cache", out var cache) && cache.ValueKind == JsonValueKind.Object)
                foreach (var entry in cache.EnumerateObject())
                    if (entry.Value.ValueKind == JsonValueKind.Object && entry.Value.TryGetProperty("name", out var n) && n.GetString() is { Length: > 0 } name)
                        names[entry.Name] = name;
        }
        catch (Exception ex) when (ex is IOException or JsonException or UnauthorizedAccessException) { }
        return names;
    }

    // ---- bookmarks ---------------------------------------------------------------------------------------------------------

    public static IReadOnlyList<ImportedNode> ReadBookmarks(ImportSource source)
    {
        if (!source.HasBookmarks) return Array.Empty<ImportedNode>();
        return source.Firefox ? ReadFirefoxBookmarks(source) : ReadChromiumBookmarks(Path.Combine(source.Folder, "Bookmarks"));
    }

    private static IReadOnlyList<ImportedNode> ReadChromiumBookmarks(string path)
    {
        if (new FileInfo(path).Length > MaxBookmarkFile) throw new InvalidDataException("The bookmarks file is too large.");
        using var doc = JsonDocument.Parse(ReadShared(path), new JsonDocumentOptions { MaxDepth = 256 });
        var top = new List<ImportedNode>();
        if (!doc.RootElement.TryGetProperty("roots", out var roots) || roots.ValueKind != JsonValueKind.Object) return top;
        foreach (var root in roots.EnumerateObject())
        {
            if (root.Value.ValueKind != JsonValueKind.Object) continue;
            var kids = Children(root.Value, 0);
            if (kids.Count == 0) continue;
            // What sat on the bookmarks bar stays at the top; the other roots keep their folder.
            if (root.Name == "bookmark_bar") top.AddRange(kids);
            else top.Add(new ImportedNode(Text(root.Value, "name", "Other bookmarks"), null, kids));
        }
        return top;

        static List<ImportedNode> Children(JsonElement node, int depth)
        {
            var list = new List<ImportedNode>();
            if (depth > MaxDepth || !node.TryGetProperty("children", out var kids) || kids.ValueKind != JsonValueKind.Array) return list;
            foreach (var k in kids.EnumerateArray())
            {
                var type = Text(k, "type", "");
                if (type == "folder")
                {
                    var inner = Children(k, depth + 1);
                    if (inner.Count > 0) list.Add(new ImportedNode(Text(k, "name", "Folder"), null, inner));
                }
                else if (type == "url") list.Add(new ImportedNode(Text(k, "name", ""), Text(k, "url", ""), Array.Empty<ImportedNode>()));
            }
            return list;
        }

        static string Text(JsonElement e, string key, string fallback) =>
            e.ValueKind == JsonValueKind.Object && e.TryGetProperty(key, out var v) && v.ValueKind == JsonValueKind.String && v.GetString() is { Length: > 0 } s ? s : fallback;
    }

    private static IReadOnlyList<ImportedNode> ReadFirefoxBookmarks(ImportSource source) =>
        WithCopy(Path.Combine(source.Folder, "places.sqlite"), conn =>
        {
            var rows = new List<(long Id, long Parent, int Type, string Title, string? Url)>();
            using (var cmd = conn.CreateCommand())
            {
                cmd.CommandText = "SELECT b.id, b.parent, b.type, COALESCE(b.title,''), p.url FROM moz_bookmarks b LEFT JOIN moz_places p ON p.id = b.fk ORDER BY b.parent, b.position";
                using var r = cmd.ExecuteReader();
                while (r.Read()) rows.Add((r.GetInt64(0), r.GetInt64(1), r.GetInt32(2), r.GetString(3), r.IsDBNull(4) ? null : r.GetString(4)));
            }
            var byParent = rows.ToLookup(x => x.Parent);
            List<ImportedNode> Build(long parent, int depth)
            {
                var list = new List<ImportedNode>();
                if (depth > MaxDepth) return list;
                foreach (var n in byParent[parent])
                {
                    if (n.Type == 2)
                    {
                        var inner = Build(n.Id, depth + 1);
                        if (inner.Count > 0) list.Add(new ImportedNode(string.IsNullOrWhiteSpace(n.Title) ? "Folder" : n.Title, null, inner));
                    }
                    else if (n.Type == 1 && n.Url is not null) list.Add(new ImportedNode(n.Title, n.Url, Array.Empty<ImportedNode>()));
                }
                return list;
            }
            return (IReadOnlyList<ImportedNode>)Build(1, 0);     // 1 = Firefox's root folder
        });

    // ---- history -----------------------------------------------------------------------------------------------------------

    public static IReadOnlyList<ImportedVisit> ReadHistory(ImportSource source, int max = MaxHistory)
    {
        if (!source.HasHistory) return Array.Empty<ImportedVisit>();
        max = Math.Clamp(max, 1, MaxHistory);
        var path = Path.Combine(source.Folder, source.Firefox ? "places.sqlite" : "History");
        var sql = source.Firefox
            ? "SELECT url, COALESCE(title,''), visit_count, last_visit_date FROM moz_places WHERE hidden = 0 AND visit_count > 0 AND last_visit_date IS NOT NULL ORDER BY last_visit_date DESC LIMIT $n"
            : "SELECT url, COALESCE(title,''), visit_count, last_visit_time FROM urls WHERE hidden = 0 AND last_visit_time > 0 ORDER BY last_visit_time DESC LIMIT $n";
        return WithCopy(path, conn =>
        {
            using var cmd = conn.CreateCommand();
            cmd.CommandText = sql;
            cmd.Parameters.AddWithValue("$n", max);
            using var r = cmd.ExecuteReader();
            var list = new List<ImportedVisit>();
            while (r.Read())
            {
                var url = r.IsDBNull(0) ? "" : r.GetString(0);
                if (!IsWeb(url)) continue;
                long raw = r.GetInt64(3);
                // Chromium counts microseconds from 1601, Firefox microseconds from 1970.
                long ms = source.Firefox ? raw / 1000 : raw / 1000 - 11_644_473_600_000L;
                if (ms <= 0) continue;
                list.Add(new ImportedVisit(url, r.GetString(1), (int)Math.Clamp(r.GetInt64(2), 1, 1_000_000), ms));
            }
            return (IReadOnlyList<ImportedVisit>)list;
        });
    }

    public static bool IsWeb(string? url) =>
        url is { Length: < 4096 } && Uri.TryCreate(url, UriKind.Absolute, out var u) && (u.Scheme == Uri.UriSchemeHttp || u.Scheme == Uri.UriSchemeHttps);

    // ---- reading files another program may have open ---------------------------------------------------------------------------

    private static byte[] ReadShared(string path)
    {
        using var s = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        using var ms = new MemoryStream();
        s.CopyTo(ms);
        var bytes = ms.ToArray();
        // JsonDocument doesn't accept a byte-order mark.
        return bytes is [0xEF, 0xBB, 0xBF, ..] ? bytes[3..] : bytes;
    }

    private static T WithCopy<T>(string database, Func<SqliteConnection, T> read)
    {
        var folder = Path.Combine(Path.GetTempPath(), "wiisb-import-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(folder);
        try
        {
            var copy = Path.Combine(folder, "copy.db");
            foreach (var suffix in new[] { "", "-wal", "-journal" })
            {
                if (suffix.Length > 0 && !File.Exists(database + suffix)) continue;
                using var from = new FileStream(database + suffix, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
                using var to = File.Create(copy + suffix);
                from.CopyTo(to);
            }
            using var conn = new SqliteConnection(new SqliteConnectionStringBuilder { DataSource = copy, Mode = SqliteOpenMode.ReadWrite, Pooling = false }.ToString());
            conn.Open();
            return read(conn);
        }
        finally
        {
            try { Directory.Delete(folder, true); } catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        }
    }
}
