namespace WIISBROWSING.Core.Data;

/// <summary>Versioned migrations. Append new scripts to the end; never edit an old one.</summary>
public static class Schema
{
    /// <summary>Global data (one file for the whole app): profiles and app-wide settings.</summary>
    public static readonly IReadOnlyList<string> App = new[]
    {
        """
        CREATE TABLE profiles (
            id          TEXT PRIMARY KEY,
            name        TEXT NOT NULL,
            color       TEXT NOT NULL DEFAULT '#8B5CF6',
            folder      TEXT NOT NULL UNIQUE,
            created_at  INTEGER NOT NULL
        );
        CREATE TABLE app_settings (
            key   TEXT PRIMARY KEY,
            value TEXT NOT NULL
        );
        """,
    };

    /// <summary>Per-profile data: everything that must not leak between profiles.</summary>
    public static readonly IReadOnlyList<string> Profile = new[]
    {
        """
        CREATE TABLE settings (
            key   TEXT PRIMARY KEY,
            value TEXT NOT NULL
        );

        CREATE TABLE history (
            id          INTEGER PRIMARY KEY,
            url         TEXT NOT NULL UNIQUE,
            title       TEXT NOT NULL DEFAULT '',
            visit_count INTEGER NOT NULL DEFAULT 0,
            first_visit INTEGER NOT NULL,
            last_visit  INTEGER NOT NULL
        );
        CREATE INDEX idx_history_last ON history(last_visit DESC);
        CREATE INDEX idx_history_count ON history(visit_count DESC);
        CREATE TABLE history_visits (
            id         INTEGER PRIMARY KEY,
            history_id INTEGER NOT NULL REFERENCES history(id) ON DELETE CASCADE,
            visited_at INTEGER NOT NULL,
            transition TEXT NOT NULL DEFAULT 'link'
        );
        CREATE INDEX idx_visits_time ON history_visits(visited_at);
        CREATE INDEX idx_visits_hist ON history_visits(history_id);

        CREATE TABLE bookmark_folders (
            id        INTEGER PRIMARY KEY,
            parent_id INTEGER REFERENCES bookmark_folders(id) ON DELETE CASCADE,
            name      TEXT NOT NULL,
            position  INTEGER NOT NULL DEFAULT 0
        );
        CREATE TABLE bookmarks (
            id         INTEGER PRIMARY KEY,
            folder_id  INTEGER REFERENCES bookmark_folders(id) ON DELETE CASCADE,
            url        TEXT NOT NULL,
            title      TEXT NOT NULL,
            position   INTEGER NOT NULL DEFAULT 0,
            created_at INTEGER NOT NULL
        );
        CREATE INDEX idx_bookmarks_url ON bookmarks(url);
        CREATE INDEX idx_bookmarks_folder ON bookmarks(folder_id, position);

        CREATE TABLE downloads (
            id             INTEGER PRIMARY KEY,
            url            TEXT NOT NULL,
            file_name      TEXT NOT NULL,
            path           TEXT NOT NULL,
            mime           TEXT NOT NULL DEFAULT '',
            total_bytes    INTEGER NOT NULL DEFAULT 0,
            received_bytes INTEGER NOT NULL DEFAULT 0,
            state          TEXT NOT NULL,
            started_at     INTEGER NOT NULL,
            ended_at       INTEGER
        );

        CREATE TABLE workspaces (
            id       TEXT PRIMARY KEY,
            name     TEXT NOT NULL,
            icon     TEXT NOT NULL DEFAULT '●',
            color    TEXT NOT NULL DEFAULT '#8B5CF6',
            position INTEGER NOT NULL DEFAULT 0,
            hidden   INTEGER NOT NULL DEFAULT 0
        );
        CREATE TABLE clusters (
            id           TEXT PRIMARY KEY,
            workspace_id TEXT NOT NULL REFERENCES workspaces(id) ON DELETE CASCADE,
            name         TEXT NOT NULL,
            color        TEXT NOT NULL DEFAULT '#8B5CF6',
            emoji        TEXT NOT NULL DEFAULT '',
            collapsed    INTEGER NOT NULL DEFAULT 0,
            position     INTEGER NOT NULL DEFAULT 0
        );
        CREATE TABLE tabs (
            id           TEXT PRIMARY KEY,
            workspace_id TEXT NOT NULL REFERENCES workspaces(id) ON DELETE CASCADE,
            cluster_id   TEXT REFERENCES clusters(id) ON DELETE SET NULL,
            url          TEXT NOT NULL,
            title        TEXT NOT NULL DEFAULT '',
            favicon      TEXT NOT NULL DEFAULT '',
            pinned       INTEGER NOT NULL DEFAULT 0,
            marker       TEXT NOT NULL DEFAULT '',
            muted        INTEGER NOT NULL DEFAULT 0,
            sleep_exempt INTEGER NOT NULL DEFAULT 0,
            position     INTEGER NOT NULL DEFAULT 0,
            last_active  INTEGER NOT NULL DEFAULT 0
        );
        CREATE INDEX idx_tabs_ws ON tabs(workspace_id, position);

        CREATE TABLE speed_dial (
            id       INTEGER PRIMARY KEY,
            title    TEXT NOT NULL,
            url      TEXT NOT NULL,
            position INTEGER NOT NULL DEFAULT 0
        );

        CREATE TABLE notes (
            id           INTEGER PRIMARY KEY,
            title        TEXT NOT NULL DEFAULT '',
            body         TEXT NOT NULL DEFAULT '',
            url          TEXT NOT NULL DEFAULT '',
            workspace_id TEXT NOT NULL DEFAULT '',
            pinned       INTEGER NOT NULL DEFAULT 0,
            updated_at   INTEGER NOT NULL
        );

        CREATE TABLE site_permissions (
            origin     TEXT NOT NULL,
            permission TEXT NOT NULL,
            state      TEXT NOT NULL,
            updated_at INTEGER NOT NULL,
            PRIMARY KEY (origin, permission)
        );

        CREATE TABLE adblock_exceptions (
            host TEXT PRIMARY KEY
        );

        CREATE TABLE collections (
            id          INTEGER PRIMARY KEY,
            name        TEXT NOT NULL,
            description TEXT NOT NULL DEFAULT '',
            created_at  INTEGER NOT NULL
        );
        CREATE TABLE collection_items (
            id            INTEGER PRIMARY KEY,
            collection_id INTEGER NOT NULL REFERENCES collections(id) ON DELETE CASCADE,
            title         TEXT NOT NULL,
            url           TEXT NOT NULL,
            note          TEXT NOT NULL DEFAULT '',
            position      INTEGER NOT NULL DEFAULT 0
        );
        """,
        // 2: WIISB Search's own full-text index of the pages this profile visited (never filled by private windows).
        """
        CREATE TABLE page_index (
            id         INTEGER PRIMARY KEY,
            url        TEXT NOT NULL UNIQUE,
            title      TEXT NOT NULL DEFAULT '',
            host       TEXT NOT NULL DEFAULT '',
            words      INTEGER NOT NULL DEFAULT 0,
            indexed_at INTEGER NOT NULL
        );
        CREATE INDEX idx_page_index_time ON page_index(indexed_at DESC);
        CREATE VIRTUAL TABLE page_fts USING fts5(title, body, host, tokenize = 'porter unicode61 remove_diacritics 2', prefix = '2 3');
        """,
    };

