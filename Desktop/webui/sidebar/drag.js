// Open Desktop sidebar: dragging tabs, splits, folders and Essentials
// (docs/desktop/spec/tab-drag.md).
//
// Inside the sidebar the drag is pointer events: the row follows the pointer in
// the same frame. When the pointer leaves the sidebar, the browser takes over
// with a system drag, which comes back here as drag events. Both feed one hit
// test. A drop is one moveItems() call. The rows keep their gap until the model
// with the new order arrives.
import { Glide, kMotion, ListLayout, TileLayout } from "./drag-layout.js";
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
const reducedMotion = matchMedia("(prefers-reduced-motion: reduce)");
function el(name) {
    const element = document.createElement("div");
    element.dataset["open"] = name;
    return element;
}
// The dragged row under the pointer. `outer` follows the pointer; the box in
// it changes its size and offset with a transition.
class Card {
    grabX;
    grabY;
    width;
    height;
    outer = el("drag-card");
    box = el("drag-card-box");
    tab;
    split;
    constructor(row, count, grabX, grabY, width, height) {
        this.grabX = grabX;
        this.grabY = grabY;
        this.width = width;
        this.height = height;
        const copy = row.cloneNode(true);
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
    resize(width, height, essential) {
        const child = this.box.firstElementChild;
        if (this.tab || this.split) {
            child.toggleAttribute("essential", essential);
        }
        if (this.split) {
            for (const pane of child.querySelectorAll('[data-open="tab"]')) {
                pane.toggleAttribute("essential", essential);
            }
        }
        this.box.style.width = `${width}px`;
        this.box.style.height = `${height}px`;
    }
    follow(x, y, bounds) {
        // Clamp only the picture. Percentages follow its animated size between
        // a tile and a row. Leave room for the scale and the stack badge.
        const inset = 8;
        this.box.style.maxWidth = `${bounds.width - 2 * inset}px`;
        const dx = `clamp(${bounds.left + inset}px, ${x}px - ${100 * this.grabX / this.width}%, ${bounds.right - inset}px - 100%)`;
        const dy = `clamp(${bounds.top + inset}px, ${y}px - ${100 * this.grabY / this.height}%, ${bounds.bottom - inset}px - 100%)`;
        this.outer.style.translate = `${dx} ${dy}`;
    }
    get rect() {
        return this.box.getBoundingClientRect();
    }
    // Moves the card onto `rect` and removes it.
    async land(rect, icon) {
        const from = this.rect;
        this.box.toggleAttribute("landing", true);
        if (!reducedMotion.matches) {
            const end = icon?.getBoundingClientRect();
            const frames = rect ? [{}, { translate: `${rect.left - from.left}px ${rect.top - from.top}px` }]
                : end ? [{}, { translate: `${end.left + end.width / 2 - from.left - from.width / 2}px ${end.top + end.height / 2 - from.top - from.height / 2}px`, scale: 0.2, opacity: 0 }]
                    : [{}, { opacity: 0 }];
            await this.outer.animate(frames, { ...kMotion, composite: rect || end ? "add" : "replace", fill: "forwards" }).finished.catch(() => { });
        }
        this.outer.remove();
    }
}
export class TabDrag {
    parts;
    actions;
    layer = el("drag-layer");
    status = el("drag-status");
    list;
    tiles = new TileLayout();
    glide = new Glide();
    press = null;
    session = null;
    // The Space whose rows are measured, and the shape that they had.
    measured = "";
    shape = "";
    bounds = new DOMRect();
    // Above this line a tab goes to the Essentials.
    essentialsEnd = 0;
    icons = [];
    dwell = null;
    scrolling = 0;
    swallowClick = false;
    landing = [];
    // Moves by keyboard run one after the other. The last one, for its motion.
    steps = Promise.resolve();
    stepped = null;
    rendered = () => { };
    // Tabs from another window are over the sidebar, and the browser says which.
    entry = null;
    constructor(parts, actions) {
        this.parts = parts;
        this.actions = actions;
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
            }
            else {
                this.onKey(event);
            }
        }, true);
        pager.addEventListener("space-pager-settled", () => this.measure());
        pager.addEventListener("scroll", event => {
            if (event.target === this.list.scroll && this.aiming) {
                this.list.scrollTop = this.list.scroll.scrollTop;
                this.aim();
            }
        }, { capture: true, passive: true });
        for (const type of ["dragenter", "dragover"]) {
            sidebar.addEventListener(type, event => this.onDragOver(event));
        }
        sidebar.addEventListener("dragleave", event => {
            if (!sidebar.contains(event.relatedTarget)) {
                this.onDragLeave();
            }
        });
        sidebar.addEventListener("drop", event => this.onDrop(event));
    }
    get active() {
        return this.session !== null;
    }
    get aiming() {
        return this.session !== null && this.session.phase !== "dropping";
    }
    get moves() {
        return !reducedMotion.matches;
    }
    // --- Pointer --------------------------------------------------------------
    onDown(event) {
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
        const target = event.target;
        const row = target.closest('[data-open="tab"], [data-open="folder-label"]') ??
            target.closest('[data-open="split"]')?.querySelector('[data-open="tab"]') ?? null;
        this.press = row && !target.closest("button, input, [inert]") ? { row, pointer: event.pointerId, x: event.clientX, y: event.clientY } : null;
    }
    onMove(event) {
        const { press } = this;
        if (event.pointerId !== (press ?? this.session)?.pointer) {
            return;
        }
        if (press) {
            if (!event.buttons || !press.row.isConnected) {
                this.press = null;
            }
            else if (Math.hypot(event.clientX - press.x, event.clientY - press.y) > kSlop) {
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
        session.card.follow(session.x, session.y, this.bounds);
        if (this.actions.dragOut && this.isOut(event)) {
            void this.leave(event);
        }
        else {
            this.aim();
        }
    }
    // Past a side edge, or above or below the window. The toolbar over the
    // sidebar is not a target, so the drag stays here.
    isOut(event) {
        const past = Math.max(this.bounds.left - event.clientX, event.clientX - this.bounds.right, window.screenY - event.screenY, event.screenY - window.screenY - window.outerHeight);
        return past > kLeave;
    }
    onUp(event) {
        if (event.pointerId === this.press?.pointer) {
            this.press = null;
        }
        else if (this.session?.phase === "inside" && event.pointerId === this.session.pointer) {
            void this.commit();
        }
    }
    onLost(event) {
        if (event.pointerId === this.press?.pointer) {
            this.press = null;
        }
        else if (this.session?.phase === "inside" && event.pointerId === this.session.pointer) {
            this.cancel();
        }
    }
    start(event, press) {
        const { sidebar } = this.parts;
        const { row } = press;
        // Ends the press effect, which scales the row.
        sidebar.setAttribute("dragging", "inside");
        const label = row.dataset["open"] === "folder-label";
        const item = label ? row.parentElement : row;
        const split = row.closest('[data-open="split"]');
        const page = this.parts.page();
        const lead = (split?.firstElementChild ?? item).dataset["id"];
        let ids = [lead];
        if (row.hasAttribute("multiselected")) {
            ids = [...new Set([this.parts.essentials(), page.scroll].flatMap(root => [...root.querySelectorAll('[data-open="tab"][multiselected]')].map(tab => (tab.closest('[data-open="split"]')?.firstElementChild ?? tab).dataset["id"])))];
        }
        const shown = split ?? row;
        const rect = shown.getBoundingClientRect();
        const card = new Card(shown, ids.length, press.x - rect.left, press.y - rect.top, rect.width, rect.height);
        this.begin({
            phase: "inside", pointer: press.pointer, ids, lead, folder: label, split: split !== null, card, section: row.closest('[data-open="tab-list"]') ? "normal" : "pinned",
            title: ids.length > 1 ? `${ids.length} tabs` : label ? row.querySelector('[data-open="folder-name"]').textContent : row.getAttribute("aria-label"),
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
    begin(start) {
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
    async leave(event) {
        const session = this.session;
        const { card } = session;
        this.setPhase("outside");
        this.stopDwell();
        this.retarget(null);
        session.card = null;
        card.outer.remove();
        const end = await this.actions.dragOut(session.ids, {
            x: event.clientX, y: event.clientY, grabX: card.grabX, grabY: card.grabY, width: card.width, height: card.height,
        });
        if (this.session !== session || session.phase === "dropping") {
            return;
        }
        if (end === "dropped" && !session.left) {
            session.dropped = true;
        }
        else if (end !== "moved") {
            this.cancel();
        }
        else {
            // The model shows the result, wherever the tabs went.
            this.finish();
        }
    }
    setPhase(phase) {
        this.session.phase = phase;
        this.parts.sidebar.setAttribute("dragging", phase);
    }
    onDragOver(event) {
        const { types } = event.dataTransfer;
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
        const session = this.session;
        if (session.phase !== "outside" && session.phase !== "guest") {
            return;
        }
        session.left = false;
        session.x = event.clientX;
        session.y = event.clientY;
        this.aim();
        event.preventDefault();
        event.dataTransfer.dropEffect = !session.target ? "none" : session.ids.length ? "move" : "copy";
    }
    // Tabs of another window enter. The browser says which, and the page asks
    // once. Until it knows, it takes the drag, so that an early drop counts.
    ask(event) {
        const at = { x: event.clientX, y: event.clientY };
        if (this.entry) {
            Object.assign(this.entry, at);
        }
        else {
            this.entry = { ...at, dropped: false, refused: false };
            void this.learn(this.entry);
        }
        if (!this.entry.refused) {
            event.preventDefault();
            event.dataTransfer.dropEffect = "move";
        }
    }
    async learn(entry) {
        const offer = await this.actions.dragOffer?.();
        if (this.entry !== entry) {
            return;
        }
        if (offer || entry.dropped) {
            this.entry = null;
        }
        else {
            entry.refused = true;
        }
        if (offer) {
            this.greet(offer, entry.x, entry.y);
            if (entry.dropped) {
                void this.commit();
            }
        }
    }
    greet(offer, x, y) {
        this.begin({
            ...offer, lead: "", pointer: 0, phase: "guest", card: null, section: offer.folder ? "pinned" : "normal",
            title: offer.ids.length === 1 ? "Tab" : offer.ids.length ? `${offer.ids.length} tabs` : "Link",
            startX: x, x, y, grabY: 20,
        });
    }
    onDragLeave() {
        this.entry = null;
        const { session } = this;
        if (session?.phase === "outside" && !session.dropped) {
            session.left = true;
            this.stopDwell();
            this.retarget(null);
        }
        else if (session?.phase === "outside" || session?.phase === "guest") {
            this.cancel();
        }
    }
    onDrop(event) {
        const { session } = this;
        if (session?.phase === "outside" || session?.phase === "guest") {
            event.preventDefault();
            void this.commit(event.dataTransfer);
        }
        else if (this.entry) {
            event.preventDefault();
            this.entry.dropped = true;
        }
    }
    // --- Target ---------------------------------------------------------------
    // Reads the geometry: at the start, for a new page and for new rows. The
    // rows that stay glide to their new places. After the drop the gap stays at
    // its target.
    measure() {
        const { session } = this;
        if (!session) {
            return;
        }
        const { sidebar, pager, switcher } = this.parts;
        this.icons = [...switcher.children].map(button => ({ rect: button.getBoundingClientRect(), button }));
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
            }
            else {
                this.aim(false);
            }
        });
    }
    readHeader() {
        const { top, height } = this.parts.page().header.getBoundingClientRect();
        this.essentialsEnd = top + height / 2;
    }
    rows(ids, roots = [this.parts.essentials(), this.parts.page().scroll]) {
        return ids.flatMap(id => roots.flatMap(root => {
            const row = root.querySelector(`:is([data-open="tab"], [data-open="folder"])[data-id="${CSS.escape(id)}"]`);
            return row ? [row.closest('[data-open="split"]') ?? row] : [];
        }));
    }
    get gapHeight() {
        return Math.min(Math.max(1, this.session.ids.length), kMaxGapRows) * this.list.rowHeight;
    }
    aim(animate = this.moves) {
        const session = this.session;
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
                    session.opened.add(target.target.folder);
                    this.actions.toggleFolder(target.target.folder);
                });
            }
            else {
                this.stopDwell();
            }
        }
        this.watchScroll();
    }
    openTiles(open, animate) {
        const { header, scroll } = this.parts.page();
        this.glide.run(this.glide.look([header, scroll, ...this.tiles.visible()]), animate, () => {
            this.tiles.setOpen(open, this.parts.layoutEssentials);
            this.list.top = scroll.getBoundingClientRect().top;
            this.list.height = scroll.clientHeight;
            this.readHeader();
        });
    }
    aimAtIcon(button) {
        const id = button.dataset["id"];
        const space = this.parts.model().spaces.find(entry => entry.id === id);
        if (space.locked || id === this.parts.page().id) {
            this.stopDwell();
            this.retarget(null);
            return;
        }
        this.wait(`space:${id}`, kIconMs, () => this.switchTo(id));
        const { section } = this.session;
        this.retarget({ kind: "space", button, target: { section, space: id, folder: null, neighbor: null, before: false } });
    }
    retarget(target, animate = this.moves) {
        const session = this.session;
        const old = session.target;
        if (old === target || (old && target && old.kind === target.kind && old.kind !== "space" &&
            JSON.stringify(old.target) === JSON.stringify(target.target))) {
            return;
        }
        this.clearInto();
        session.target = target;
        if (target?.kind === "folder") {
            this.showInto(target, true);
        }
        else if (target?.kind === "space") {
            target.button.setAttribute("drop-target", "");
        }
        else if (target?.kind === "tile") {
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
            }
            else if (row) {
                card.resize(session.folder ? card.width : row.width, row.height, false);
            }
        }
    }
    clearInto() {
        const { target } = this.session;
        if (target?.kind === "folder") {
            this.showInto(target, false);
        }
        else if (target?.kind === "space") {
            target.button.removeAttribute("drop-target");
        }
    }
    showInto({ folder }, on) {
        folder.toggleAttribute("drop-target", on);
        if (folder.hasAttribute("collapsed")) {
            folder.querySelector('[data-open="folder-icon"] > svg').setAttribute("state", on ? "open" : "close");
        }
    }
    // --- Holding still, and scrolling -----------------------------------------
    wait(key, ms, run) {
        const { y } = this.session;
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
    stopDwell() {
        clearTimeout(this.dwell?.timer);
        this.dwell = null;
        this.parts.sidebar.removeAttribute("drag-edge");
    }
    // Returns true while the pointer holds at a side edge that leads to a Space.
    watchEdge() {
        const { x, startX } = this.session;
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
    switchTo(id) {
        this.parts.sidebar.removeAttribute("drag-edge");
        this.retarget(null);
        this.measured = "";
        this.actions.switchSpace(id);
    }
    watchScroll() {
        if (!this.scrolling && this.scrollSpeed()) {
            let last = performance.now();
            const step = (now) => {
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
    scrollSpeed() {
        const { y, target } = this.session;
        if (target?.kind === "tile" || target?.kind === "space") {
            return 0;
        }
        const { top, height } = this.list;
        const ramp = (inside) => Math.min(1, Math.max(0, 1 - inside / kScrollZone)) ** 2;
        return kScrollSpeed * (ramp(top + height - y) - ramp(y - top));
    }
    // --- The end --------------------------------------------------------------
    async commit(data) {
        const session = this.session;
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
        }
        else if (this.parts.model().serial >= shown) {
            this.arrive();
        }
        else {
            session.shown = shown;
        }
    }
    arrive(seen = this.look()) {
        const session = this.session;
        const page = this.parts.page().id;
        this.say(`${session.title} moved`);
        this.end(page === (session.target.target.space ?? page), () => { }, seen);
    }
    // Moves the selected tabs one place among their siblings, for the keyboard.
    step(down, id) {
        return this.steps = this.steps.then(() => this.session ? undefined : this.runStep(down, id));
    }
    async runStep(down, id) {
        const { essentials, pinned, tabs, activeSpaceId, spaces } = this.parts.model();
        if (spaces.find(space => space.id === activeSpaceId)?.locked) {
            return;
        }
        const lists = [
            { section: "essential", folder: null, name: "Essentials", items: essentials },
            { section: "normal", folder: null, name: "Tabs", items: tabs },
        ];
        const collect = (items, folder, name) => {
            lists.push({ section: "pinned", folder, name, items });
            for (const item of items) {
                if (item.kind === "folder") {
                    collect(item.items, item.id, item.name);
                }
            }
        };
        collect(pinned, null, "Pinned");
        const wanted = (item) => id ? item.id === id : item.kind === "tab" && item.active;
        const list = lists.find(({ items }) => items.some(wanted));
        if (!list) {
            return;
        }
        // The panes of a split are one item.
        const units = [];
        for (const item of list.items) {
            const last = units.at(-1)?.[0];
            if (item.kind === "tab" && item.splitId && last?.kind === "tab" && last.splitId === item.splitId) {
                units.at(-1).push(item);
            }
            else {
                units.push([item]);
            }
        }
        const lead = units.findIndex(unit => unit.some(wanted));
        const many = units[lead].some(item => item.kind === "tab" && item.multiselected);
        const moving = units.filter((unit, index) => index === lead ||
            (many && unit.some(item => item.kind === "tab" && item.multiselected)));
        const rest = units.filter(unit => !moving.includes(unit));
        const edge = units.indexOf(down ? moving.at(-1) : moving[0]);
        const next = units[edge + (down ? 1 : -1)];
        const item = units[lead][0];
        const title = moving.length > 1 ? `${moving.length} tabs` : item.kind === "tab" ? item.title : item.name;
        if (!next) {
            this.say(`${title} is ${down ? "last" : "first"} in ${list.name}`);
            return;
        }
        const position = rest.indexOf(next) + (down ? 2 : 1);
        const order = orderOf(this.parts.model());
        this.stepped = { id: item.id, at: performance.now() };
        const { error, shown } = await this.actions.moveItems(moving.map(unit => unit[0].id), {
            section: list.section, space: list.section === "essential" ? null : activeSpaceId, folder: list.folder, neighbor: next[0].id, before: !down,
        });
        this.say(error ? `${title} cannot move` : `${title}, ${position} of ${units.length} in ${list.name}`);
        // The next step starts from the new order.
        while (!error && orderOf(this.parts.model()) === order && this.parts.model().serial < shown) {
            await new Promise(resolve => this.rendered = resolve);
        }
    }
    onKey(event) {
        const up = event.key === "ArrowUp" || event.key === "PageUp";
        if (!up && event.key !== "ArrowDown" && event.key !== "PageDown") {
            return;
        }
        const accel = navigator.platform.includes("Mac") ? event.metaKey && !event.ctrlKey : event.ctrlKey && !event.metaKey;
        const row = event.target.closest?.('[role="tab"], [data-open="folder-label"]');
        const focused = event.key.startsWith("Arrow") && accel && !event.shiftKey && !event.altKey && row;
        if (focused) {
            event.preventDefault();
            event.stopImmediatePropagation();
            void this.step(!up, (row.matches('[role="tab"]') ? row : row.parentElement).dataset["id"]);
        }
        else if (event.key.startsWith("Page") && event.ctrlKey && event.shiftKey && !event.altKey && !event.metaKey) {
            event.preventDefault();
            void this.step(!up);
        }
    }
    say(text) {
        this.status.textContent = "";
        // A repeated text is a new message only when it is a change.
        requestAnimationFrame(() => this.status.textContent = text);
    }
    // Escape: everything as it was.
    cancel() {
        this.goBack(true);
    }
    // The rows go back. `undo` also restores the scroll position.
    goBack(undo) {
        const session = this.session;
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
    closeOpened(target) {
        const { opened } = this.session;
        const folder = (id) => this.parts.sidebar.querySelector(`[data-open="folder"][data-id="${CSS.escape(id)}"]`);
        const kept = target === null ? null : folder(target);
        const close = [...opened].filter(id => !kept || !folder(id)?.contains(kept));
        opened.clear();
        close.forEach(id => this.actions.toggleFolder(id));
    }
    // The rows glide to their places in the page as it is after `change`.
    end(home, change, seen = this.look()) {
        const session = this.session;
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
        const label = lead?.dataset["open"] === "folder" ? lead.firstElementChild : lead;
        const box = this.parts.page().scroll.getBoundingClientRect();
        let to = label?.getBoundingClientRect() ?? null;
        if (to && lead && !lead.hasAttribute("essential") && (to.bottom < box.top || to.top > box.bottom)) {
            to = null;
        }
        if (to) {
            card.resize(to.width, to.height, lead.hasAttribute("essential"));
        }
        const landing = this.landing = to ? [lead] : [];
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
    finishLanding() {
        for (const row of this.landing) {
            row.removeAttribute("dragged");
        }
        this.landing = [];
        this.layer.replaceChildren();
    }
    finish() {
        this.end(true, () => { });
    }
    // Drops the drag state and its styles. The card stays.
    release() {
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
    look() {
        return this.glide.look(this.measured ? [this.parts.page().header, ...this.list.visible(), ...this.tiles.visible()] : []);
    }
    // A dragged tab can close in the middle of a drag.
    lives(ids) {
        const order = orderOf(this.parts.model());
        return ids.every(id => order.includes(JSON.stringify(id)));
    }
    // Runs a render of the sidebar, with motion for what the drag changed.
    render(draw) {
        const { session } = this;
        if (session?.phase === "dropping") {
            // The gap becomes the rows in this frame.
            const seen = this.look();
            draw();
            this.tiles.restore();
            const model = this.parts.model();
            if (orderOf(model) !== session.order || model.serial >= session.shown) {
                this.arrive(seen);
            }
            else if (this.shape !== shapeOf(model)) {
                this.measure();
            }
        }
        else if (session) {
            draw();
            this.tiles.restore();
            if (session.phase !== "guest" && !this.lives(session.ids)) {
                this.cancel();
            }
            else if (this.shape !== shapeOf(this.parts.model())) {
                this.measure();
            }
        }
        else if (this.stepped && performance.now() - this.stepped.at < 1000) {
            const { scroll } = this.parts.page();
            const { top, bottom } = scroll.getBoundingClientRect();
            const rows = [...this.parts.essentials().children, ...scroll.querySelectorAll('[data-open="tab"], [data-open="folder-label"]')];
            const seen = this.glide.look(rows).filter(([row, box]) => row.hasAttribute("essential") || (box.bottom > top && box.top < bottom));
            const focused = document.activeElement;
            this.glide.run(seen, this.moves, () => {
                draw();
                // A row that moved in the document lost the focus.
                if (focused.isConnected) {
                    focused.focus({ preventScroll: true });
                }
                this.rows([this.stepped.id])[0]?.scrollIntoView({ block: "nearest" });
            });
        }
        else {
            draw();
        }
        this.rendered();
    }
}
// Every ID in its place.
function orderOf(model) {
    const ids = (items) => items.map(item => item.kind === "tab" ? item.id : [item.id, ids(item.items)]);
    return JSON.stringify([ids(model.essentials), [...model.otherEssentials ?? []].map(([key, tabs]) => [key, ids(tabs)]), ids(model.pinned), ids(model.tabs), model.activeSpaceId,
        model.pages?.map(page => [page.id, ids(page.pinned), ids(page.tabs)])]);
}
// All that decides where the rows are.
function shapeOf(model) {
    const folders = (items) => items.flatMap(item => item.kind === "folder" ? [[item.collapsed, item.revealed, folders(item.items)]] : []);
    return JSON.stringify([orderOf(model), folders(model.pinned), model.spaces.map(space => [space.locked, space.agent?.paused]), model.media?.cards.length]);
}
