// Open Desktop sidebar: dragging tabs, splits, folders and Essentials
// (docs/desktop/spec/tab-drag.md).
//
// Inside the sidebar the drag is pointer events: the row follows the pointer in
// the same frame. When the pointer leaves the sidebar, the browser takes over
// with a system drag, which comes back here as drag events. Both feed one hit
// test. A drop is one moveItems() call. The rows keep their gap until the model
// with the new order arrives.

import { Glide, kMotion, ListLayout, TileLayout } from "./drag-layout.js";
import type { Gap, Into, Tile } from "./drag-layout.js";
import type { DragOffer, Item, MoveTarget, SidebarActions, SidebarModel } from "./model.js";

const kSlop = 5;
const kLeave = 16;
const kEdge = 12;
const kEdgeTravel = 16;
const kEdgeMs = 500;
const kIconMs = 250;
const kFolderMs = 400;
const kScrollZone = 40;
const kScrollSpeed = 1100;
// A gap for more rows than this hides the place it is in.
const kMaxGapRows = 4;

// Marks the system drag that the browser started for tabs.
export const kTabDragType = "application/x-open-tabs";

export interface DragParts {
  readonly sidebar: HTMLElement;
  readonly pager: HTMLElement;
  readonly switcher: HTMLElement;
  // The page of the active Space, and the Essentials it shows.
  page(): { readonly id: string; readonly space: HTMLElement; readonly header: HTMLElement; readonly scroll: HTMLElement };
  essentials(): HTMLElement;
  model(): SidebarModel;
  // Gives every page the room that the Essentials need now.
  layoutEssentials(): void;
}

type Target = Gap | Into | Tile | { readonly kind: "space"; readonly button: HTMLElement; readonly target: MoveTarget };

// inside: pointer events. outside: a system drag of our own tabs. guest: a
// system drag from elsewhere. dropping: the browser has the move.
type Phase = "inside" | "outside" | "guest" | "dropping";

interface Session {
  phase: Phase;
  readonly ids: readonly string[];
  // The row under the pointer.
  readonly lead: string;
  readonly pointer: number;
  readonly folder: boolean;
  readonly split: boolean;
  readonly title: string;
  // Where the tabs go in another Space that shows only its icon.
  readonly section: "pinned" | "normal";
  readonly space: string;
  readonly scroll: HTMLElement;
  readonly scrollTop: number;
  readonly startX: number;
  // Folders that this drag opened.
  readonly opened: Set<string>;
  card: Card | null;
  x: number;
  y: number;
  // Above the pointer: the top edge of the dragged row.
  grabY: number;
  target: Target | null;
  // The order that the browser had at the drop, and the first model with the
  // result of it.
  order: string;
  shown: number;
  // The system drag left the sidebar, and the browser says that it ended here.
  // Then the page gets a drop, or a dragleave from a place that takes nothing.
  left: boolean;
  dropped: boolean;
}

interface Entry {
  x: number;
  y: number;
  dropped: boolean;
  refused: boolean;
}

const reducedMotion = matchMedia("(prefers-reduced-motion: reduce)");

function el(name: string): HTMLElement {
  const element = document.createElement("div");
  element.dataset["open"] = name;
  return element;
}

// The dragged row under the pointer. `outer` follows the pointer; the box in
// it changes its size and offset with a transition.
class Card {
  readonly outer = el("drag-card");
  private readonly box = el("drag-card-box");
  private readonly tab: boolean;
  private readonly split: boolean;

  constructor(row: HTMLElement, count: number, readonly grabX: number, readonly grabY: number,
              readonly width: number, readonly height: number) {
    const copy = row.cloneNode(true) as HTMLElement;
    for (const element of [copy, ...copy.querySelectorAll("*")]) {
      for (const name of ["id", "data-id", "role", "tabindex", "aria-selected", "aria-expanded"]) {
        element.removeAttribute(name);
      }
    }
    copy.style.translate = "";
    this.tab = copy.dataset["open"] === "tab";
    this.split = copy.dataset["open"] === "split";
    this.box.append(copy);
    if (count > 1) {
      this.box.setAttribute("stack", count > 2 ? "3" : "2");
      const badge = el("drag-count");
      badge.textContent = String(count);
      this.box.append(badge);
    }
    this.outer.setAttribute("aria-hidden", "true");
    this.outer.append(this.box);
    this.resize(width, height, copy.hasAttribute("essential"));
  }

  // The size at the pointer: a row in the list, a tile over the Essentials.
  resize(width: number, height: number, essential: boolean): void {
    const child = this.box.firstElementChild!;
    if (this.tab || this.split) {
      child.toggleAttribute("essential", essential);
    }
    if (this.split) {
      for (const pane of child.querySelectorAll<HTMLElement>('[data-open="tab"]')) {
        pane.toggleAttribute("essential", essential);
      }
    }
    this.box.style.width = `${width}px`;
    this.box.style.height = `${height}px`;
  }

