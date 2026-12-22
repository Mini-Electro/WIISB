import { useEffect, useMemo, useRef, useState } from "react";
import { AnimatePresence, motion } from "motion/react";
import { getCurrentWindow } from "@tauri-apps/api/window";
import {
  ArrowLeft,
  Boxes,
  ChartColumn,
  Check,
  CircleAlert,
  CircleCheck,
  Copy,
  Heart,
  History,
  House,
  Info,
  LibraryBig,
  Minus,
  Palette,
  Search,
  Settings as SettingsIcon,
  Square,
  X,
} from "lucide-react";
import { useApp } from "@/stores/appStore";
import { useMotionScale, useNow } from "@/hooks/hooks";
import { THEME_OPTIONS } from "@/utils/theme";
import { formatClock } from "@/utils/format";
import type { Page, SortKey } from "@/types";
import { Logo } from "./common";
import { Button, IconButton, Tooltip, cx } from "./ui";

/* ------------------------------------------------------------ Window controls */
export function WindowControls() {
  const [maximized, setMaximized] = useState(false);
  useEffect(() => {
    const win = getCurrentWindow();
    let unlisten: (() => void) | undefined;
    const sync = () => void win.isMaximized().then(setMaximized).catch(() => {});
    sync();
    void win.onResized(sync).then((u) => (unlisten = u));
    return () => unlisten?.();
  }, []);
  const win = getCurrentWindow();
  const btn = "grid h-full w-11 place-items-center text-muted t-transition";
  return (
    <div className="ml-1 flex h-full">
      <button aria-label="Minimise" className={cx(btn, "wash hover:text-fg")} onClick={() => void win.minimize()}>
        <Minus size={16} />
      </button>
      <button aria-label={maximized ? "Restore" : "Maximise"} className={cx(btn, "wash hover:text-fg")} onClick={() => void win.toggleMaximize()}>
        {maximized ? <Copy size={13} /> : <Square size={13} />}
      </button>
      {/* Closing goes through the native close handler, so close-to-tray / confirm-exit apply. */}
      <button aria-label="Close" className={cx(btn, "hover:bg-[#e5484d] hover:text-white")} onClick={() => void win.close()}>
        <X size={17} />
      </button>
    </div>
  );
}

/* ---------------------------------------------------------------- Theme menu */
function ThemeMenu() {
  const theme = useApp((s) => s.settings?.theme);
  const patch = useApp((s) => s.patchSettings);
  const [open, setOpen] = useState(false);
  const ref = useRef<HTMLDivElement>(null);
  useEffect(() => {
    if (!open) return;
    const close = (e: MouseEvent) => !ref.current?.contains(e.target as Node) && setOpen(false);
    const esc = (e: KeyboardEvent) => e.key === "Escape" && setOpen(false);
    window.addEventListener("mousedown", close);
    window.addEventListener("keydown", esc);
    return () => {
      window.removeEventListener("mousedown", close);
      window.removeEventListener("keydown", esc);
    };
  }, [open]);
  return (
    <div className="relative" ref={ref}>
      <IconButton label="Theme" active={open} onClick={() => setOpen((o) => !o)}>
        <Palette size={18} />
      </IconButton>
      {open && (
        <div className="panel-elevated absolute right-0 top-11 z-[90] max-h-[72vh] w-60 overflow-y-auto p-1.5 shadow-2xl">
          {THEME_OPTIONS.map((t) => (
            <button
              key={t.id}
              onClick={() => {
                void patch({ theme: t.id, accentColor: null, backgroundColor: null, panelColor: null });
                setOpen(false);
              }}
              className="flex w-full items-center gap-3 rounded-ctl px-2.5 py-2 text-left text-sm font-medium wash grow-xs"
            >
              <span className="flex overflow-hidden rounded-md border border-line-strong">
                {t.swatch.map((c) => (
                  <span key={c} className="h-5 w-4" style={{ background: c }} />
                ))}
              </span>
              <span className="flex-1">{t.name}</span>
              {theme === t.id && <Check size={15} className="text-accent2" />}
            </button>
          ))}
          <div className="mt-1 border-t border-line px-2.5 pt-2 text-[11px] text-muted">Fine-tune colours in Settings → Appearance.</div>
        </div>
      )}
    </div>
  );
}

/* --------------------------------------------------------------- Navigation */
export const SORT_OPTIONS: { value: SortKey; label: string }[] = [
  { value: "name", label: "Name" },
  { value: "lastPlayed", label: "Last played" },
  { value: "playtime", label: "Playtime" },
  { value: "added", label: "Recently added" },
];

const NAV: { page: Page; label: string; icon: typeof House }[] = [
  { page: "home", label: "Home", icon: House },
  { page: "library", label: "Library", icon: LibraryBig },
  { page: "recent", label: "Recent", icon: History },
  { page: "favourites", label: "Favourites", icon: Heart },
  { page: "stats", label: "Statistics", icon: ChartColumn },
  { page: "other", label: "WIISB's", icon: Boxes },
];

