# WIISB Search's own web index (the crawler)

WIISB Search used to depend on Bing for web results. It can now build and search an index of its own: a small, polite crawler runs
inside the browser, reads public pages, and stores their text in a database on this PC. Results from that index appear on the
search page next to your history, bookmarks and indexed pages, badged **◎ WIISB index**. Bing and Wikipedia stay available as
optional extra sources (*Settings → Search*).

**Status:** written and unit-tested against a pretend web, but **never compiled or run against the real internet**. See
[Status](#status) below.

## It is off until you turn it on

*Settings → Search → "Build WIISB Search's own web index"*, or the **Turn on…** button in the footer of the search page (which
explains what it does first). Turning it on starts a background crawler for that profile; turning it off stops it within a second.
The index stays on disk until you clear it (*Settings → Search → Clear web index…*).

What it costs you: network traffic (one request a second at most, across all sites), a little CPU while it reads pages, and disk
space — very roughly 10–30 KB per page (an estimate, not a measurement), so 10,000 pages is around 100–300 MB. The page limit
(default 10,000, from 1,000 up to 100,000) is a setting.

## What it reads, and where it starts

It only ever starts from addresses you gave it, directly or by browsing:

| Source | What is queued |
|---|---|
| Sites you add in the footer box of the search page | that site's front page, highest priority |
| Your bookmarks (at most 500) | each site's **front page** only |
| Sites you visited at least three times (at most 300) | each site's **front page** only |
| Pages you open while crawling is on | the public links on that page (at most 60 per visit), lowest priority |

Pages you visited are never queued themselves — only the *front page of the site* is — because a page you were sent (a shared
document, a receipt) could be private. From each page it reads, the crawler follows links up to **three hops** away, at most
**150 pages per site**.

Nothing is read or queued from private windows, from the browser's own `wiisb://` pages, from side panels, or from pages with a
password box, a `noindex` robots tag, or an address that looks like webmail, sign-in, payment or banking
(the same rules as the existing page index: `PageIndex.IsIndexable`).

## How polite it is

* It identifies itself: `WIISBROWSINGBot/<version> (+https://github.com/Mini-Electro/WIISB)`. Websites can block it by name in
  robots.txt (`User-agent: WIISBROWSINGBot`).
* **robots.txt first**, always, per RFC 9309: `Allow`/`Disallow` with `*` and `$`, longest match wins, `Crawl-delay` honoured
  (up to 30 s). If robots.txt can't be read because the site is unreachable, answers 429 or fails with a 5xx error, the site is
  left alone for an hour (or as long as `Retry-After` says); a missing one (404 and other answers) means "no rules". Cached for 24 hours.
* **One request at a time to a site, and at least 4 seconds between requests to the same site.** One request a second at most
  overall.
* `429` and `503` back the site off (honouring `Retry-After`); a page that fails three times is dropped.
* `noindex` and `nofollow`, as `<meta name="robots">` or `X-Robots-Tag`, are honoured. A page with a `rel=canonical` pointing
  elsewhere is stored under the canonical address.
* Conditional requests (`ETag`, `Last-Modified`): an unchanged page costs a `304`. Pages are re-read after 21 days.
* No cookies, no sign-in, no referrer, `DNT: 1`; HTML only (a PDF, image or video is never downloaded); at most 1 MB per page.

## What it refuses to fetch

`CrawlUrl.TryPrepare` is the single gate every address passes through (links on pages, bookmarks, the add-a-site box):

* anything that isn't a public website — localhost, `.local`/`.lan`/`.internal`/`.corp`… names, IP addresses of any kind, port
  numbers other than 80/443, addresses with a user name in them;
* addresses that look like capability links — a long random-looking path piece (a share id, a UUID, an access token), or a query
  parameter such as `token`, `session`, `key`, `email`, `redirect`, `unsubscribe`;
* anything with more than three query parameters, more than eight path segments, or a repeating path (a link loop);
* files that aren't pages: images, video, audio, archives, installers, office documents, scripts and styles.

Tracking parameters (`fbclid`, `gclid`, …) and fragments are removed, so the same page isn't stored twice.

**Network safety.** The browser connects through its own code (`HttpPageFetcher`), not through the page engine. Every connection
step looks the name up, throws away every address that isn't on the public internet (private ranges, loopback, link-local,
carrier-grade NAT, multicast, IPv6 equivalents, IPv4-mapped IPv6), and connects to an address that passed. A website therefore
can't use the crawler to reach your router, a device on your network or a local server — even by changing its DNS record between
the check and the connection. Redirects are followed by hand, at most five hops, each hop checked again.