  follow(x: number, y: number, bounds: DOMRect): void {
    // Clamp only the picture. Percentages follow its animated size between
    // a tile and a row. Leave room for the scale and the stack badge.
    const inset = 8;
    this.box.style.maxWidth = `${bounds.width - 2 * inset}px`;
    const dx = `clamp(${bounds.left + inset}px, ${x}px - ${100 * this.grabX / this.width}%, ${bounds.right - inset}px - 100%)`;
    const dy = `clamp(${bounds.top + inset}px, ${y}px - ${100 * this.grabY / this.height}%, ${bounds.bottom - inset}px - 100%)`;
    this.outer.style.translate = `${dx} ${dy}`;
  }

  get rect(): DOMRect {
    return this.box.getBoundingClientRect();
  }

  // Moves the card onto `rect` and removes it.
  async land(rect: DOMRect | null, icon: HTMLElement | null): Promise<void> {
    const from = this.rect;
    this.box.toggleAttribute("landing", true);
    if (!reducedMotion.matches) {
      const end = icon?.getBoundingClientRect();
      const frames = rect ? [{}, { translate: `${rect.left - from.left}px ${rect.top - from.top}px` }]
        : end ? [{}, { translate: `${end.left + end.width / 2 - from.left - from.width / 2}px ${end.top + end.height / 2 - from.top - from.height / 2}px`, scale: 0.2, opacity: 0 }]
        : [{}, { opacity: 0 }];
      await this.outer.animate(frames, { ...kMotion, composite: rect || end ? "add" : "replace", fill: "forwards" }).finished.catch(() => {});
    }
    this.outer.remove();
  }
}

export class TabDrag {
  private readonly layer = el("drag-layer");
  private readonly status = el("drag-status");
  private readonly list: ListLayout;
  private readonly tiles = new TileLayout();
  private readonly glide = new Glide();
  private press: { row: HTMLElement; pointer: number; x: number; y: number } | null = null;
  private session: Session | null = null;
  // The Space whose rows are measured, and the shape that they had.
  private measured = "";
  private shape = "";
  private bounds = new DOMRect();
  // Above this line a tab goes to the Essentials.
  private essentialsEnd = 0;
  private icons: Array<{ readonly rect: DOMRect; readonly button: HTMLElement }> = [];
  private dwell: { readonly key: string; readonly timer: number; readonly y: number } | null = null;
  private scrolling = 0;
  private swallowClick = false;
  private landing: HTMLElement[] = [];
  // Moves by keyboard run one after the other. The last one, for its motion.
  private steps = Promise.resolve();
  private stepped: { readonly id: string; readonly at: number } | null = null;
  private rendered = (): void => {};
  // Tabs from another window are over the sidebar, and the browser says which.
  private entry: Entry | null = null;

  constructor(private readonly parts: DragParts, private readonly actions: SidebarActions) {
    const { sidebar, pager } = parts;
    this.list = new ListLayout(el("drag-slot"));
    this.status.setAttribute("role", "status");
    sidebar.append(this.layer, this.status);

    sidebar.addEventListener("pointerdown", event => this.onDown(event));
    window.addEventListener("pointermove", event => this.onMove(event));
    window.addEventListener("pointerup", event => this.onUp(event));
    window.addEventListener("pointercancel", event => this.onLost(event));
    sidebar.addEventListener("lostpointercapture", event => this.onLost(event));
    // A native menu would take the release.
    window.addEventListener("contextmenu", event => {
      if (this.session) {
        event.preventDefault();
        event.stopImmediatePropagation();
      }
    }, true);
    sidebar.addEventListener("click", event => {
      if (this.swallowClick) {
        this.swallowClick = false;
        event.stopImmediatePropagation();
        event.preventDefault();
      }
    }, true);
    // Before every other Escape handler of the page.
    window.addEventListener("keydown", event => {
      if (event.key === "Escape" && this.session?.phase === "inside") {
        event.preventDefault();
        event.stopImmediatePropagation();
        this.cancel();
      } else {
        this.onKey(event);
      }
    }, true);
    pager.addEventListener("space-pager-settled", () => this.measure());
    pager.addEventListener("scroll", event => {
      if (event.target === this.list.scroll && this.aiming) {
        this.list.scrollTop = this.list.scroll!.scrollTop;
        this.aim();
      }
    }, { capture: true, passive: true });

    for (const type of ["dragenter", "dragover"] as const) {
      sidebar.addEventListener(type, event => this.onDragOver(event));
    }
    sidebar.addEventListener("dragleave", event => {
      if (!sidebar.contains(event.relatedTarget as Node | null)) {
        this.onDragLeave();
      }
    });
    sidebar.addEventListener("drop", event => this.onDrop(event));
  }

  get active(): boolean {
    return this.session !== null;
  }

  private get aiming(): boolean {
    return this.session !== null && this.session.phase !== "dropping";
  }

  private get moves(): boolean {
    return !reducedMotion.matches;
  }

  // --- Pointer --------------------------------------------------------------

