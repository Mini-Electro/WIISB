namespace WIISBROWSING.Core.Crawl;

public sealed record FetchOptions
{
    /// <summary>Follow redirects inside the fetcher. Pages are fetched with this off (the crawler queues the target as its own address); robots.txt with it on.</summary>
    public bool FollowRedirects { get; init; }
    /// <summary>Stop reading the body after this many bytes.</summary>
    public int MaxBytes { get; init; } = 1_000_000;
    /// <summary>Don't read the body of anything that isn't HTML.</summary>
    public bool HtmlOnly { get; init; } = true;
    public string? IfNoneMatch { get; init; }
    public string? IfModifiedSince { get; init; }
}

public sealed record FetchResult
{
    /// <summary>The HTTP status, or 0 when there was no response at all (offline, refused, time-out, blocked address).</summary>
    public int Status { get; init; }
    public string? Error { get; init; }
    public string? ContentType { get; init; }
    public string? Body { get; init; }
    public string? Location { get; init; }
    public string? ETag { get; init; }
    public string? LastModified { get; init; }
    public string? XRobotsTag { get; init; }
    public long? RetryAfterMs { get; init; }

    public static FetchResult Failure(string error) => new() { Status = 0, Error = error };
}

/// <summary>
/// How the crawler reaches the web. The real implementation (in the app) refuses non-public addresses and sends no cookies; tests use
/// an in-memory web, so the whole crawl can be tested without a network.
/// </summary>
public interface IPageFetcher
{
    Task<FetchResult> FetchAsync(Uri url, FetchOptions options, CancellationToken ct);
}
