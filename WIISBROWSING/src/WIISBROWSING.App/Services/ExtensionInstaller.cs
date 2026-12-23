using System.IO;
using System.Net;
using System.Net.Http;
using Microsoft.Web.WebView2.Core;
using WIISBROWSING.Core.Addons;
using WIISBROWSING.Core.Data;
using WIISBROWSING.Core.Util;

namespace WIISBROWSING.App.Services;

/// <summary>A downloaded, signature-checked extension waiting for the user to say yes.</summary>
public sealed record PreparedExtension(string Id, ExtensionManifest Manifest, string Folder);

/// <summary>
/// Gets extensions from the Chrome Web Store and Microsoft Edge Add-ons. The engine can only load extensions from a folder,
/// so the package is downloaded, its developer signature checked, unpacked into the profile and loaded from there.
/// </summary>
public static class ExtensionInstaller
{
    public const string PathsKey = "ext.paths";          // id -> folder the extension is loaded from
    private const long MaxDownload = 250L * 1024 * 1024;
    private static readonly HttpClient Http = new(new HttpClientHandler { AllowAutoRedirect = false }) { Timeout = TimeSpan.FromMinutes(5) };

    public static string Root(string profileFolder) => Path.Combine(profileFolder, "extensions");

    public static Dictionary<string, string> Paths(SettingsStore settings) => settings.GetJson<Dictionary<string, string>>(PathsKey) ?? new();

    public static async Task<PreparedExtension> FetchAsync(StoreItem item, string chromiumVersion, string profileFolder)
    {
        var bytes = await DownloadAsync(new Uri(StoreLinks.DownloadUrl(item, chromiumVersion)));
        return await Task.Run(() => Prepare(bytes, item.Id, profileFolder));
    }

    /// <summary>Checks and unpacks a package into a staging folder.</summary>
    public static PreparedExtension Prepare(byte[] package, string id, string profileFolder)
    {
        var crx = Crx.Open(package, id);
        var staging = Path.Combine(Root(profileFolder), ".new-" + id);
        Delete(staging);
        try
        {
            ExtensionPackage.Unpack(crx.Zip, staging);
            ExtensionPackage.SetKey(staging, crx.PublicKey);
            return new PreparedExtension(id, ExtensionPackage.ReadManifest(staging), staging);
        }
        catch { Delete(staging); throw; }
    }

    public static async Task<CoreWebView2BrowserExtension> InstallAsync(CoreWebView2Profile profile, PreparedExtension prepared, string profileFolder, SettingsStore settings)
    {
        var folder = Path.Combine(Root(profileFolder), prepared.Id);
        Delete(folder);
        Directory.Move(prepared.Folder, folder);
        try
        {
            var extension = await profile.AddBrowserExtensionAsync(folder);
            var paths = Paths(settings);
            paths[extension.Id] = folder;
            settings.SetJson(PathsKey, paths);
            AppLog.Info($"extension added: {extension.Id} {prepared.Manifest.Version}");
            return extension;
        }
        catch { Delete(folder); throw; }
    }

    public static void Discard(PreparedExtension prepared) => Delete(prepared.Folder);

    /// <summary>Forgets a removed extension and deletes the copy this browser made. A folder the user picked is never touched.</summary>
    public static void Forget(string id, string profileFolder, SettingsStore settings)
    {
        var paths = Paths(settings);
        if (!paths.Remove(id, out var folder)) return;
        settings.SetJson(PathsKey, paths);
        if (Path.GetFullPath(folder).StartsWith(Path.GetFullPath(Root(profileFolder)) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)) Delete(folder);
    }

    private static void Delete(string folder)
    {
        try { if (Directory.Exists(folder)) Directory.Delete(folder, true); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { AppLog.Warn("could not delete an extension folder: " + e.Message); }
    }

    private static async Task<byte[]> DownloadAsync(Uri url)
    {
        for (int hop = 0; hop < 6; hop++)
        {
            if (!StoreLinks.IsAllowedDownload(url)) throw new InvalidDataException("The store sent the download somewhere unexpected.");
            using var response = await Http.GetAsync(url, HttpCompletionOption.ResponseHeadersRead);
            if ((int)response.StatusCode is >= 300 and < 400 && response.Headers.Location is { } next) { url = new Uri(url, next); continue; }
            if (response.StatusCode is HttpStatusCode.NoContent or HttpStatusCode.NotFound)
                throw new InvalidDataException("The store has no download for that extension. It may have been removed, or not work with this engine.");
            response.EnsureSuccessStatusCode();
            using var source = await response.Content.ReadAsStreamAsync();
            using var memory = new MemoryStream();
            var buffer = new byte[81920];
            int n;
            while ((n = await source.ReadAsync(buffer)) > 0)
            {
                if (memory.Length + n > MaxDownload) throw new InvalidDataException("That extension is too large.");
                memory.Write(buffer, 0, n);
            }
            if (memory.Length == 0) throw new InvalidDataException("The store sent nothing for that extension.");
            return memory.ToArray();
        }
        throw new InvalidDataException("The store redirected too many times.");
    }
}