  private onDown(event: PointerEvent): void {
    if (this.session?.phase === "inside") {
      return;
    }
    this.swallowClick = false;
    if (event.button !== 0 || event.pointerType === "touch") {
      return;
    }
    if (this.session?.phase === "dropping") {
      this.finish();
    }
    const target = event.target as Element;
    const row = target.closest<HTMLElement>('[data-open="tab"], [data-open="folder-label"]') ??
      target.closest<HTMLElement>('[data-open="split"]')?.querySelector<HTMLElement>('[data-open="tab"]') ?? null;
    this.press = row && !target.closest("button, input, [inert]") ? { row, pointer: event.pointerId, x: event.clientX, y: event.clientY } : null;
  }

  private onMove(event: PointerEvent): void {
    const { press } = this;
    if (event.pointerId !== (press ?? this.session)?.pointer) {
      return;
    }
    if (press) {
      if (!event.buttons || !press.row.isConnected) {
        this.press = null;
      } else if (Math.hypot(event.clientX - press.x, event.clientY - press.y) > kSlop) {
        this.press = null;
        this.start(event, press);
      }
      return;
    }
    const { session } = this;
    if (session?.phase !== "inside") {
      return;
    }
    session.x = event.clientX;
    session.y = event.clientY;
    session.card!.follow(session.x, session.y, this.bounds);
    if (this.actions.dragOut && this.isOut(event)) {
      void this.leave(event);
    } else {
      this.aim();
    }
  }

  // Past a side edge, or above or below the window. The toolbar over the
  // sidebar is not a target, so the drag stays here.
  private isOut(event: PointerEvent): boolean {
    const past = Math.max(this.bounds.left - event.clientX, event.clientX - this.bounds.right,
      window.screenY - event.screenY, event.screenY - window.screenY - window.outerHeight);
    return past > kLeave;
  }

  private onUp(event: PointerEvent): void {
    if (event.pointerId === this.press?.pointer) {
      this.press = null;
    } else if (this.session?.phase === "inside" && event.pointerId === this.session.pointer) {
      void this.commit();
    }
  }

  private onLost(event: PointerEvent): void {
    if (event.pointerId === this.press?.pointer) {
      this.press = null;
    } else if (this.session?.phase === "inside" && event.pointerId === this.session.pointer) {
      this.cancel();
    }
  }

  private start(event: PointerEvent, press: { row: HTMLElement; pointer: number; x: number; y: number }): void {
    const { sidebar } = this.parts;
    const { row } = press;
    // Ends the press effect, which scales the row.
    sidebar.setAttribute("dragging", "inside");
    const label = row.dataset["open"] === "folder-label";
    const item = label ? row.parentElement! : row;
    const split = row.closest<HTMLElement>('[data-open="split"]');
    const page = this.parts.page();
    const lead = ((split?.firstElementChild ?? item) as HTMLElement).dataset["id"]!;
    let ids = [lead];
    if (row.hasAttribute("multiselected")) {
      ids = [...new Set([this.parts.essentials(), page.scroll].flatMap(root =>
        [...root.querySelectorAll<HTMLElement>('[data-open="tab"][multiselected]')].map(tab =>
          ((tab.closest('[data-open="split"]')?.firstElementChild ?? tab) as HTMLElement).dataset["id"]!)))];
    }
    const shown = split ?? row;
    const rect = shown.getBoundingClientRect();
    const card = new Card(shown, ids.length, press.x - rect.left, press.y - rect.top, rect.width, rect.height);
    this.begin({
      phase: "inside", pointer: press.pointer, ids, lead, folder: label, split: split !== null, card, section: row.closest('[data-open="tab-list"]') ? "normal" : "pinned",
      title: ids.length > 1 ? `${ids.length} tabs` : label ? row.querySelector('[data-open="folder-name"]')!.textContent : row.getAttribute("aria-label")!,
      startX: press.x, x: event.clientX, y: event.clientY, grabY: press.y - rect.top,
    });
    // Capture sends the events of the whole screen here. The click that
    // follows is not a click on a tab.
    this.swallowClick = true;
    sidebar.setPointerCapture(event.pointerId);
    this.layer.append(card.outer);
    card.follow(event.clientX, event.clientY, this.bounds);
    this.aim();
  }

  private begin(start: Pick<Session, "phase" | "pointer" | "ids" | "lead" | "folder" | "split" | "title" | "section" | "startX" | "x" | "y" | "grabY" | "card">): void {
    const page = this.parts.page();
    this.finishLanding();
    this.session = {
      ...start, space: page.id, scroll: page.scroll, scrollTop: page.scroll.scrollTop, opened: new Set(), target: null, order: "", shown: Infinity,
      left: false, dropped: false,
    };
    this.parts.sidebar.setAttribute("dragging", start.phase);
    document.documentElement.toggleAttribute("dragging-tab", true);
    this.measure();
  }

  // --- System drag ----------------------------------------------------------