    /// <summary>
    /// WIISB Search's own web index (one file per profile, next to browser.db, so the crawler's frequent writes never block the
    /// browser's own database). It is derived data: it can be deleted at any time and the browser simply starts a new one.
    /// </summary>
    public static readonly IReadOnlyList<string> WebIndex = new[]
    {
        """
        CREATE TABLE crawl_url (
            id          INTEGER PRIMARY KEY,
            url         TEXT NOT NULL,
            norm        TEXT NOT NULL UNIQUE,
            host        TEXT NOT NULL,
            depth       INTEGER NOT NULL DEFAULT 0,
            origin      INTEGER NOT NULL DEFAULT 2,
            priority    REAL NOT NULL DEFAULT 0,
            state       INTEGER NOT NULL DEFAULT 0,
            fails       INTEGER NOT NULL DEFAULT 0,
            inhosts     INTEGER NOT NULL DEFAULT 0,
            added_at    INTEGER NOT NULL,
            fetched_at  INTEGER NOT NULL DEFAULT 0,
            next_at     INTEGER NOT NULL DEFAULT 0,
            http_status INTEGER NOT NULL DEFAULT 0,
            etag        TEXT NOT NULL DEFAULT '',
            last_mod    TEXT NOT NULL DEFAULT ''
        );
        CREATE INDEX idx_crawl_pick ON crawl_url(state, next_at, priority DESC);
        CREATE INDEX idx_crawl_host ON crawl_url(host);

        CREATE TABLE crawl_link (
            url_id    INTEGER NOT NULL REFERENCES crawl_url(id) ON DELETE CASCADE,
            from_host TEXT NOT NULL,
            PRIMARY KEY (url_id, from_host)
        ) WITHOUT ROWID;

        CREATE TABLE crawl_host (
            host          TEXT PRIMARY KEY,
            robots        TEXT,
            robots_at     INTEGER NOT NULL DEFAULT 0,
            blocked_until INTEGER NOT NULL DEFAULT 0
        ) WITHOUT ROWID;

        CREATE TABLE web_page (
            id         INTEGER PRIMARY KEY REFERENCES crawl_url(id) ON DELETE CASCADE,
            title      TEXT NOT NULL DEFAULT '',
            host       TEXT NOT NULL,
            words      INTEGER NOT NULL DEFAULT 0,
            lang       TEXT NOT NULL DEFAULT '',
            hash       TEXT NOT NULL DEFAULT '',
            indexed_at INTEGER NOT NULL
        );
        CREATE INDEX idx_web_page_host ON web_page(host);
        CREATE INDEX idx_web_page_hash ON web_page(hash);
        CREATE VIRTUAL TABLE web_fts USING fts5(title, body, host, tokenize = 'porter unicode61 remove_diacritics 2', prefix = '2 3');
        """,
    };
}
