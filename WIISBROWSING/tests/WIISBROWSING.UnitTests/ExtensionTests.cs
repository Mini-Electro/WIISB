using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using WIISBROWSING.Core.Addons;

namespace WIISBROWSING.UnitTests;

public class StoreLinkTests
{
    private const string Id = "ddkjiahejlhfcafbddmgiahcphecmpfh";

    [Theory]
    [InlineData("https://chromewebstore.google.com/detail/ublock-origin-lite/" + Id, ExtensionStore.Chrome)]
    [InlineData("https://chromewebstore.google.com/detail/" + Id + "?hl=en", ExtensionStore.Chrome)]
    [InlineData("https://chromewebstore.google.com/detail/name/" + Id + "/reviews", ExtensionStore.Chrome)]
    [InlineData("https://chrome.google.com/webstore/detail/name/" + Id, ExtensionStore.Chrome)]
    [InlineData("https://microsoftedge.microsoft.com/addons/detail/name/" + Id, ExtensionStore.Edge)]
    [InlineData("https://microsoftedge.microsoft.com/en-gb/addons/detail/" + Id, ExtensionStore.Edge)]
    public void Store_pages_are_recognised(string url, ExtensionStore store) =>
        Assert.Equal(new StoreItem(store, Id), StoreLinks.Parse(url));

    [Theory]
    [InlineData("http://chromewebstore.google.com/detail/name/" + Id)]
    [InlineData("https://chromewebstore.google.com.evil.example/detail/name/" + Id)]
    [InlineData("https://evil.example/chromewebstore.google.com/detail/" + Id)]
    [InlineData("https://chromewebstore.google.com/category/extensions")]
    [InlineData("https://chromewebstore.google.com/detail/name/not-an-id")]
    [InlineData("https://microsoftedge.microsoft.com/addons/search/" + Id)]
    [InlineData("wiisb://newtab")]
    [InlineData("")]
    public void Other_addresses_are_not(string url) => Assert.Null(StoreLinks.Parse(url));

    [Fact]
    public void Download_addresses_and_redirects()
    {
        var chrome = StoreLinks.DownloadUrl(new(ExtensionStore.Chrome, Id), "141.0.1.2 beta");
        Assert.Contains("prodversion=141.0.1.2&", chrome);
        Assert.Contains(Id, chrome);
        Assert.StartsWith("https://edge.microsoft.com/", StoreLinks.DownloadUrl(new(ExtensionStore.Edge, Id), "141"));
        Assert.True(StoreLinks.IsAllowedDownload(new Uri("https://clients2.googleusercontent.com/crx/blobs/x")));
        Assert.True(StoreLinks.IsAllowedDownload(new Uri("http://msedgeextensions.f.tlu.dl.delivery.mp.microsoft.com/files/x")));
        Assert.False(StoreLinks.IsAllowedDownload(new Uri("http://clients2.google.com/x")));
        Assert.False(StoreLinks.IsAllowedDownload(new Uri("https://google.com.evil.example/x")));
        Assert.False(StoreLinks.IsAllowedDownload(new Uri("https://evilmicrosoft.com/x")));
    }
}

public sealed class CrxTests : IDisposable
{
    private readonly string _dir = Path.Combine(Path.GetTempPath(), "wiisb-crx-" + Guid.NewGuid().ToString("N"));
    public void Dispose() { try { Directory.Delete(_dir, true); } catch (IOException) { } }

    private static byte[] Zip(params (string Name, string Text)[] files)
    {
        var ms = new MemoryStream();
        using (var z = new ZipArchive(ms, ZipArchiveMode.Create, true))
            foreach (var (name, text) in files)
                using (var w = new StreamWriter(z.CreateEntry(name).Open())) w.Write(text);
        return ms.ToArray();
    }

    private static byte[] Field(int number, byte[] value)
    {
        var o = new List<byte>();
        void Varint(ulong v) { while (v >= 0x80) { o.Add((byte)(v | 0x80)); v >>= 7; } o.Add((byte)v); }
        Varint((ulong)number << 3 | 2);
        Varint((ulong)value.Length);
        o.AddRange(value);
        return o.ToArray();
    }