  private async leave(event: PointerEvent): Promise<void> {
    const session = this.session!;
    const { card } = session;
    this.setPhase("outside");
    this.stopDwell();
    this.retarget(null);
    session.card = null;
    card!.outer.remove();
    const end = await this.actions.dragOut!(session.ids, {
      x: event.clientX, y: event.clientY, grabX: card!.grabX, grabY: card!.grabY, width: card!.width, height: card!.height,
    });
    if (this.session !== session || session.phase === "dropping") {
      return;
    }
    if (end === "dropped" && !session.left) {
      session.dropped = true;
    } else if (end !== "moved") {
      this.cancel();
    } else {
      // The model shows the result, wherever the tabs went.
      this.finish();
    }
  }

  private setPhase(phase: Phase): void {
    this.session!.phase = phase;
    this.parts.sidebar.setAttribute("dragging", phase);
  }

  private onDragOver(event: DragEvent): void {
    const { types } = event.dataTransfer!;
    const tabs = types.includes(kTabDragType);
    if (!tabs && !["text/uri-list", "text/plain", "Files"].some(type => types.includes(type))) {
      return;
    }
    if (!this.session) {
      if (tabs) {
        this.ask(event);
        return;
      }
      this.greet({ ids: [], folder: false, split: false }, event.clientX, event.clientY);
    }
    const session = this.session!;
    if (session.phase !== "outside" && session.phase !== "guest") {
      return;
    }
    session.left = false;
    session.x = event.clientX;
    session.y = event.clientY;
    this.aim();
    event.preventDefault();
    event.dataTransfer!.dropEffect = !session.target ? "none" : session.ids.length ? "move" : "copy";
  }

  // Tabs of another window enter. The browser says which, and the page asks
  // once. Until it knows, it takes the drag, so that an early drop counts.
  private ask(event: DragEvent): void {
    const at = { x: event.clientX, y: event.clientY };
    if (this.entry) {
      Object.assign(this.entry, at);
    } else {
      this.entry = { ...at, dropped: false, refused: false };
      void this.learn(this.entry);
    }
    if (!this.entry.refused) {
      event.preventDefault();
      event.dataTransfer!.dropEffect = "move";
    }
  }

  private async learn(entry: Entry): Promise<void> {
    const offer = await this.actions.dragOffer?.();
    if (this.entry !== entry) {
      return;
    }
    if (offer || entry.dropped) {
      this.entry = null;
    } else {
      entry.refused = true;
    }
    if (offer) {
      this.greet(offer, entry.x, entry.y);
      if (entry.dropped) {
        void this.commit();
      }
    }
  }

  private greet(offer: DragOffer, x: number, y: number): void {
    this.begin({
      ...offer, lead: "", pointer: 0, phase: "guest", card: null, section: offer.folder ? "pinned" : "normal",
      title: offer.ids.length === 1 ? "Tab" : offer.ids.length ? `${offer.ids.length} tabs` : "Link",
      startX: x, x, y, grabY: 20,
    });
  }

  private onDragLeave(): void {
    this.entry = null;
    const { session } = this;
    if (session?.phase === "outside" && !session.dropped) {
      session.left = true;
      this.stopDwell();
      this.retarget(null);
    } else if (session?.phase === "outside" || session?.phase === "guest") {
      this.cancel();
    }
  }

  private onDrop(event: DragEvent): void {
    const { session } = this;
    if (session?.phase === "outside" || session?.phase === "guest") {
      event.preventDefault();
      void this.commit(event.dataTransfer!);
    } else if (this.entry) {
      event.preventDefault();
      this.entry.dropped = true;
    }
  }

  // --- Target ---------------------------------------------------------------

  // Reads the geometry: at the start, for a new page and for new rows. The
  // rows that stay glide to their new places. After the drop the gap stays at
  // its target.
  private measure(): void {
    const { session } = this;
    if (!session) {
      return;
    }
    const { sidebar, pager, switcher } = this.parts;
    this.icons = ([...switcher.children] as HTMLElement[]).map(button => ({ rect: button.getBoundingClientRect(), button }));
    if (pager.hasAttribute("moving")) {
      this.measured = "";
      return;
    }
    const page = this.parts.page();
    const again = this.measured === page.id;
    // The lifted row takes the color of the Space that it is over.
    this.layer.toggleAttribute("space-theme", page.space.hasAttribute("space-theme"));
    this.layer.style.setProperty("--open-accent", page.space.style.getPropertyValue("--open-accent"));
    this.glide.run(again ? this.look() : [], this.moves, () => {
      this.glide.stop();
      const ids = new Set(session.ids);
      const open = this.tiles.isOpen;
      const { target } = session;
      this.clearInto();
      session.target = null;
      this.tiles.reset();
      this.list.reset();
      this.parts.layoutEssentials();
      this.bounds = sidebar.getBoundingClientRect();
      this.list.measure(page.scroll, page.id, { ids, folder: session.folder });
      this.tiles.bind(this.parts.essentials(), ids, Math.max(1, session.ids.length));
      this.readHeader();
      for (const row of sidebar.querySelectorAll("[dragged]")) {
        row.removeAttribute("dragged");
      }
      for (const row of this.rows(session.ids, [sidebar])) {
        row.setAttribute("dragged", "");
      }
      this.measured = page.id;
      this.shape = shapeOf(this.parts.model());
      if (open && !this.tiles.isOpen) {
        this.openTiles(true, false);
      }
      if (session.phase === "dropping") {
        this.retarget(target?.kind === "gap" || target?.kind === "folder" ? this.list.find(target.target) : target, false);
      } else {
        this.aim(false);
      }
    });
  }

