import { useMemo, useRef, useState } from "react";
import { AnimatePresence, motion } from "motion/react";
import { ChevronLeft, ChevronRight, Clock, Gamepad2, History, RefreshCw, Timer, Trophy } from "lucide-react";
import { useApp } from "@/stores/appStore";
import { useMotionScale, useNow } from "@/hooks/hooks";
import { recentlyPlayed } from "@/utils/library";
import { effectiveDuration, summarize } from "@/utils/stats";
import { formatDuration, relativeTime } from "@/utils/format";
import { Artwork, FavouriteButton, GameCard, PlayButton, useGameStats } from "@/components/game";
import { EmptyState, StatTile } from "@/components/common";
import { Button, cx } from "@/components/ui";
import type { Game } from "@/types";

const greeting = () => {
  const h = new Date().getHours();
  return h < 5 ? "Late night session" : h < 12 ? "Good morning" : h < 18 ? "Good afternoon" : "Good evening";
};

/** The big banner: one game at a time, with little thumbnails to swap it for another you played recently. */
function Spotlight({ picks, now }: { picks: { game: Game; lastPlayedAt: number }[]; now: number }) {
  const openGame = useApp((s) => s.openGame);
  const stats = useGameStats();
  const scale = useMotionScale();
  const [chosen, setChosen] = useState<string | null>(null);
  const current = picks.find((p) => p.game.slug === chosen) ?? picks[0]!;
  const { game } = current;

  return (
    <section data-game={game.slug} className="relative isolate overflow-hidden rounded-[calc(var(--radius)*1.8)] border border-line">
      <AnimatePresence initial={false}>
        <motion.div
          key={game.slug}
          className="absolute inset-0 -z-10"
          initial={{ opacity: 0, scale: 1 + 0.08 * scale }}
          animate={{ opacity: 1, scale: 1 }}
          exit={{ opacity: 0 }}
          transition={{ duration: 0.7 * scale, ease: [0.2, 0.7, 0.2, 1] }}
        >
          <Artwork game={game} variant="hero" ratio="fill" titleSize="lg" className="!absolute inset-0 [&_.art-fallback]:!items-end [&_.art-fallback]:pr-[7%]" />
        </motion.div>
      </AnimatePresence>
      <div className="absolute inset-0 -z-10 bg-gradient-to-r from-bg via-bg/75 to-transparent" />
      <div className="absolute inset-0 -z-10 bg-gradient-to-t from-bg/90 via-transparent to-transparent" />

      <div className="flex min-h-[350px] flex-col justify-end gap-5 p-7">
        <motion.div key={game.slug} initial={{ opacity: 0, x: -24 * scale }} animate={{ opacity: 1, x: 0 }} transition={{ duration: 0.4 * scale, ease: [0.2, 0.8, 0.2, 1] }}>
          <div className="eyebrow mb-3">{current === picks[0] ? "Continue where you left off" : "Also played recently"}</div>
          <button onClick={() => openGame(game.slug)} className="display block max-w-[min(720px,90%)] truncate text-left text-[clamp(36px,5vw,60px)] font-extrabold leading-[1.02] t-transition hover:text-accent2">
            {game.title}
          </button>
          <div className="mt-3 flex flex-wrap gap-x-6 gap-y-1 text-[13px] text-muted">
            <span className="flex items-center gap-1.5"><Clock size={14} /> Last played {relativeTime(current.lastPlayedAt, now)}</span>
            <span className="flex items-center gap-1.5"><Timer size={14} /> {formatDuration(stats[game.slug]?.totalSecs ?? 0)} recorded playtime</span>
          </div>
        </motion.div>
        <div className="flex flex-wrap items-end justify-between gap-4">
          <div className="flex items-center gap-3">
            <PlayButton game={game} size="lg" className="min-w-[180px]" />
            <FavouriteButton game={game} className="!h-12 !w-12 !bg-elevated border border-line" />
            <Button size="lg" variant="secondary" onClick={() => openGame(game.slug)}>Details</Button>
          </div>
          {picks.length > 1 && (
            <div className="flex gap-2" role="group" aria-label="Recently played">
              {picks.map((p) => {
                const on = p.game.slug === game.slug;
                return (
                  <button
                    key={p.game.slug}
                    data-game={p.game.slug}
                    onClick={() => setChosen(p.game.slug)}
                    aria-pressed={on}
                    aria-label={`Show ${p.game.title}`}
                    title={p.game.title}
                    className={cx("overflow-hidden rounded-ctl border-2 t-transition hover-grow", on ? "border-accent" : "border-transparent opacity-60 hover:opacity-100")}
                  >
                    <Artwork game={p.game} ratio="landscape" titleSize="sm" className="h-12 w-[86px]" />
                  </button>
                );
              })}
            </div>
          )}
        </div>
      </div>
    </section>
  );
}