    /// <summary>A real CRX3 package, built the way the stores build them.</summary>
    private static byte[] Package(RSA key, byte[] zip, out string id)
    {
        var spki = key.ExportSubjectPublicKeyInfo();
        id = Crx.IdFromKey(spki);
        var signed = Field(1, SHA256.HashData(spki)[..16]);
        var message = Encoding.ASCII.GetBytes("CRX3 SignedData\0").Concat(BitConverter.GetBytes(signed.Length)).Concat(signed).Concat(zip).ToArray();
        var proof = Field(1, spki).Concat(Field(2, key.SignData(message, HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1))).ToArray();
        var header = Field(2, proof).Concat(Field(10000, signed)).ToArray();
        return Encoding.ASCII.GetBytes("Cr24").Concat(BitConverter.GetBytes(3)).Concat(BitConverter.GetBytes(header.Length)).Concat(header).Concat(zip).ToArray();
    }

    [Fact]
    public void A_properly_signed_package_opens()
    {
        using var key = RSA.Create(2048);
        var zip = Zip(("manifest.json", "{}"));
        var crx = Crx.Open(Package(key, zip, out var id), id);
        Assert.Equal(zip, crx.Zip.ToArray());
        Assert.Equal(id, Crx.IdFromKey(crx.PublicKey));
        Assert.True(StoreLinks.IsId(id));
    }

    [Fact]
    public void Tampered_wrong_developer_and_junk_packages_are_refused()
    {
        using var key = RSA.Create(2048);
        using var other = RSA.Create(2048);
        var good = Package(key, Zip(("manifest.json", "{}")), out var id);
        var changed = (byte[])good.Clone();
        changed[^30] ^= 1;
        Assert.Throws<InvalidDataException>(() => Crx.Open(changed, id));
        Assert.Throws<InvalidDataException>(() => Crx.Open(Package(other, Zip(("manifest.json", "{}")), out _), id));   // someone else's key
        Assert.Throws<InvalidDataException>(() => Crx.Open(Zip(("manifest.json", "{}")), id));                          // unsigned zip
        Assert.Throws<InvalidDataException>(() => Crx.Open(good[..40], id));
        Assert.Throws<InvalidDataException>(() => Crx.Open(Array.Empty<byte>(), id));
    }

    [Theory]
    [InlineData("../evil.txt")]
    [InlineData("a/../../evil.txt")]
    [InlineData("..\\evil.txt")]
    [InlineData("C:\\evil.txt")]
    [InlineData("page.html:stream")]
    public void Files_cannot_be_written_outside_the_folder(string name)
    {
        var target = Path.Combine(_dir, "ext");
        Assert.Throws<InvalidDataException>(() => ExtensionPackage.Unpack(Zip((name, "x")), target));
        Assert.False(File.Exists(Path.Combine(_dir, "evil.txt")));
    }

    [Fact]
    public void Manifest_names_permissions_and_pages_are_read_and_the_key_is_added()
    {
        ExtensionPackage.Unpack(Zip(
            ("manifest.json", """
                { // comments are allowed in a manifest
                  "manifest_version": 3, "name": "__MSG_appName__", "version": "1.2", "default_locale": "en",
                  "permissions": ["tabs", "storage", "declarativeNetRequest"], "host_permissions": ["<all_urls>"],
                  "action": { "default_popup": "/ui/popup.html" }, "options_ui": { "page": "https://elsewhere.example/x" }, }
                """),
            ("_locales/en/messages.json", """{ "appname": { "message": "Night Mode" } }"""),
            ("_metadata/verified_contents.json", "[]")), _dir);
        ExtensionPackage.SetKey(_dir, new byte[] { 1, 2, 3 });
        var m = ExtensionPackage.ReadManifest(_dir);
        Assert.Equal("Night Mode", m.Name);
        Assert.Equal("ui/popup.html", m.PopupPage);
        Assert.Null(m.OptionsPage);
        Assert.Contains("Read and change everything on every website you visit", m.Warnings);
        Assert.Contains("See which pages you visit", m.Warnings);
        Assert.False(Directory.Exists(Path.Combine(_dir, "_metadata")));
        Assert.Contains("\"key\": \"AQID\"", File.ReadAllText(Path.Combine(_dir, "manifest.json")));
    }

    [Fact]
    public void A_few_sites_are_listed_by_name()
    {
        ExtensionPackage.Unpack(Zip(("manifest.json", """{"manifest_version":2,"name":"n","version":"1","permissions":["cookies","https://*.example.com/*"],"content_scripts":[{"matches":["https://two.example/*"]}]}""")), _dir);
        var m = ExtensionPackage.ReadManifest(_dir);
        Assert.Equal("Read and change what's on example.com, two.example", m.Warnings[0]);
        Assert.Contains("Read and change cookies, which keep you signed in", m.Warnings);
    }
}