  private readHeader(): void {
    const { top, height } = this.parts.page().header.getBoundingClientRect();
    this.essentialsEnd = top + height / 2;
  }

  private rows(ids: readonly string[], roots = [this.parts.essentials(), this.parts.page().scroll]): HTMLElement[] {
    return ids.flatMap(id => roots.flatMap(root => {
      const row = root.querySelector<HTMLElement>(`:is([data-open="tab"], [data-open="folder"])[data-id="${CSS.escape(id)}"]`);
      return row ? [row.closest<HTMLElement>('[data-open="split"]') ?? row] : [];
    }));
  }

  private get gapHeight(): number {
    return Math.min(Math.max(1, this.session!.ids.length), kMaxGapRows) * this.list.rowHeight;
  }

  private aim(animate = this.moves): void {
    const session = this.session!;
    if (session.phase === "dropping") {
      return;
    }
    const { x, y } = session;
    const icon = this.icons.find(({ rect }) => x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom + kLeave);
    if (icon) {
      this.aimAtIcon(icon.button);
      return;
    }
    const page = this.parts.page();
    const locked = this.parts.model().spaces.find(space => space.id === page.id)?.locked;
    if (!this.measured || locked) {
      this.watchEdge();
      this.retarget(null);
      return;
    }
    const essential = !session.folder && y < this.essentialsEnd;
    if (essential !== this.tiles.isOpen) {
      this.openTiles(essential, animate);
    }
    const target = essential ? this.tiles.nearest(x, y) : this.list.nearest(y - session.grabY);
    this.retarget(target, animate);
    if (!this.watchEdge()) {
      if (target?.kind === "folder") {
        this.wait(`folder:${target.target.folder}`, kFolderMs, () => {
          session.opened.add(target.target.folder!);
          this.actions.toggleFolder(target.target.folder!);
        });
      } else {
        this.stopDwell();
      }
    }
    this.watchScroll();
  }

  private openTiles(open: boolean, animate: boolean): void {
    const { header, scroll } = this.parts.page();
    this.glide.run(this.glide.look([header, scroll, ...this.tiles.visible()]), animate, () => {
      this.tiles.setOpen(open, this.parts.layoutEssentials);
      this.list.top = scroll.getBoundingClientRect().top;
      this.list.height = scroll.clientHeight;
      this.readHeader();
    });
  }

  private aimAtIcon(button: HTMLElement): void {
    const id = button.dataset["id"]!;
    const space = this.parts.model().spaces.find(entry => entry.id === id)!;
    if (space.locked || id === this.parts.page().id) {
      this.stopDwell();
      this.retarget(null);
      return;
    }
    this.wait(`space:${id}`, kIconMs, () => this.switchTo(id));
    const { section } = this.session!;
    this.retarget({ kind: "space", button, target: { section, space: id, folder: null, neighbor: null, before: false } });
  }

  private retarget(target: Target | null, animate = this.moves): void {
    const session = this.session!;
    const old = session.target;
    if (old === target || (old && target && old.kind === target.kind && old.kind !== "space" &&
        JSON.stringify(old.target) === JSON.stringify(target.target))) {
      return;
    }
    this.clearInto();
    session.target = target;
    if (target?.kind === "folder") {
      this.showInto(target, true);
    } else if (target?.kind === "space") {
      target.button.setAttribute("drop-target", "");
    } else if (target?.kind === "tile") {
      this.tiles.show(target);
    }
    if (this.measured) {
      this.list.show(target?.kind === "gap" || target?.kind === "folder" ? target : null, this.gapHeight, animate);
    }
    const { card } = session;
    if (card) {
      const tile = target?.kind === "tile" ? this.tiles.rectOf(target) : null;
      const row = target?.kind === "gap" ? this.list.rectOf(target) : null;
      if (tile) {
        card.resize(tile.width, tile.height, true);
      } else if (row) {
        card.resize(session.folder ? card.width : row.width, row.height, false);
      }
    }
  }

  private clearInto(): void {
    const { target } = this.session!;
    if (target?.kind === "folder") {
      this.showInto(target, false);
    } else if (target?.kind === "space") {
      target.button.removeAttribute("drop-target");
    }
  }

  private showInto({ folder }: Into, on: boolean): void {
    folder.toggleAttribute("drop-target", on);
    if (folder.hasAttribute("collapsed")) {
      folder.querySelector('[data-open="folder-icon"] > svg')!.setAttribute("state", on ? "open" : "close");
    }
  }

