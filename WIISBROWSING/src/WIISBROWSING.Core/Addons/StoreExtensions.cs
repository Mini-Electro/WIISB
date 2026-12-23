using System.Buffers.Binary;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace WIISBROWSING.Core.Addons;

public enum ExtensionStore { Chrome, Edge }

/// <summary>One extension in one of the two stores.</summary>
public sealed record StoreItem(ExtensionStore Store, string Id)
{
    public string StoreName => Store == ExtensionStore.Chrome ? "Chrome Web Store" : "Microsoft Edge Add-ons";
}

public static partial class StoreLinks
{
    [GeneratedRegex("^[a-p]{32}$")]
    private static partial Regex IdPattern();

    public static bool IsId(string? s) => s is not null && IdPattern().IsMatch(s);

    /// <summary>The extension a store's detail page is about, or null for every other address (look-alike hosts included).</summary>
    public static StoreItem? Parse(string? url)
    {
        if (!Uri.TryCreate(url?.Trim(), UriKind.Absolute, out var u) || u.Scheme != "https" || !u.IsDefaultPort) return null;
        var parts = u.AbsolutePath.Split('/', StringSplitOptions.RemoveEmptyEntries);
        ExtensionStore store;
        int detail;
        switch (u.Host.ToLowerInvariant())
        {
            case "chromewebstore.google.com": store = ExtensionStore.Chrome; detail = 0; break;
            case "chrome.google.com" when parts.Length > 0 && parts[0] == "webstore": store = ExtensionStore.Chrome; detail = 1; break;
            case "microsoftedge.microsoft.com":
                store = ExtensionStore.Edge;
                detail = Array.IndexOf(parts, "addons");     // there may be a language in front: /en-gb/addons/detail/...
                if (detail is < 0 or > 1) return null;
                detail++;
                break;
            default: return null;
        }
        if (parts.Length <= detail + 1 || parts[detail] != "detail") return null;
        // /detail/<id> or /detail/<name>/<id>
        for (int i = Math.Min(parts.Length - 1, detail + 2); i > detail; i--)
            if (IsId(parts[i])) return new StoreItem(store, parts[i]);
        return null;
    }

    /// <summary>The address the store's own browser uses to fetch a package.</summary>
    public static string DownloadUrl(StoreItem item, string chromiumVersion)
    {
        if (!IsId(item.Id)) throw new ArgumentException("Not an extension id.", nameof(item));
        var version = new string(chromiumVersion.TakeWhile(c => char.IsAsciiDigit(c) || c == '.').ToArray());
        return item.Store == ExtensionStore.Chrome
            ? $"https://clients2.google.com/service/update2/crx?response=redirect&prodversion={version}&acceptformat=crx3&x=id%3D{item.Id}%26uc"
            : $"https://edge.microsoft.com/extensionwebstorebase/v1/crx?response=redirect&x=id%3D{item.Id}%26installsource%3Dondemand%26uc";
    }

    /// <summary>Hosts a store download may be redirected to. Plain http is only allowed on Microsoft's package delivery network,
    /// which is how Edge serves add-ons; what arrives is then checked against the developer's signature like any other.</summary>
    public static bool IsAllowedDownload(Uri u)
    {
        var host = u.Host.ToLowerInvariant();
        bool Under(string domain) => host == domain || host.EndsWith("." + domain, StringComparison.Ordinal);
        if (u.Scheme == "https") return Under("google.com") || Under("googleusercontent.com") || Under("microsoft.com") || Under("gvt1.com");
        return u.Scheme == "http" && Under("delivery.mp.microsoft.com");
    }
}

/// <summary>A .crx file whose signature has been checked: the zip inside it and the developer's public key.</summary>
public sealed record CrxContents(byte[] PublicKey, ReadOnlyMemory<byte> Zip);

public static class Crx
{
    private static readonly byte[] SignedContext = Encoding.ASCII.GetBytes("CRX3 SignedData\0");

    /// <summary>An extension's id is the first half of the SHA-256 of its public key, written with the letters a to p.</summary>
    public static string IdFromKey(ReadOnlySpan<byte> publicKey)
    {
        var hash = SHA256.HashData(publicKey);
        var id = new char[32];
        for (int i = 0; i < 16; i++) { id[i * 2] = (char)('a' + (hash[i] >> 4)); id[i * 2 + 1] = (char)('a' + (hash[i] & 15)); }
        return new string(id);
    }

