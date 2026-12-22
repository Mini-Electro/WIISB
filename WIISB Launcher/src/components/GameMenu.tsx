// Right-click (or Shift+F10 / the menu key) on anything marked `data-game="<slug>"` opens that game's options.

import { useEffect, useLayoutEffect, useRef, useState, type KeyboardEvent, type ReactNode } from "react";
import { EyeOff, FolderOpen, FolderSearch, Heart, ImagePlus, Info, Pencil, Play, Square } from "lucide-react";
import { useApp } from "@/stores/appStore";
import { chooseArtwork, removeGame, reveal } from "@/features/library";
import { cx } from "./ui";

interface Target {
  slug: string;
  x: number;
  y: number;
}

function Item({ icon, children, onClick, danger, disabled }: { icon: ReactNode; children: ReactNode; onClick: () => void; danger?: boolean; disabled?: boolean }) {
  return (
    <button
      type="button"
      role="menuitem"
      disabled={disabled}
      onClick={onClick}
      className={cx(
        "flex w-full items-center gap-2.5 rounded-ctl px-2.5 py-2 text-left text-[13px] font-medium outline-none disabled:opacity-40",
        danger ? "text-danger hover:bg-danger/15 focus-visible:bg-danger/15" : "wash focus-visible:bg-accent/15",
      )}
    >
      <span className="grid w-4 shrink-0 place-items-center">{icon}</span>
      <span className="min-w-0 flex-1 truncate">{children}</span>
    </button>
  );
}

export function GameMenu() {
  const [target, setTarget] = useState<Target | null>(null);
  const [pos, setPos] = useState({ x: 0, y: 0 });
  const box = useRef<HTMLDivElement>(null);
  const game = useApp((s) => (target ? s.games.find((g) => g.slug === target.slug) : undefined));
  const state = useApp((s) => (target ? s.runtime[target.slug]?.state : undefined));
  const page = useApp((s) => s.page);
  const close = () => setTarget(null);

  useEffect(() => {
    const open = (e: MouseEvent) => {
      const el = e.target instanceof Element ? e.target.closest<HTMLElement>("[data-game]") : null;
      const slug = el?.dataset.game;
      if (!el || !slug || !useApp.getState().games.some((g) => g.slug === slug)) return setTarget(null);
      e.preventDefault();
      // The keyboard menu key reports no useful pointer position: open beside the focused item instead.
      const r = el.getBoundingClientRect();
      const fromPointer = e.clientX > 0 || e.clientY > 0;
      setTarget({ slug, x: fromPointer ? e.clientX : r.left + 16, y: fromPointer ? e.clientY : r.top + 16 });
    };
    window.addEventListener("contextmenu", open);
    return () => window.removeEventListener("contextmenu", open);
  }, []);

  useEffect(() => {
    if (!target) return;
    const before = document.activeElement as HTMLElement | null;
    const outside = (e: Event) => !box.current?.contains(e.target as Node) && setTarget(null);
    const away = () => setTarget(null);
    window.addEventListener("mousedown", outside, true);
    window.addEventListener("wheel", outside, true);
    window.addEventListener("resize", away);
    window.addEventListener("blur", away);
    return () => {
      window.removeEventListener("mousedown", outside, true);
      window.removeEventListener("wheel", outside, true);
      window.removeEventListener("resize", away);
      window.removeEventListener("blur", away);
      if (box.current?.contains(document.activeElement)) before?.focus?.();
    };
  }, [target]);

  useEffect(() => setTarget(null), [page]);

  // Keep the menu inside the window, then give it keyboard focus.
  useLayoutEffect(() => {
    const el = box.current;
    if (!target || !el) return;
    setPos({
      x: Math.max(8, Math.min(target.x, window.innerWidth - el.offsetWidth - 8)),
      y: Math.max(8, Math.min(target.y, window.innerHeight - el.offsetHeight - 8)),
    });
    el.focus({ preventScroll: true });
  }, [target]);

  if (!target || !game) return null;
  const { openGame, requestLaunch, setModal, toggleFavourite } = useApp.getState();
  const act = (fn: () => void) => () => {
    close();
    fn();
  };
  const busy = state === "running" || state === "launching";

  const onKeyDown = (e: KeyboardEvent) => {
    e.stopPropagation();
    if (e.key === "Escape" || e.key === "Tab") {
      e.preventDefault();
      return close();
    }
    if (e.key !== "ArrowDown" && e.key !== "ArrowUp") return;
    e.preventDefault();
    const items = [...(box.current?.querySelectorAll<HTMLButtonElement>("[role=menuitem]:not(:disabled)") ?? [])];
    if (!items.length) return;
    const at = items.indexOf(document.activeElement as HTMLButtonElement);
    const next = at < 0 ? (e.key === "ArrowDown" ? 0 : items.length - 1) : (at + (e.key === "ArrowDown" ? 1 : -1) + items.length) % items.length;
    items[next].focus();
  };

  return (
    <div
      ref={box}
      role="menu"
      tabIndex={-1}
      aria-label={`${game.title} options`}
      onKeyDown={onKeyDown}
      onClick={(e) => e.stopPropagation()}
      className="panel-elevated fixed z-[95] w-60 p-1.5 shadow-2xl outline-none"
      style={{ left: pos.x, top: pos.y }}
    >
      <div className="display truncate px-2.5 pb-1.5 pt-1 text-sm font-bold">{game.title}</div>
      {busy ? (
        <Item icon={<Square size={13} fill="currentColor" />} onClick={act(() => setModal({ type: "confirmStop", slug: game.slug }))}>Force stop</Item>
      ) : game.installed ? (
        <Item icon={<Play size={14} fill="currentColor" />} disabled={state === "launch_requested"} onClick={act(() => requestLaunch(game.slug))}>Play</Item>
      ) : (
        <Item icon={<FolderSearch size={15} />} onClick={act(() => setModal({ type: "locate", slug: game.slug }))}>Locate installation</Item>
      )}
      <Item icon={<Info size={15} />} onClick={act(() => openGame(game.slug))}>Details</Item>
      <Item icon={<Heart size={15} fill={game.isFavourite ? "currentColor" : "none"} />} onClick={act(() => void toggleFavourite(game.slug))}>
        {game.isFavourite ? "Remove from favourites" : "Add to favourites"}
      </Item>
      <div role="separator" className="my-1 border-t border-line" />
      <Item icon={<FolderOpen size={15} />} disabled={!game.installationPath && !game.launchTarget} onClick={act(() => void reveal("installation", game.slug))}>Open installation folder</Item>
      <Item icon={<Pencil size={15} />} onClick={act(() => setModal({ type: "launchSettings", slug: game.slug }))}>Launch settings</Item>
      <Item icon={<ImagePlus size={15} />} onClick={act(() => void chooseArtwork(game.slug))}>Change artwork…</Item>
      <div role="separator" className="my-1 border-t border-line" />
      <Item danger icon={<EyeOff size={15} />} onClick={act(() => void removeGame(game.slug))}>Remove from library</Item>
    </div>
  );
}