  // --- Holding still, and scrolling -----------------------------------------

  private wait(key: string, ms: number, run: () => void): void {
    const { y } = this.session!;
    if (this.dwell?.key === key && Math.abs(this.dwell.y - y) < 24) {
      return;
    }
    this.stopDwell();
    const timer = window.setTimeout(() => {
      this.dwell = null;
      run();
    }, ms);
    this.dwell = { key, timer, y };
  }

  private stopDwell(): void {
    clearTimeout(this.dwell?.timer);
    this.dwell = null;
    this.parts.sidebar.removeAttribute("drag-edge");
  }

  // Returns true while the pointer holds at a side edge that leads to a Space.
  private watchEdge(): boolean {
    const { x, startX } = this.session!;
    const { left, right } = this.bounds;
    const by = x < left + kEdge && startX - x >= kEdgeTravel ? -1 : x > right - kEdge && x - startX >= kEdgeTravel ? 1 : 0;
    if (!by) {
      return false;
    }
    const { spaces, activeSpaceId } = this.parts.model();
    let index = spaces.findIndex(space => space.id === activeSpaceId) + by;
    while (spaces[index]?.locked) {
      index += by;
    }
    const next = spaces[index];
    if (!next) {
      return false;
    }
    this.wait(`edge:${by}:${activeSpaceId}`, kEdgeMs, () => this.switchTo(next.id));
    this.parts.sidebar.setAttribute("drag-edge", by < 0 ? "start" : "end");
    return true;
  }

  private switchTo(id: string): void {
    this.parts.sidebar.removeAttribute("drag-edge");
    this.retarget(null);
    this.measured = "";
    this.actions.switchSpace(id);
  }

  private watchScroll(): void {
    if (!this.scrolling && this.scrollSpeed()) {
      let last = performance.now();
      const step = (now: number): void => {
        const speed = this.aiming && this.measured ? this.scrollSpeed() : 0;
        const { scroll } = this.list;
        if (!speed || !scroll) {
          this.scrolling = 0;
          return;
        }
        const from = this.list.scrollTop;
        scroll.scrollTop = from + speed * Math.min(now - last, 50) / 1000;
        last = now;
        this.list.scrollTop = scroll.scrollTop;
        this.scrolling = requestAnimationFrame(step);
        if (this.list.scrollTop !== from) {
          this.aim();
        }
      };
      this.scrolling = requestAnimationFrame(step);
    }
  }

  // Pixels per second at this pointer position.
  private scrollSpeed(): number {
    const { y, target } = this.session!;
    if (target?.kind === "tile" || target?.kind === "space") {
      return 0;
    }
    const { top, height } = this.list;
    const ramp = (inside: number): number => Math.min(1, Math.max(0, 1 - inside / kScrollZone)) ** 2;
    return kScrollSpeed * (ramp(top + height - y) - ramp(y - top));
  }

  // --- The end --------------------------------------------------------------

  private async commit(data?: DataTransfer): Promise<void> {
    const session = this.session!;
    const { target } = session;
    this.stopDwell();
    this.press = null;
    if (!target || ("home" in target && target.home && (this.parts.page().id === session.space || target.kind === "tile"))) {
      this.goBack(false);
      return;
    }
    session.order = orderOf(this.parts.model());
    this.setPhase("dropping");
    this.closeOpened(target.target.folder);
    const { error, shown } = session.ids.length || !data
      ? await this.actions.moveItems(session.ids, target.target)
      : await this.actions.openDropped(target.target, data);
    if (this.session !== session) {
      return;
    }
    if (error) {
      console.info(`Move refused: ${error}`);
      this.say(`${session.title} cannot move there`);
      this.goBack(true);
    } else if (this.parts.model().serial >= shown) {
      this.arrive();
    } else {
      session.shown = shown;
    }
  }

  private arrive(seen = this.look()): void {
    const session = this.session!;
    const page = this.parts.page().id;
    this.say(`${session.title} moved`);
    this.end(page === (session.target!.target.space ?? page), () => {}, seen);
  }

  // Moves the selected tabs one place among their siblings, for the keyboard.
  step(down: boolean, id?: string): Promise<void> {
    return this.steps = this.steps.then(() => this.session ? undefined : this.runStep(down, id));
  }