    /// <summary>
    /// Opens a CRX3 package. It is accepted only if it is signed with the key that <paramref name="expectedId"/> is made from,
    /// so what gets installed is what that extension's developer published, whatever server it came from.
    /// </summary>
    public static CrxContents Open(byte[] file, string expectedId)
    {
        if (file.Length < 12 || file[0] != 'C' || file[1] != 'r' || file[2] != '2' || file[3] != '4') throw Bad("That isn't an extension package.");
        if (BinaryPrimitives.ReadUInt32LittleEndian(file.AsSpan(4)) != 3) throw Bad("That extension package uses an old format that isn't supported.");
        long headerLength = BinaryPrimitives.ReadUInt32LittleEndian(file.AsSpan(8));
        if (headerLength is <= 0 or > 1 << 20 || 12 + headerLength >= file.Length) throw Bad();
        var header = file.AsMemory(12, (int)headerLength);
        var zip = file.AsMemory(12 + (int)headerLength);

        var rsa = new List<ReadOnlyMemory<byte>>();
        var ecdsa = new List<ReadOnlyMemory<byte>>();
        ReadOnlyMemory<byte> signed = default;
        foreach (var (field, value) in Fields(header))
        {
            if (field == 2) rsa.Add(value);
            else if (field == 3) ecdsa.Add(value);
            else if (field == 10000) signed = value;
        }
        var signedId = Fields(signed).FirstOrDefault(f => f.Field == 1).Value;
        if (signedId.Length != 16) throw Bad();

        var prefix = new byte[SignedContext.Length + 4];
        SignedContext.CopyTo(prefix, 0);
        BinaryPrimitives.WriteInt32LittleEndian(prefix.AsSpan(SignedContext.Length), signed.Length);
        byte[] digest;
        using (var sha = IncrementalHash.CreateHash(HashAlgorithmName.SHA256))
        {
            sha.AppendData(prefix);
            sha.AppendData(signed.Span);
            sha.AppendData(zip.Span);
            digest = sha.GetHashAndReset();
        }

        foreach (var (proofs, isRsa) in new[] { (rsa, true), (ecdsa, false) })
            foreach (var proof in proofs)
            {
                byte[] key = Array.Empty<byte>(), signature = Array.Empty<byte>();
                foreach (var (field, value) in Fields(proof))
                    if (field == 1) key = value.ToArray();
                    else if (field == 2) signature = value.ToArray();
                if (key.Length == 0 || IdFromKey(key) != expectedId || !SHA256.HashData(key).AsSpan(0, 16).SequenceEqual(signedId.Span)) continue;
                if (!Verify(isRsa, key, digest, signature)) throw Bad("The extension's signature is wrong, so it was not installed.");
                return new CrxContents(key, zip);
            }
        throw Bad("The package isn't signed by that extension's developer, so it was not installed.");
    }

    private static bool Verify(bool isRsa, byte[] key, byte[] digest, byte[] signature)
    {
        try
        {
            if (isRsa)
            {
                using var r = RSA.Create();
                r.ImportSubjectPublicKeyInfo(key, out _);
                return r.VerifyHash(digest, signature, HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1);
            }
            using var e = ECDsa.Create();
            e.ImportSubjectPublicKeyInfo(key, out _);
            return e.VerifyHash(digest, signature, DSASignatureFormat.Rfc3279DerSequence);
        }
        catch (CryptographicException) { return false; }
    }

    private static InvalidDataException Bad(string message = "That extension package is damaged.") => new(message);

    /// <summary>The length-delimited fields of a protobuf message; other wire types are skipped.</summary>
    private static List<(int Field, ReadOnlyMemory<byte> Value)> Fields(ReadOnlyMemory<byte> data)
    {
        var list = new List<(int, ReadOnlyMemory<byte>)>();
        int at = 0;
        ulong Varint()
        {
            ulong v = 0;
            for (int shift = 0; shift < 64; shift += 7)
            {
                if (at >= data.Length) throw Bad();
                byte b = data.Span[at++];
                v |= (ulong)(b & 0x7F) << shift;
                if (b < 0x80) return v;
            }
            throw Bad();
        }
        void Skip(ulong n) { if (n > (ulong)(data.Length - at)) throw Bad(); at += (int)n; }
        while (at < data.Length)
        {
            var tag = Varint();
            switch ((int)(tag & 7))
            {
                case 0: Varint(); break;
                case 1: Skip(8); break;
                case 5: Skip(4); break;
                case 2:
                    var n = Varint();
                    int start = at;
                    Skip(n);
                    list.Add(((int)(tag >> 3), data.Slice(start, (int)n)));
                    break;
                default: throw Bad();
            }
        }
        return list;
    }
}