export function HomePage() {
  const games = useApp((s) => s.games);
  const sessions = useApp((s) => s.sessions);
  const openGame = useApp((s) => s.openGame);
  const navigate = useApp((s) => s.navigate);
  const scan = useApp((s) => s.scan);
  const scanning = useApp((s) => s.scanning);
  const stats = useGameStats();
  const live = sessions.some((s) => s.completionStatus === "active");
  const now = useNow(live, 15000);
  const shelf = useRef<HTMLDivElement>(null);

  const recent = useMemo(() => recentlyPlayed(games, sessions), [games, sessions]);
  const summary = useMemo(() => summarize(sessions, games, now), [sessions, games, now]);
  // Spotlight: the most recently played games that can actually be launched now.
  const picks = useMemo(() => recent.filter((r) => r.game.installed).slice(0, 4), [recent]);
  const missing = games.filter((g) => !g.installed);
  const mostPlayed = summary.mostPlayed ? games.find((g) => g.slug === summary.mostPlayed!.slug) : null;
  const lastPlayed = summary.lastPlayed ? games.find((g) => g.slug === summary.lastPlayed!.slug) : null;
  // The shelf: favourites, then recently played, then the rest, capped so a big library stays tidy.
  const quick = useMemo(() => {
    const order = new Map(recent.map((r, i) => [r.game.slug, i]));
    return [...games]
      .sort((a, b) => Number(b.isFavourite) - Number(a.isFavourite) || (order.get(a.slug) ?? 999) - (order.get(b.slug) ?? 999) || a.sortOrder - b.sortOrder)
      .slice(0, 16);
  }, [games, recent]);
  const slide = (dir: number) => shelf.current?.scrollBy({ left: dir * shelf.current.clientWidth * 0.8 });

  return (
    <div className="page-pad space-y-[calc(var(--gap)*1.4)] !pt-2">
      <section className="flex flex-wrap items-baseline justify-between gap-2">
        <h1 className="display headline text-[30px] font-extrabold leading-tight">{greeting()}</h1>
        <p className="text-[13px] text-muted">
          {games.filter((g) => g.installed).length} of {games.length} games ready to play
        </p>
      </section>

      {picks.length > 0 ? (
        <Spotlight picks={picks} now={now} />
      ) : (
        <section className="panel p-2">
          <EmptyState
            compact
            title={missing.length === games.length ? "Let's find your games" : "Ready when you are"}
            action={
              missing.length === games.length ? (
                <Button variant="primary" loading={scanning} icon={<RefreshCw size={16} />} onClick={() => void scan(false)}>Scan library folder</Button>
              ) : (
                <Button variant="primary" onClick={() => navigate("library")}>Open library</Button>
              )
            }
          >
            {missing.length === games.length
              ? "WIISB Launcher hasn't linked any games yet. Scan for games — your library folder, Steam, Epic and more — or point it at each game yourself."
              : "Launch a game and it will appear here in the spotlight, with its real last-played time and playtime."}
          </EmptyState>
        </section>
      )}

      <section>
        <div className="mb-1 flex items-center justify-between gap-3">
          <h2 className="display text-[20px] font-bold">Quick launch</h2>
          <div className="flex items-center gap-1">
            <Button size="sm" variant="ghost" onClick={() => navigate("library")}>View all {games.length} games</Button>
            <Button size="sm" variant="secondary" aria-label="Scroll left" className="!rounded-full !px-2" icon={<ChevronLeft size={16} />} onClick={() => slide(-1)} />
            <Button size="sm" variant="secondary" aria-label="Scroll right" className="!rounded-full !px-2" icon={<ChevronRight size={16} />} onClick={() => slide(1)} />
          </div>
        </div>
        {/* the padding leaves room for the cards to rise and glow without being cut off */}
        <div ref={shelf} className="shelf -mx-3 gap-[var(--gap)] px-3 py-3 [scroll-padding-inline:12px]" style={{ gridAutoColumns: "clamp(160px, 15vw, 210px)" }}>
          {quick.map((g, i) => (
            <GameCard key={g.slug} game={g} stats={stats[g.slug]} index={i} />
          ))}
        </div>
      </section>

      <section className="grid grid-cols-[repeat(auto-fit,minmax(170px,1fr))] gap-3">
        <StatTile icon={<Gamepad2 size={20} />} label="In library" value={games.length} sub={`${games.filter((g) => g.installed).length} installed`} />
        <StatTile icon={<Timer size={20} />} label="Playtime" value={formatDuration(summary.totalSecs)} sub="across all games" />
        <StatTile icon={<Clock size={20} />} label="Sessions" value={summary.completedCount} sub={summary.sessionCount > summary.completedCount ? `${summary.sessionCount - summary.completedCount} in progress` : "completed"} />
        <StatTile icon={<Trophy size={20} />} label="Most played" value={mostPlayed?.title ?? "—"} sub={summary.mostPlayed ? formatDuration(summary.mostPlayed.totalSecs) : "No data yet"} />
        <StatTile icon={<History size={20} />} label="Most recent" value={lastPlayed?.title ?? "—"} sub={summary.lastPlayed?.lastPlayedAt ? relativeTime(summary.lastPlayed.lastPlayedAt, now) : "No data yet"} />
      </section>

      {recent.length > 0 && (
        <section className="panel p-5">
          <h2 className="display mb-3 text-[20px] font-bold">Recently played</h2>
          <ul className="grid gap-x-8 lg:grid-cols-2">
            {recent.slice(0, 6).map(({ game, lastPlayedAt }) => {
              const last = [...sessions].filter((s) => s.slug === game.slug).sort((a, b) => b.startedAt - a.startedAt)[0];
              return (
                <li key={game.slug} data-game={game.slug} className="flex items-center gap-3 border-b border-line py-2.5">
                  <Artwork game={game} ratio="square" titleSize="sm" className="h-12 w-12 shrink-0 cursor-pointer rounded-ctl" />
                  <button className="min-w-0 flex-1 text-left" onClick={() => openGame(game.slug)}>
                    <div className="display truncate font-semibold">{game.title}</div>
                    <div className="text-xs text-muted">{relativeTime(lastPlayedAt, now)} · session {formatDuration(last ? effectiveDuration(last, now) : 0)}</div>
                  </button>
                  <PlayButton game={game} size="sm" className="min-w-[112px]" />
                </li>
              );
            })}
          </ul>
        </section>
      )}
    </div>
  );
}