  private async runStep(down: boolean, id?: string): Promise<void> {
    const { essentials, pinned, tabs, activeSpaceId, spaces } = this.parts.model();
    if (spaces.find(space => space.id === activeSpaceId)?.locked) {
      return;
    }
    const lists: Array<{ section: MoveTarget["section"]; folder: string | null; name: string; items: readonly Item[] }> = [
      { section: "essential", folder: null, name: "Essentials", items: essentials },
      { section: "normal", folder: null, name: "Tabs", items: tabs },
    ];
    const collect = (items: readonly Item[], folder: string | null, name: string): void => {
      lists.push({ section: "pinned", folder, name, items });
      for (const item of items) {
        if (item.kind === "folder") {
          collect(item.items, item.id, item.name);
        }
      }
    };
    collect(pinned, null, "Pinned");
    const wanted = (item: Item): boolean => id ? item.id === id : item.kind === "tab" && item.active;
    const list = lists.find(({ items }) => items.some(wanted));
    if (!list) {
      return;
    }
    // The panes of a split are one item.
    const units: Item[][] = [];
    for (const item of list.items) {
      const last = units.at(-1)?.[0];
      if (item.kind === "tab" && item.splitId && last?.kind === "tab" && last.splitId === item.splitId) {
        units.at(-1)!.push(item);
      } else {
        units.push([item]);
      }
    }
    const lead = units.findIndex(unit => unit.some(wanted));
    const many = units[lead]!.some(item => item.kind === "tab" && item.multiselected);
    const moving = units.filter((unit, index) => index === lead ||
      (many && unit.some(item => item.kind === "tab" && item.multiselected)));
    const rest = units.filter(unit => !moving.includes(unit));
    const edge = units.indexOf(down ? moving.at(-1)! : moving[0]!);
    const next = units[edge + (down ? 1 : -1)];
    const item = units[lead]![0]!;
    const title = moving.length > 1 ? `${moving.length} tabs` : item.kind === "tab" ? item.title : item.name;
    if (!next) {
      this.say(`${title} is ${down ? "last" : "first"} in ${list.name}`);
      return;
    }
    const position = rest.indexOf(next) + (down ? 2 : 1);
    const order = orderOf(this.parts.model());
    this.stepped = { id: item.id, at: performance.now() };
    const { error, shown } = await this.actions.moveItems(moving.map(unit => unit[0]!.id), {
      section: list.section, space: list.section === "essential" ? null : activeSpaceId, folder: list.folder, neighbor: next[0]!.id, before: !down,
    });
    this.say(error ? `${title} cannot move` : `${title}, ${position} of ${units.length} in ${list.name}`);
    // The next step starts from the new order.
    while (!error && orderOf(this.parts.model()) === order && this.parts.model().serial < shown) {
      await new Promise<void>(resolve => this.rendered = resolve);
    }
  }

  private onKey(event: KeyboardEvent): void {
    const up = event.key === "ArrowUp" || event.key === "PageUp";
    if (!up && event.key !== "ArrowDown" && event.key !== "PageDown") {
      return;
    }
    const accel = navigator.platform.includes("Mac") ? event.metaKey && !event.ctrlKey : event.ctrlKey && !event.metaKey;
    const row = (event.target as Element).closest?.<HTMLElement>('[role="tab"], [data-open="folder-label"]');
    const focused = event.key.startsWith("Arrow") && accel && !event.shiftKey && !event.altKey && row;
    if (focused) {
      event.preventDefault();
      event.stopImmediatePropagation();
      void this.step(!up, (row.matches('[role="tab"]') ? row : row.parentElement!).dataset["id"]);
    } else if (event.key.startsWith("Page") && event.ctrlKey && event.shiftKey && !event.altKey && !event.metaKey) {
      event.preventDefault();
      void this.step(!up);
    }
  }

  private say(text: string): void {
    this.status.textContent = "";
    // A repeated text is a new message only when it is a change.
    requestAnimationFrame(() => this.status.textContent = text);
  }

  // Escape: everything as it was.
  private cancel(): void {
    this.goBack(true);
  }

  // The rows go back. `undo` also restores the scroll position.
  private goBack(undo: boolean): void {
    const session = this.session!;
    this.stopDwell();
    this.closeOpened(null);
    const home = this.parts.page().id === session.space && !this.parts.pager.hasAttribute("moving");
    if (this.parts.model().activeSpaceId !== session.space) {
      this.actions.switchSpace(session.space);
    }
    this.end(home, () => {
      if (undo) {
        session.scroll.scrollTop = session.scrollTop;
      }
    });
  }

  // Closes the folders that the drag opened, but not the ones around `target`.
  private closeOpened(target: string | null): void {
    const { opened } = this.session!;
    const folder = (id: string): Element | null => this.parts.sidebar.querySelector(`[data-open="folder"][data-id="${CSS.escape(id)}"]`);
    const kept = target === null ? null : folder(target);
    const close = [...opened].filter(id => !kept || !folder(id)?.contains(kept));
    opened.clear();
    close.forEach(id => this.actions.toggleFolder(id));
  }

