// Open Desktop sidebar: the Space pager.
//
// The pages of all Spaces sit side by side in one horizontal scroll container
// with mandatory scroll snap, so the compositor does the finger tracking, the
// momentum and the snap. One empty page at each end gives the swipe room past
// the first and the last Space. Everything that follows the swipe (end
// resistance, theme colors, separate Essentials) is a scroll-driven animation
// on the same compositor.
//
// The active Space changes once, when the scroll ends on a page. A change
// from the browser moves the pager with a smooth scroll, which starts from
// wherever the pager is.
const kFadeMs = 200;
// Puts `nodes` as the children of `parent`, in order, and drops the rest.
// Nodes that already are in order stay in place, so they keep their scroll
// offset, focus and animations.
export function place(parent, nodes) {
    const keep = new Set(nodes);
    for (const child of [...parent.children]) {
        if (!keep.has(child)) {
            child.remove();
        }
    }
    let next = parent.firstElementChild;
    for (const node of nodes) {
        // `next` moved down the list: leave it until its turn comes.
        if (node !== next && next?.nextElementSibling === node) {
            next = node;
        }
        if (node === next) {
            next = next.nextElementSibling;
        }
        else {
            parent.insertBefore(node, next);
        }
    }
}
function box(name) {
    const element = document.createElement("div");
    element.dataset["open"] = name;
    return element;
}
// How far a page moves, in page widths, when the fingers pull it `x` page
// widths past the end.
function resist(x) {
    return 1 - 1 / (x * 0.55 + 1);
}
const reducedMotion = matchMedia("(prefers-reduced-motion: reduce)");
export class SpacePager {
    events;
    // The scroll container; `essentials` stays in place over the pages.
    element = box("space-pager");
    essentials = box("essentials-layer");
    // One opaque layer per Space, to go behind the whole sidebar.
    themes = box("space-themes");
    strip = box("space-strip");
    timeline = new ScrollTimeline({ source: this.element, axis: "x" });
    animations = [];
    pages = [];
    groups = new Map();
    structure = "";
    width = 0;
    // The Space the pager shows or moves to, and the one the browser reports.
    target = "";
    active = "";
    commits = 0;
    moving = false;
    // A smooth scroll that this class started is under way.
    sliding = false;
    fade = null;
    sent = "";
    constructor(events) {
        this.events = events;
        this.element.setAttribute("single", "");
        this.strip.append(this.essentials);
        this.element.append(this.strip);
        this.element.addEventListener("scroll", () => this.onScroll());
        this.element.addEventListener("scrollend", () => this.onScrollEnd());
        this.element.addEventListener("wheel", event => {
            this.stopSlide(event);
            this.lockDirection(event);
        }, { passive: false });
        new ResizeObserver(() => {
            if (this.element.clientWidth !== this.width) {
                this.width = this.element.clientWidth;
                this.jump();
            }
        }).observe(this.element);
        // A hidden page runs no scroll animation.
        document.addEventListener("visibilitychange", () => {
            if (document.hidden && this.moving) {
                this.jump();
            }
        });
        reducedMotion.addEventListener("change", () => this.animate());
    }
    // Shows `pages` in this order and moves to `active` if it changed.
    update(pages, groups, active) {
        this.active = active;
        const structure = JSON.stringify([pages.map(page => [page.id, page.essentials]), [...groups.keys()]]);
        if (structure !== this.structure) {
            const position = this.position();
            const from = this.pages[Math.floor(position)]?.id;
            this.structure = structure;
            this.pages = pages;
            this.element.toggleAttribute("single", pages.length <= 1);
            place(this.strip, [this.essentials, ...pages.map(page => page.element)]);
            place(this.essentials, [...groups.values()]);
            this.groups = groups;
            this.animate();
            const index = pages.findIndex(page => page.id === from);
            this.width = this.element.clientWidth;
            if (this.moving && index >= 0) {
                this.scrollTo(index + position % 1, "instant");
                this.follow(active);
            }
            else if (!this.target || !pages.some(page => page.id === this.target)) {
                this.target = active;
                this.jump();
            }
            else {
                this.scrollTo(this.indexOf(this.target), "instant");
            }
        }
        this.pages = pages;
        pages.forEach((page, index) => {
            const layer = this.themes.children[index];
            const theme = page.theme;
            if (!theme) {
                layer.style.backgroundColor = "";
                layer.style.backgroundImage = "";
                layer.style.removeProperty("--open-weave-opacity");
                return;
            }
            const [l0, l1, l2] = theme.light;
            const [d0, d1, d2] = theme.dark;
            const top = `light-dark(${l0}, ${d0})`;
            layer.style.backgroundColor = top;
            layer.style.backgroundImage = l0 === l1 && l1 === l2 && d0 === d1 && d1 === d2
                ? ""
                : `linear-gradient(180deg, ${top} 0%, light-dark(${l1}, ${d1}) 50%, light-dark(${l2}, ${d2}) 100%)`;
            layer.style.setProperty("--open-weave-opacity", String(theme.texture));
        });
        if (!this.commits && active !== this.target) {
            this.follow(active);
        }
    }
    // The page at the start edge: 0 for the first Space, a fraction during a
    // slide.
    position() {
        return this.pages.length < 2 || !this.width ? 0 : this.element.scrollLeft / this.width - 1;
    }
    indexOf(id) {
        return this.pages.findIndex(page => page.id === id);
    }
    // Blink can round a target to the pixel where the pager already rests. It
    // then sends no `scrollend`.
    restsAt(index) {
        return Math.abs(this.position() - index) * this.width <= 1;
    }
    scrollTo(index, behavior) {
        this.element.scrollTo({ left: this.pages.length < 2 ? 0 : (index + 1) * this.width, behavior });
    }
    jump() {
        const index = this.indexOf(this.target);
        if (this.width && index >= 0) {
            this.scrollTo(index, "instant");
            this.blend(index);
            this.setMoving(false);
        }
    }
    follow(id) {
        const from = this.target;
        this.target = id;
        if (!this.width || document.hidden || this.restsAt(this.indexOf(id))) {
            this.jump();
        }
        else if (reducedMotion.matches) {
            this.crossFade(from, id);
        }
        else {
            this.setMoving(true);
            this.sliding = true;
            this.scrollTo(this.indexOf(id), "smooth");
        }
    }
    // Reduced motion: the old and the new Space cross-fade in place.
    crossFade(from, to) {
        this.setMoving(true);
        const fade = document.startViewTransition(() => this.scrollTo(this.indexOf(to), "instant"));
        this.fade = fade;
        const step = (start, now) => {
            if (this.fade === fade && now - start < kFadeMs) {
                this.events.blend(from, to, Math.max(0, now - start) / kFadeMs);
                requestAnimationFrame(time => step(start, time));
            }
        };
        // `ready` rejects when a newer fade or a hidden page skips this one.
        fade.ready.then(() => step(performance.now(), performance.now()), () => { });
        fade.finished.then(() => {
            if (this.fade === fade) {
                this.fade = null;
                this.sent = "";
                this.jump();
            }
        });
    }
    // `by`: "fingers" for a swipe, which also ends the light of the open Space.
    setMoving(moving, by = "") {
        this.moving = moving;
        this.sliding &&= moving;
        if (moving) {
            this.element.setAttribute("moving", by);
        }
        else {
            this.element.removeAttribute("moving");
            this.element.dispatchEvent(new Event("space-pager-settled"));
        }
    }
    onScroll() {
        if (this.fade || !this.width) {
            return;
        }
        const position = this.position();
        if (!this.moving && Math.abs(position - this.indexOf(this.target)) * this.width > 0.5) {
            this.setMoving(true, "fingers");
        }
        this.blend(position);
    }
    onScrollEnd() {
        const index = Math.round(this.position());
        const page = this.pages[index];
        // A new input can end a slide between two pages; its own end follows.
        if (this.fade || !this.width || !page || !this.restsAt(index)) {
            return;
        }
        if (this.sliding && page.id !== this.target) {
            // The late end of the slide before this one.
            this.scrollTo(this.indexOf(this.target), "smooth");
            return;
        }
        this.blend(index);
        if (page.id !== this.target) {
            this.target = page.id;
            void this.commit(page.id);
        }
        this.setMoving(false);
        if (!this.commits && this.active !== this.target) {
            this.follow(this.active);
        }
    }
    async commit(id) {
        this.commits++;
        await this.events.settle(id);
        this.commits--;
        if (!this.commits && !this.moving && this.active !== this.target) {
            this.follow(this.active);
        }
    }
    blend(position) {
        const clamped = Math.min(Math.max(position, 0), this.pages.length - 1);
        const from = this.pages[Math.floor(clamped)];
        const to = this.pages[Math.ceil(clamped)];
        const progress = clamped % 1;
        // The frame repaints for each message: send only what changes its color.
        const key = progress && JSON.stringify(from.theme) === JSON.stringify(to.theme)
            ? this.sent : JSON.stringify([from.id, to.id, progress]);
        if (key !== this.sent) {
            this.sent = key;
            this.events.blend(from.id, to.id, progress);
        }
    }
    // Moves the pager by `x` pixels at once. Without snap for that moment, or it
    // would jump to a page.
    drag(x) {
        this.element.style.scrollSnapType = "none";
        this.element.scrollTo({ left: this.element.scrollLeft + x, behavior: "instant" });
        requestAnimationFrame(() => requestAnimationFrame(() => this.element.style.scrollSnapType = ""));
    }
    // Chromium runs a smooth scroll to its end, whatever the fingers do. Stop
    // it where it is.
    stopSlide(event) {
        if (this.sliding && event.cancelable && Math.abs(event.deltaX) > Math.abs(event.deltaY)) {
            this.sliding = false;
            this.setMoving(true, "fingers");
            this.drag(0);
        }
    }
    // Chromium gives a scroll to the innermost box that can use either axis of
    // its first event, so a swipe that starts a little diagonal would scroll
    // the list. Take the list out of hit testing, and move the pager from here
    // until the compositor starts the scroll.
    lockDirection(event) {
        if (this.element.hasAttribute("locking")) {
            event.preventDefault();
            this.drag(event.deltaX);
            return;
        }
        const x = Math.abs(event.deltaX);
        const y = Math.abs(event.deltaY);
        const list = event.target.closest('[data-open="space-scroll"][overflowing]');
        if (!event.cancelable || event.ctrlKey || !y || x <= y || !list || this.pages.length < 2 ||
            this.element.hasAttribute("swiping")) {
            return;
        }
        event.preventDefault();
        this.drag(event.deltaX);
        this.element.setAttribute("swiping", "");
        this.element.setAttribute("locking", "");
        // The compositor knows the new hit-test area after two frames.
        requestAnimationFrame(() => requestAnimationFrame(() => {
            this.element.removeAttribute("locking");
            window.setTimeout(() => this.element.removeAttribute("swiping"), 150);
        }));
    }
    animate() {
        for (const animation of this.animations) {
            animation.cancel();
        }
        this.animations = [];
        const pages = this.pages;
        place(this.themes, pages.map((_, index) => this.themes.children[index] ?? box("space-theme")));
        const last = pages.length - 1;
        if (last < 1) {
            return;
        }
        const at = (position) => (position + 1) / (last + 2);
        const run = (element, keyframes) => {
            const options = { timeline: this.timeline, fill: "both" };
            this.animations.push(element.animate(keyframes, options));
        };
        const steps = Array.from({ length: 9 }, (_, step) => step / 8);
        pages.forEach((page, index) => {
            if (index) {
                run(this.themes.children[index], [
                    { offset: 0, opacity: 0 }, { offset: at(index - 1), opacity: 0 },
                    { offset: at(index), opacity: 1 }, { offset: 1, opacity: 1 },
                ]);
            }
            if (reducedMotion.matches) {
                const before = { translate: "-100%", opacity: index ? 0 : 1 };
                const after = { translate: "100%", opacity: index < last ? 0 : 1 };
                run(page.body, [
                    { offset: 0, ...before }, { offset: at(index - 1), ...before },
                    { offset: at(index), translate: "0%", opacity: 1 },
                    { offset: at(index + 1), ...after }, { offset: 1, ...after },
                ]);
            }
        });
        if (!reducedMotion.matches) {
            run(pages[0].body, [
                ...steps.map(u => ({ offset: at(u - 1), translate: `${(resist(1 - u) - (1 - u)) * 100}%` })),
                { offset: 1, translate: "0%" },
            ]);
            run(pages[last].body, [
                { offset: 0, translate: "0%" },
                ...steps.map(u => ({ offset: at(last + u), translate: `${(u - resist(u)) * 100}%` })),
            ]);
        }
        // A group moves only between two Spaces of which one shows it.
        if (this.groups.size > 1) {
            for (const [key, element] of this.groups) {
                const shows = (index) => pages[Math.min(Math.max(index, 0), last)].essentials === key;
                const keyframes = [];
                for (let index = -1; index <= last + 1; index++) {
                    const offset = at(index);
                    if (shows(index)) {
                        keyframes.push({ offset, translate: "0%", opacity: 1 });
                    }
                    else if (reducedMotion.matches) {
                        keyframes.push({ offset, translate: "0%", opacity: 0 });
                    }
                    else {
                        // It left to the start side; it comes back from the end side.
                        keyframes.push({ offset, translate: shows(index - 1) ? "-100%" : "100%", opacity: 1 });
                        keyframes.push({ offset, translate: "100%", opacity: 1 });
                    }
                }
                run(element, keyframes);
            }
        }
    }
}