/** The floating tab strip. The highlight slides from tab to tab; only the current tab needs room for its name
 *  on a narrow window. "Compact navigation" (Ctrl+B, the old sidebar setting) keeps every tab icon-only. */
function Tabs() {
  const page = useApp((s) => s.page);
  const navigate = useApp((s) => s.navigate);
  const compact = useApp((s) => s.settings?.sidebarCollapsed ?? false);
  const scale = useMotionScale();
  return (
    <nav aria-label="Main" className="dock flex items-center gap-0.5 p-1">
      {NAV.map(({ page: p, label, icon: Icon }) => {
        const active = page === p || (page === "game" && p === "library");
        const btn = (
          <button
            key={p}
            onClick={() => navigate(p)}
            aria-current={active ? "page" : undefined}
            aria-label={label}
            className={cx("relative flex h-9 items-center gap-2 rounded-full px-3 text-[13px] font-semibold t-transition", active ? "text-onaccent" : "text-muted wash hover:text-fg")}
          >
            {active && <motion.span layoutId="nav-pill" transition={{ type: "spring", stiffness: 420, damping: 34, duration: 0.3 * scale }} className="absolute inset-0 rounded-full bg-accent shadow-[0_6px_20px_-6px_var(--c-accent)]" />}
            <Icon size={17} className="relative" />
            {!compact && <span className={cx("relative whitespace-nowrap", !active && "hidden xl:inline")}>{label}</span>}
          </button>
        );
        return (
          <Tooltip key={p} label={label} side="bottom">
            {btn}
          </Tooltip>
        );
      })}
    </nav>
  );
}

/** A round search button that stretches into a box when you click it, press Ctrl+K, or have typed something. */
function SearchBox() {
  const page = useApp((s) => s.page);
  const query = useApp((s) => s.query);
  const setQuery = useApp((s) => s.setQuery);
  const navigate = useApp((s) => s.navigate);
  const [focused, setFocused] = useState(false);
  const inputRef = useRef<HTMLInputElement>(null);
  const scale = useMotionScale();
  const open = focused || !!query;

  useEffect(() => {
    const focus = () => {
      inputRef.current?.focus();
      inputRef.current?.select();
    };
    window.addEventListener("wiisb:focus-search", focus);
    return () => window.removeEventListener("wiisb:focus-search", focus);
  }, []);

  return (
    <motion.label
      initial={false}
      animate={{ width: open ? 232 : 36 }}
      transition={{ duration: 0.28 * scale, ease: [0.2, 0.8, 0.2, 1] }}
      className={cx("dock relative flex h-9 shrink-0 cursor-text items-center overflow-hidden", open && "!border-accent/60")}
      title="Search games (Ctrl+K)"
    >
      <Search size={16} className="pointer-events-none absolute left-[9px] text-muted" />
      <input
        ref={inputRef}
        type="search"
        value={query}
        placeholder={open ? "Search games" : ""}
        aria-label="Search games"
        onFocus={() => setFocused(true)}
        onBlur={() => setFocused(false)}
        onChange={(e) => {
          setQuery(e.target.value);
          if (e.target.value && !["library", "favourites", "recent"].includes(page)) navigate("library");
        }}
        onKeyDown={(e) => e.key === "Escape" && (setQuery(""), e.currentTarget.blur())}
        className="h-full w-full cursor-pointer bg-transparent pl-9 pr-3 text-[13px] placeholder:text-muted/70 focus:cursor-text focus:outline-none [&::-webkit-search-cancel-button]:hidden"
      />
    </motion.label>
  );
}

function RunningPill() {
  const runtime = useApp((s) => s.runtime);
  const games = useApp((s) => s.games);
  const navigate = useApp((s) => s.navigate);
  const running = useMemo(() => Object.values(runtime).find((r) => r.state === "running"), [runtime]);
  const game = games.find((g) => g.slug === running?.slug);
  const now = useNow(!!running, 1000);
  if (!running || !game) return null;
  return (
    <button onClick={() => navigate("game", game.slug)} title={`${game.title} is running`} className="dock flex h-9 min-w-0 shrink items-center gap-2 !border-success/40 px-3 text-left grow-sm">
      <span className="pulse-ring h-2 w-2 shrink-0 rounded-full bg-success" />
      <span className="hidden max-w-[130px] truncate text-[13px] font-semibold 2xl:block">{game.title}</span>
      <span className="text-[12px] font-semibold tabular-nums text-success">{running.startedAt ? formatClock(now - running.startedAt) : "…"}</span>
    </button>
  );
}