  // The rows glide to their places in the page as it is after `change`.
  private end(home: boolean, change: () => void, seen = this.look()): void {
    const session = this.session!;
    const { card, target } = session;
    const icon = target?.kind === "space" ? target.button : null;
    const from = card?.rect;
    const hidden = new Set(this.rows(session.ids));
    this.glide.run(seen.filter(([row]) => !hidden.has(row)), this.moves, () => {
      this.release();
      change();
    });
    const rows = home ? this.rows(session.ids) : [];
    if (!card || !from) {
      if (this.moves && session.phase !== "guest") {
        rows.forEach(row => row.animate([{ opacity: 0 }, { opacity: 1 }], kMotion));
      }
      return;
    }
    const [lead] = home ? this.rows([session.lead]) : [];
    const label = lead?.dataset["open"] === "folder" ? lead.firstElementChild! : lead;
    const box = this.parts.page().scroll.getBoundingClientRect();
    let to = label?.getBoundingClientRect() ?? null;
    if (to && lead && !lead.hasAttribute("essential") && (to.bottom < box.top || to.top > box.bottom)) {
      to = null;
    }
    if (to) {
      card.resize(to.width, to.height, lead!.hasAttribute("essential"));
    }
    const landing = this.landing = to ? [lead!] : [];
    lead?.toggleAttribute("dragged", to !== null);
    // The other tabs come out from under the card.
    if (this.moves) {
      for (const row of rows.filter(row => row !== lead)) {
        row.animate([{ translate: `0 ${from.top - row.getBoundingClientRect().top}px`, opacity: 0 }, { translate: "0 0", opacity: 1 }], kMotion);
      }
    }
    void card.land(to, lead ? null : icon).then(() => {
      if (this.landing === landing) {
        this.finishLanding();
      }
    });
  }

  private finishLanding(): void {
    for (const row of this.landing) {
      row.removeAttribute("dragged");
    }
    this.landing = [];
    this.layer.replaceChildren();
  }

  private finish(): void {
    this.end(true, () => {});
  }

  // Drops the drag state and its styles. The card stays.
  private release(): void {
    const { sidebar } = this.parts;
    this.clearInto();
    this.stopDwell();
    this.session = null;
    this.measured = "";
    this.list.reset();
    this.tiles.reset();
    this.parts.layoutEssentials();
    for (const row of sidebar.querySelectorAll("[dragged]")) {
      row.removeAttribute("dragged");
    }
    sidebar.removeAttribute("dragging");
    document.documentElement.toggleAttribute("dragging-tab", false);
  }

  // --- Model ----------------------------------------------------------------

  // The parts in sight that a change can move.
  private look(): ReturnType<Glide["look"]> {
    return this.glide.look(this.measured ? [this.parts.page().header, ...this.list.visible(), ...this.tiles.visible()] : []);
  }

  // A dragged tab can close in the middle of a drag.
  private lives(ids: readonly string[]): boolean {
    const order = orderOf(this.parts.model());
    return ids.every(id => order.includes(JSON.stringify(id)));
  }

  // Runs a render of the sidebar, with motion for what the drag changed.
  render(draw: () => void): void {
    const { session } = this;
    if (session?.phase === "dropping") {
      // The gap becomes the rows in this frame.
      const seen = this.look();
      draw();
      this.tiles.restore();
      const model = this.parts.model();
      if (orderOf(model) !== session.order || model.serial >= session.shown) {
        this.arrive(seen);
      } else if (this.shape !== shapeOf(model)) {
        this.measure();
      }
    } else if (session) {
      draw();
      this.tiles.restore();
      if (session.phase !== "guest" && !this.lives(session.ids)) {
        this.cancel();
      } else if (this.shape !== shapeOf(this.parts.model())) {
        this.measure();
      }
    } else if (this.stepped && performance.now() - this.stepped.at < 1000) {
      const { scroll } = this.parts.page();
      const { top, bottom } = scroll.getBoundingClientRect();
      const rows = [...this.parts.essentials().children, ...scroll.querySelectorAll('[data-open="tab"], [data-open="folder-label"]')] as HTMLElement[];
      const seen = this.glide.look(rows).filter(([row, box]) =>
        row.hasAttribute("essential") || (box.bottom > top && box.top < bottom));
      const focused = document.activeElement as HTMLElement;
      this.glide.run(seen, this.moves, () => {
        draw();
        // A row that moved in the document lost the focus.
        if (focused.isConnected) {
          focused.focus({ preventScroll: true });
        }
        this.rows([this.stepped!.id])[0]?.scrollIntoView({ block: "nearest" });
      });
    } else {
      draw();
    }
    this.rendered();
  }
}

// Every ID in its place.
function orderOf(model: SidebarModel): string {
  const ids = (items: readonly Item[]): unknown[] =>
    items.map(item => item.kind === "tab" ? item.id : [item.id, ids(item.items)]);
  return JSON.stringify([ids(model.essentials), [...model.otherEssentials ?? []].map(([key, tabs]) => [key, ids(tabs)]), ids(model.pinned), ids(model.tabs), model.activeSpaceId,
    model.pages?.map(page => [page.id, ids(page.pinned), ids(page.tabs)])]);
}

// All that decides where the rows are.
function shapeOf(model: SidebarModel): string {
  const folders = (items: readonly Item[]): unknown[] =>
    items.flatMap(item => item.kind === "folder" ? [[item.collapsed, item.revealed, folders(item.items)]] : []);
  return JSON.stringify([orderOf(model), folders(model.pinned), model.spaces.map(space => [space.locked, space.agent?.paused]), model.media?.cards.length]);
}