**Proxies.** The crawler never goes around a proxy you set: it pauses itself when *Settings → Advanced → Proxy* is "custom" or
when Windows is configured to use a proxy, and says so on the search page. It also pauses in **Gaming mode** and while
the PC is offline.

## What is stored

In `%LOCALAPPDATA%\WIISBROWSING\profiles\p-<id>\webindex.db` (next to `browser.db`, same profile, same lifetime):

* for each page: address, title, up to 12,000 characters of its text, host, word count and time read;
* the to-do list (addresses waiting, with how far from a seed and how many times they failed) and a small per-site table
  (robots.txt, when it may next be asked);
* a full-text index (SQLite FTS5, Porter stemming; title weighs 10×, host 4×, body 1×) and how many *other sites* link to each
  page, which raises its rank a little.

The text of a page is stored, not the page. Nothing in the index is sent anywhere. The log records only the *kind* of any error
(for example `HttpRequestException`), never an address or text.

**Deleting.** *Forget* on a result removes that page from both indexes and keeps it from being read again. *Clear history*
(and *Clear all*) also empties the part of the crawler's to-do list that came from your browsing (links on pages you opened,
sites you visit often); sites you typed in or bookmarked stay queued. Pages the crawler has **already read** stay in the web index
until you forget them or use *Clear web index…*, which removes every page and the whole to-do list. Private windows can't add
sites or clear the index.

## How results are ranked

Local results (history, bookmarks, open tabs, indexed pages, web-index pages) and the optional Bing/Wikipedia results are merged
with reciprocal-rank fusion (`ResultRanker`): each source contributes by *rank*, not by its own score, so no source's
scoring scale can drown out the others. The web index has the same weight as the other sources. Within the web index, BM25 is
multiplied by `1 + 0.2·ln(1 + sites that link to it)`.

## Status

| What | Status |
|---|---|
| robots.txt parsing, address rules, HTML text extraction, IP rules, seeding rules, the index and ranking | Unit-tested (`CrawlTests.cs`), not yet run |
| The whole crawl against a pretend web: link following, politeness gaps, robots, redirects, `304`, back-off, retries, limits, depth, `noindex`/`nofollow`, canonical, duplicates, forgotten pages | Unit-tested (about 20 end-to-end tests with a fake fetcher and a hand-moved clock), not yet run |
| `HttpPageFetcher` (real network, encodings, the connect-time address check), `CrawlService` (background loop, pauses, seeding) | **Built only** — no test touches them |
| The search page footer, settings rows | **Built only**; `pages-b.js` passes `node --check` but nothing has rendered it (see the note below) |
| Quality of results from a 10,000-page index | **Unknown**. A small index of sites you chose will answer questions about those sites well and everything else badly. It does not replace Bing for general web search; it is the foundation for not needing it. |

Not done, deliberately: a bundled starting index (so it starts empty), sitemaps (parsed, not yet used for discovery), a shared
index between profiles, query-time spelling help, non-English stemming, JavaScript-rendered pages (the crawler sees what the
server sends, not what scripts draw).

## Where the code is

| | |
|---|---|
| `src/WIISBROWSING.Core/Crawl/` | `CrawlUrl` (address rules), `RobotsTxt`, `HtmlExtractor`, `IpGuard`, `WebIndex` (SQLite + FTS5), `Crawler` (one polite step), `CrawlSeeds` |
| `src/WIISBROWSING.App/Services/HttpPageFetcher.cs` | the real network, with the connect-time address check |
| `src/WIISBROWSING.App/Services/CrawlService.cs` | the background loop, one per open profile |
| `src/WIISBROWSING.App/Assets/internal/pages-b.js`, `pages-c.js` | Settings rows; the search page's badge, filter tab and footer |
| `tests/WIISBROWSING.UnitTests/CrawlTests.cs` | the tests |

## Notes for whoever builds this next

* A first run: turn the setting on, add two or three sites you like in the search-page footer, wait a few minutes, search for
  words from those sites. `%LOCALAPPDATA%\WIISBROWSING\logs\wiisbrowsing.log` shows any step that failed.
* A bug fixed on the way: `pages-b.js` had an unescaped apostrophe on one line (`browser's` inside a single-quoted string),
  which is a syntax error that stops the whole file from loading. It is fixed (`browser\'s`). Beyond that, the JavaScript changes
  are only for this feature.