export function NavBar() {
  const page = useApp((s) => s.page);
  const navigate = useApp((s) => s.navigate);
  const goBack = useApp((s) => s.goBack);
  const library = useApp((s) => s.library);

  return (
    <header data-tauri-drag-region className="relative z-30 flex h-16 shrink-0 items-center gap-3 pl-4">
      <div data-tauri-drag-region className="flex shrink-0 items-center gap-3">
        <button onClick={() => navigate("home")} aria-label="WIISB Launcher home" className="grid h-10 w-10 place-items-center rounded-2xl hover-grow">
          <Logo size={34} />
        </button>
        {page === "game" && (
          <IconButton label="Back (Alt+←)" onClick={goBack}>
            <ArrowLeft size={18} />
          </IconButton>
        )}
      </div>

      <Tabs />

      <div data-tauri-drag-region className="h-full min-w-2 flex-1" />

      <RunningPill />
      <SearchBox />
      <Tooltip label={library?.message ?? (library?.available ? "Library folder reachable" : "Library drive offline")} side="bottom">
        <span className="grid h-9 w-4 place-items-center" aria-label={library?.available ? "Library online" : "Library drive offline"} role="img">
          <span className={cx("h-2 w-2 rounded-full", library?.available ? "bg-success" : "bg-danger")} />
        </span>
      </Tooltip>
      <ThemeMenu />
      <IconButton label="Settings (Ctrl+,)" active={page === "settings"} onClick={() => navigate("settings")}>
        <SettingsIcon size={18} />
      </IconButton>
      <div className="h-11 self-start">
        <WindowControls />
      </div>
    </header>
  );
}

/** Two soft lights that drift behind the whole window. Pure CSS, and it stops when animations are off. */
export function Aurora() {
  return (
    <div aria-hidden className="pointer-events-none absolute inset-0 -z-10 overflow-hidden">
      <div className="aurora aurora-a" />
      <div className="aurora aurora-b" />
    </div>
  );
}

/* ------------------------------------------------------------------- Banners */
export function Banners() {
  const library = useApp((s) => s.library);
  const dbRecovery = useApp((s) => s.dbRecovery);
  const retry = useApp((s) => s.retryLibrary);
  const choose = useApp((s) => s.chooseLibraryRoot);
  const navigate = useApp((s) => s.navigate);
  const [hideDb, setHideDb] = useState(false);
  return (
    <>
      {library && !library.available && (
        <div role="alert" className="flex flex-wrap items-center gap-3 border-b border-danger/30 bg-danger/10 px-5 py-2.5 text-sm">
          <CircleAlert size={18} className="shrink-0 text-danger" />
          <span className="min-w-0 flex-1 font-medium">{library.message ?? "Your game library drive could not be accessed."}</span>
          <Button size="sm" variant="secondary" onClick={() => void retry()}>
            Retry
          </Button>
          <Button size="sm" variant="secondary" onClick={() => void choose()}>
            Change library folder
          </Button>
          <Button size="sm" variant="ghost" onClick={() => navigate("settings")}>
            Open settings
          </Button>
        </div>
      )}
      {dbRecovery && !hideDb && (
        <div role="alert" className="flex flex-wrap items-center gap-3 border-b border-warning/30 bg-warning/10 px-5 py-2.5 text-sm">
          <Info size={18} className="shrink-0 text-warning" />
          <span className="min-w-0 flex-1">
            The launcher database couldn't be opened, so a fresh one was created. Your original data was kept at <span className="font-mono text-xs">{dbRecovery.preservedAt}</span>.
          </span>
          <Button size="sm" variant="ghost" onClick={() => setHideDb(true)}>
            Dismiss
          </Button>
        </div>
      )}
    </>
  );
}

/* --------------------------------------------------------------------- Toasts */
export function ToastHost() {
  const toasts = useApp((s) => s.toasts);
  const dismiss = useApp((s) => s.dismissToast);
  const scale = useMotionScale();
  return (
    <div className="pointer-events-none fixed bottom-5 right-5 z-[120] flex w-[360px] flex-col gap-2" aria-live="polite">
      <AnimatePresence initial={false}>
        {toasts.map((t) => (
          <motion.div
            key={t.id}
            layout
            initial={{ opacity: 0, x: 40 * scale, scale: 0.97 }}
            animate={{ opacity: 1, x: 0, scale: 1 }}
            exit={{ opacity: 0, x: 40 * scale }}
            transition={{ duration: 0.22 * scale }}
            className="glass pointer-events-auto flex items-start gap-3 rounded-card p-3.5 shadow-2xl"
            role={t.kind === "error" ? "alert" : "status"}
          >
            {t.kind === "error" ? <CircleAlert size={18} className="mt-0.5 shrink-0 text-danger" /> : t.kind === "success" ? <CircleCheck size={18} className="mt-0.5 shrink-0 text-success" /> : <Info size={18} className="mt-0.5 shrink-0 text-accent2" />}
            <div className="min-w-0 flex-1">
              <div className="text-sm font-semibold leading-snug">{t.title}</div>
              {t.message && <div className="mt-0.5 break-words text-[13px] leading-snug text-muted">{t.message}</div>}
            </div>
            <button aria-label="Dismiss" onClick={() => dismiss(t.id)} className="text-muted hover:text-fg">
              <X size={15} />
            </button>
          </motion.div>
        ))}
      </AnimatePresence>
    </div>
  );
}