public sealed record ExtensionManifest(string Name, string Version, string Description, int ManifestVersion,
    IReadOnlyList<string> Warnings, string? PopupPage, string? OptionsPage);

public static class ExtensionPackage
{
    private const int MaxFiles = 20_000;
    private const long MaxBytes = 600L * 1024 * 1024;
    private static readonly JsonDocumentOptions Lenient = new() { CommentHandling = JsonCommentHandling.Skip, AllowTrailingCommas = true };

    /// <summary>Unzips into <paramref name="folder"/>. Nothing can be written outside it, whatever the names in the zip say.</summary>
    public static void Unpack(ReadOnlyMemory<byte> zip, string folder)
    {
        var root = Path.GetFullPath(folder) + Path.DirectorySeparatorChar;
        Directory.CreateDirectory(root);
        using var archive = new ZipArchive(new MemoryStream(zip.ToArray(), false), ZipArchiveMode.Read);
        if (archive.Entries.Count > MaxFiles) throw new InvalidDataException("That extension has too many files.");
        long total = 0;
        var buffer = new byte[81920];
        foreach (var entry in archive.Entries)
        {
            var name = entry.FullName.Replace('\\', '/');
            // _metadata is the store's own bookkeeping; Chromium refuses to load an unpacked folder that has it.
            if (name.EndsWith('/') || name.StartsWith("_metadata/", StringComparison.OrdinalIgnoreCase)) continue;
            var target = Path.GetFullPath(Path.Combine(root, name));
            if (name.Contains(':') || !target.StartsWith(root, StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("That extension tries to write outside its own folder, so it was not installed.");
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            using var source = entry.Open();
            using var output = File.Create(target);
            int n;
            while ((n = source.Read(buffer)) > 0)
            {
                if ((total += n) > MaxBytes) throw new InvalidDataException("That extension is too large.");
                output.Write(buffer, 0, n);
            }
        }
    }

    /// <summary>Puts the developer's public key into the manifest, so the engine gives the extension the same id as in the store.</summary>
    public static void SetKey(string folder, byte[] publicKey)
    {
        var path = Path.Combine(folder, "manifest.json");
        var node = JsonNode.Parse(File.ReadAllText(path), null, Lenient) as JsonObject ?? throw new InvalidDataException("The extension's manifest is damaged.");
        node["key"] = Convert.ToBase64String(publicKey);
        File.WriteAllText(path, node.ToJsonString(new JsonSerializerOptions { WriteIndented = true }));
    }

    public static ExtensionManifest ReadManifest(string folder)
    {
        var path = Path.Combine(folder, "manifest.json");
        if (!File.Exists(path)) throw new InvalidDataException("That folder has no manifest.json.");
        if (new FileInfo(path).Length > 2_000_000) throw new InvalidDataException("That manifest is too large.");
        JsonDocument doc;
        try { doc = JsonDocument.Parse(File.ReadAllText(path), Lenient); }
        catch (JsonException) { throw new InvalidDataException("The extension's manifest is damaged."); }
        using (doc)
        {
            var root = doc.RootElement;
            if (root.ValueKind != JsonValueKind.Object || !root.TryGetProperty("manifest_version", out var mv) || mv.ValueKind != JsonValueKind.Number
                || !mv.TryGetInt32(out var version) || version is not (2 or 3))
                throw new InvalidDataException("Only extensions with manifest version 2 or 3 can be added.");
            var messages = Messages(folder, Text(root, "default_locale"));
            string Localised(string s) => s.StartsWith("__MSG_", StringComparison.Ordinal) && s.EndsWith("__", StringComparison.Ordinal) && s.Length > 8
                && messages.TryGetValue(s[6..^2], out var m) ? m : s;

            string? popup = null;
            foreach (var action in new[] { "action", "browser_action", "page_action" })
                if (popup is null && root.TryGetProperty(action, out var a) && a.ValueKind == JsonValueKind.Object) popup = Page(Text(a, "default_popup"));
            var options = Page(Text(root, "options_page"));
            if (options is null && root.TryGetProperty("options_ui", out var ui) && ui.ValueKind == JsonValueKind.Object) options = Page(Text(ui, "page"));

            var name = Localised(Text(root, "name"));
            return new ExtensionManifest(string.IsNullOrWhiteSpace(name) ? "Unnamed extension" : Clip(name, 120), Clip(Text(root, "version"), 40),
                Clip(Localised(Text(root, "description")), 300), version, Warnings(root), popup, options);
        }
    }

    private static string Clip(string s, int max) => new string(s.Where(c => !char.IsControl(c)).Take(max).ToArray()).Trim();
    private static string Text(JsonElement e, string name) => e.TryGetProperty(name, out var v) && v.ValueKind == JsonValueKind.String ? v.GetString()! : "";
    /// <summary>A page inside the extension, as a relative path. Anything that looks like another address is ignored.</summary>
    private static string? Page(string s)
    {
        s = s.TrimStart('/');
        return s.Length == 0 || s.Contains(':') || s.Contains('\\') || s.Split('/').Contains("..") ? null : s;
    }

    private static Dictionary<string, string> Messages(string folder, string locale)
    {
        var found = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        if (locale.Length is 0 or > 16 || !locale.All(c => char.IsAsciiLetterOrDigit(c) || c is '_' or '-')) return found;
        var path = Path.Combine(folder, "_locales", locale, "messages.json");
        try
        {
            if (!File.Exists(path) || new FileInfo(path).Length > 4_000_000) return found;
            using var doc = JsonDocument.Parse(File.ReadAllText(path), Lenient);
            foreach (var p in doc.RootElement.EnumerateObject())
                if (p.Value.ValueKind == JsonValueKind.Object) found[p.Name] = Text(p.Value, "message");
        }
        catch (Exception e) when (e is JsonException or IOException or InvalidOperationException) { }
        return found;
    }

    /// <summary>What the extension will be able to do, in plain words, for the question asked before installing.</summary>
    private static List<string> Warnings(JsonElement root)
    {
        var permissions = new List<string>();
        void Collect(JsonElement from, string name)
        {
            if (from.TryGetProperty(name, out var list) && list.ValueKind == JsonValueKind.Array)
                permissions.AddRange(list.EnumerateArray().Where(x => x.ValueKind == JsonValueKind.String).Select(x => x.GetString()!));
        }
        Collect(root, "permissions");
        Collect(root, "host_permissions");
        if (root.TryGetProperty("content_scripts", out var scripts) && scripts.ValueKind == JsonValueKind.Array)
            foreach (var s in scripts.EnumerateArray().Where(s => s.ValueKind == JsonValueKind.Object)) Collect(s, "matches");

        var sites = permissions.Where(p => p.Contains("://") || p == "<all_urls>").ToList();
        var warnings = new List<string>();
        if (sites.Any(p => p == "<all_urls>" || p.Split("://")[1].StartsWith("*/", StringComparison.Ordinal)))
            warnings.Add("Read and change everything on every website you visit");
        else if (sites.Count > 0)
        {
            var hosts = sites.Select(p => p.Split("://")[1].Split('/')[0].Replace("*.", "")).Where(h => h.Length > 0).Distinct().ToList();
            warnings.Add("Read and change what's on " + Clip(string.Join(", ", hosts.Take(4)), 200) + (hosts.Count > 4 ? $" and {hosts.Count - 4} more sites" : ""));
        }
        void Say(string text, params string[] names) { if (permissions.Any(names.Contains) && !warnings.Contains(text)) warnings.Add(text); }
        Say("Change or block what your browser loads", "declarativeNetRequest", "declarativeNetRequestWithHostAccess", "webRequestBlocking", "proxy");
        Say("See which pages you visit", "tabs", "webNavigation", "webRequest", "history", "topSites");
        Say("Read and change your history", "history");
        Say("Read and change your bookmarks", "bookmarks");
        Say("Read and change cookies, which keep you signed in", "cookies");
        Say("Read what you copy", "clipboardRead");
        Say("Manage your downloads", "downloads");
        Say("Manage your other extensions", "management");
        Say("Talk to other programs on your PC", "nativeMessaging");
        Say("Take full control of pages, as developer tools can", "debugger");
        return warnings;
    }
}
