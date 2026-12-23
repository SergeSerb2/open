// Open Desktop sidebar: where the rows are during a drag, and where a drop can
// go (docs/desktop/spec/tab-drag.md).
//
// The rows are measured once, then moved with `translate` only. The "closed"
// list is the list without the dragged rows. All drop positions are closed
// positions, so they do not depend on the gap that is open or on the motion
// under way.
const nameOf = (element) => element.dataset["open"] ?? "";
const idOf = (element) => element.dataset["id"] ?? "";
const tileId = (element) => nameOf(element) === "split" ? idOf(element.firstElementChild) : idOf(element);
const kMs = 180;
const kEase = "cubic-bezier(0.2, 0, 0, 1)";
export const kMotion = { duration: kMs, easing: kEase };
// Moves elements from where they are on screen to where a change puts them.
export class Glide {
    running = new Map();
    look(elements) {
        return [...elements].map(element => [element, element.getBoundingClientRect()]);
    }
    // Makes the change, then plays the motion from the old look. A new motion
    // starts at the current position of an old one.
    run(before, animate, change) {
        before.forEach(([element]) => this.running.get(element)?.cancel());
        change();
        if (!animate) {
            return;
        }
        const steps = before.filter(([element]) => element.isConnected)
            .map(([element, from]) => [element, from, element.getBoundingClientRect()]);
        for (const [element, from, to] of steps) {
            const resized = element.hasAttribute("essential") && Math.abs(from.width - to.width) > 0.5;
            if (!resized && Math.abs(from.left - to.left) < 0.5 && Math.abs(from.top - to.top) < 0.5) {
                continue;
            }
            // Adds to the shift that the row has.
            const animation = element.animate([
                { translate: `${from.left - to.left}px ${from.top - to.top}px` }, { translate: "0 0" },
            ], { ...kMotion, composite: "add" });
            this.running.set(element, animation);
            animation.finished.then(() => {
                if (this.running.get(element) === animation) {
                    this.running.delete(element);
                }
            }, () => { });
            if (resized) {
                element.animate([{ width: `${from.width}px` }, { width: `${to.width}px` }], kMotion);
            }
        }
    }
    // Before a measurement: motion must not count as a position.
    stop() {
        this.running.forEach(animation => animation.cancel());
        this.running.clear();
    }
}
export class ListLayout {
    slot;
    lines = [];
    anchors = [];
    moved = new Set();
    // The visible part of the list, in client coordinates, and its offset.
    top = 0;
    height = 0;
    scrollTop = 0;
    rowHeight = 40;
    left = 0;
    width = 0;
    // The scroll container of the measured page.
    scroll = null;
    constructor(slot) {
        this.slot = slot;
    }
    // Reads the position of every line. Costs one layout.
    measure(scroll, space, dragged) {
        this.reset();
        this.scroll = scroll;
        if (this.slot.parentElement !== scroll) {
            // First, so the rows are over it.
            scroll.prepend(this.slot);
        }
        const box = scroll.getBoundingClientRect();
        this.top = box.top;
        this.height = scroll.clientHeight;
        this.scrollTop = scroll.scrollTop;
        this.rowHeight = parseFloat(getComputedStyle(scroll).getPropertyValue("--open-tab-height")) +
            2 * parseFloat(getComputedStyle(scroll).getPropertyValue("--open-tab-margin"));
        const contentTop = box.top - this.scrollTop;
        const lane = this.slot.getBoundingClientRect();
        this.left = lane.left;
        this.width = lane.width;
        const lines = this.lines = [];
        const gaps = [];
        let removed = 0;
        let first = -1;
        let last = -1;
        // The list that holds the dragged rows, if they are one block in it.
        let source = null;
        let block = true;
        const add = (elements, list, isDragged = false) => {
            const rect = elements[0].getBoundingClientRect();
            const margin = nameOf(elements[0]) === "split" || nameOf(elements[0]) === "new-tab"
                ? parseFloat(getComputedStyle(elements[0]).marginTop) : 0;
            const line = {
                elements, top: rect.top - margin - contentTop, height: rect.height + 2 * margin,
                dragged: isDragged, removed, shift: 0,
            };
            if (isDragged) {
                block &&= source === null || (source === list && last === lines.length - 1);
                source ??= list;
                first = first < 0 ? lines.length : first;
                last = lines.length;
                removed += line.height;
            }
            lines.push(line);
        };
        const walk = (list, section, folder, depth, open) => {
            let neighbor = null;
            const gap = (y, before) => {
                if (!open || (dragged.folder && section !== "pinned")) {
                    return;
                }
                gaps.push({
                    kind: "gap", y, line: lines.length, depth, home: false,
                    target: { section, space, folder, neighbor: before ?? neighbor, before: before !== null },
                });
                owners.set(gaps.at(-1), list);
            };
            for (const child of list.children) {
                const kind = nameOf(child);
                const id = kind === "split" ? idOf(child.firstElementChild) : idOf(child);
                const isDragged = dragged.ids.has(id);
                if (!isDragged) {
                    gap(child.getBoundingClientRect().top - (kind === "split" ? parseFloat(getComputedStyle(child).marginTop) : 0) - contentTop - removed, id);
                }
                if (kind !== "folder" || isDragged || child.hasAttribute("collapsed")) {
                    add([child], list, isDragged);
                    if (kind === "folder" && !isDragged && open && !child.hasAttribute("live-folder")) {
                        folders.add(lines.length - 1);
                        closed.push({ line: lines.length - 1, element: child, target: { section, space, folder: id, neighbor: null, before: false } });
                    }
                }
                else {
                    const [label, reset, items] = [...child.children];
                    folders.add(lines.length);
                    add([label, reset], list);
                    inside.add(items);
                    walk(items, section, id, depth + 1, !child.hasAttribute("live-folder"));
                }
                if (!isDragged) {
                    neighbor = id;
                }
            }
            gap(list.getBoundingClientRect().bottom - contentTop - removed, null);
        };
        const owners = new Map();
        // Lines with a folder label, and the lists right under an open one.
        const folders = new Set();
        const inside = new Set();
        const closed = [];
        for (const part of scroll.querySelectorAll(':scope > * > :is([data-open="pinned-list"], [data-open="separator"], [data-open="new-tab"]:not([hidden]), [data-open="tab-list"])')) {
            switch (nameOf(part)) {
                case "pinned-list":
                    walk(part, "pinned", null, 0, true);
                    break;
                case "tab-list":
                    walk(part, "normal", null, 0, true);
                    break;
                default: add([part], scroll);
            }
        }
        // Gaps at one position share its zone, the innermost first. On a folder
        // label a drop goes into the folder: the gap over the label is higher, and
        // the first gap under the label of an open folder comes up to it.
        const h = this.rowHeight;
        this.anchors = closed.map(({ line, element, target }) => ({
            y: lines[line].top - lines[line].removed + 0.1 * h,
            place: { kind: "folder", folder: element, target },
        }));
        for (let i = 0; i < gaps.length;) {
            let end = i + 1;
            while (end < gaps.length && Math.abs(gaps[end].y - gaps[i].y) < 2) {
                end++;
            }
            for (let j = i; j < end; j++) {
                const gap = gaps[j];
                const list = owners.get(gap);
                const under = inside.delete(list);
                const label = !under && folders.has(gap.line);
                this.anchors.push({
                    y: gap.y + (label ? (j - end + 1) * 0.34 - 0.4 : (j - i - (end - i - 1) / 2) * 0.34 - (under ? 0.65 : 0)) * h,
                    place: { ...gap, home: block && list === source && gap.line >= first && gap.line <= last + 1 },
                });
            }
            i = end;
        }
        this.anchors.sort((a, b) => a.y - b.y);
    }
    // The drop position for a dragged row whose top edge is at `y` (client).
    nearest(y) {
        const at = y - this.top + this.scrollTop;
        let best = null;
        for (const anchor of this.anchors) {
            if (!best || Math.abs(anchor.y - at) < Math.abs(best.y - at)) {
                best = anchor;
            }
        }
        return best?.place ?? null;
    }
    // The place of a target after a new measurement.
    find(target) {
        const key = JSON.stringify(target);
        return this.anchors.find(({ place }) => JSON.stringify(place.target) === key)?.place ?? null;
    }
    // Closes the list, with a gap of `height` pixels at `place`.
    show(place, height, animate) {
        const gap = place?.kind === "gap" ? place : null;
        this.lines.forEach((line, index) => {
            if (!line.dragged) {
                this.shift(line, (gap && index >= gap.line ? height : 0) - line.removed, animate);
            }
        });
        this.slot.toggleAttribute("shown", gap !== null);
        if (gap) {
            this.slot.style.transitionDuration = animate && this.slot.style.translate ? "" : "0s";
            this.slot.style.height = `${height}px`;
            this.slot.style.setProperty("--open-drag-depth", String(gap.depth));
            this.slot.style.translate = `0 ${gap.y}px`;
        }
    }
    shift(line, shift, animate) {
        if (line.shift === shift) {
            return;
        }
        // A row that stays out of sight needs no animation, and no layer for it.
        const seen = (at) => at + line.height > this.scrollTop && at < this.scrollTop + this.height;
        const still = !animate || !(seen(line.top + line.shift) || seen(line.top + shift));
        line.shift = shift;
        for (const element of line.elements) {
            element.style.transition = still ? "none" : "";
            element.style.translate = shift ? `0 ${shift}px` : "";
            this.moved.add(element);
        }
    }
    // Where a gap is on screen.
    rectOf(gap) {
        return new DOMRect(this.left, this.top + gap.y - this.scrollTop, this.width, this.rowHeight);
    }
    // The rows that show motion: everything in sight.
    *visible() {
        for (const line of this.lines) {
            const at = line.top + line.shift;
            if (!line.dragged && at + line.height > this.scrollTop - this.rowHeight &&
                at < this.scrollTop + this.height + this.rowHeight) {
                yield line.elements[0];
            }
        }
    }
    // Drops all inline styles, without motion.
    reset() {
        for (const element of this.moved) {
            element.style.transition = "none";
            element.style.translate = "";
        }
        if (this.moved.size) {
            // The rows must be at rest before their transition is on again.
            void this.scroll?.offsetTop;
            for (const element of this.moved) {
                element.style.transition = "";
            }
        }
        this.moved.clear();
        this.lines = [];
        this.anchors = [];
        this.slot.removeAttribute("shown");
        this.slot.style.translate = "";
    }
}
// The Essentials grid. Its slots are the tiles in order; the dragged tiles, or
// stand-ins for tabs that come from elsewhere, hold the free ones.
export class TileLayout {
    group = null;
    tiles = [];
    holders = [];
    slots = [];
    own = false;
    first = 0;
    shifts = new Map();
    isOpen = false;
    // `count` tabs are dragged.
    bind(group, ids, count) {
        this.reset();
        this.group = group;
        const all = [...group.children];
        this.tiles = all.filter(tile => !ids.has(tileId(tile)));
        const dragged = all.filter(tile => ids.has(tileId(tile)));
        this.own = dragged.length > 0;
        this.first = this.own ? all.indexOf(dragged[0]) : -1;
        if (this.own && all.indexOf(dragged.at(-1)) - this.first !== dragged.length - 1) {
            this.first = -1;
        }
        this.holders = this.own ? dragged : Array.from({ length: count }, () => {
            const holder = document.createElement("div");
            holder.dataset["open"] = "drag-tile";
            return holder;
        });
        this.isOpen = this.own;
        this.readSlots();
    }
    readSlots() {
        this.slots = [...this.group.children].map(tile => tile.getBoundingClientRect());
    }
    // Makes or removes the room for the dragged tabs. `reflow` moves the page
    // below after the height of the grid changed.
    setOpen(open, reflow) {
        if (this.isOpen === open || !this.group) {
            return;
        }
        this.isOpen = open;
        this.clearShifts();
        for (const holder of this.holders) {
            if (this.own) {
                holder.style.display = open ? "" : "none";
            }
            else if (open) {
                this.group.append(holder);
            }
            else {
                holder.remove();
            }
        }
        reflow();
        this.readSlots();
    }
    // A render drops the stand-ins from the grid.
    restore() {
        if (this.isOpen && !this.own) {
            this.group.append(...this.holders);
        }
    }
    nearest(x, y) {
        let index = 0;
        let best = Infinity;
        this.slots.slice(0, this.tiles.length + 1).forEach((slot, at) => {
            const distance = Math.hypot(x - slot.left - slot.width / 2, y - slot.top - slot.height / 2);
            if (distance < best) {
                best = distance;
                index = at;
            }
        });
        const next = this.tiles[index];
        return {
            kind: "tile", index, home: index === this.first,
            target: {
                section: "essential", space: null, folder: null,
                neighbor: tileId(next ?? this.tiles.at(-1) ?? this.group) || null, before: next !== undefined,
            },
        };
    }
    show(tile) {
        const order = [...this.tiles];
        order.splice(tile.index, 0, ...this.holders);
        const layout = [...this.group.children];
        order.forEach((element, slot) => {
            const from = this.slots[layout.indexOf(element)];
            const to = this.slots[slot];
            const value = `${to.left - from.left}px ${to.top - from.top}px`;
            if (this.shifts.get(element) !== value) {
                this.shifts.set(element, value);
                element.style.translate = value;
            }
        });
    }
    rectOf(tile) {
        return this.slots[tile.index];
    }
    visible() {
        return this.tiles;
    }
    clearShifts() {
        for (const element of this.shifts.keys()) {
            element.style.transition = "none";
            element.style.translate = "";
        }
        if (this.shifts.size) {
            void this.group.offsetTop;
            for (const element of this.shifts.keys()) {
                element.style.transition = "";
            }
        }
        this.shifts.clear();
    }
    reset() {
        this.clearShifts();
        for (const holder of this.holders) {
            if (this.own) {
                holder.style.display = "";
            }
            else {
                holder.remove();
            }
        }
        this.tiles = [];
        this.holders = [];
        this.slots = [];
        this.isOpen = false;
        this.group = null;
    }
}
