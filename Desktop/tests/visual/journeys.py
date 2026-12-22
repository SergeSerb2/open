"""The journeys. Each one runs the same steps in both browsers.

`setup` prepares state and is not recorded. Every `yield` in `steps` names the
step that follows and stamps the clock just before its input is sent. After the
input, a step can set `self.expect` to what the picture must show:

  fills    [(region, sides)]: the settled page reaches these sides of the region
  grows    region: a Peek grows to it from the link
  shrinks  region: a Peek shrinks from it
  moves    True: the page frames pass through positions between start and end"""

from __future__ import annotations

import time
from collections.abc import Iterator
from typing import Any

from drivers import WINDOW, NotDriven

CONTENT = (800, 420)  # A neutral pointer position over the page.


def rest(seconds: float = 0.9) -> None:
    time.sleep(seconds)


class Journey:
    limit = 20.0
    restart = False
    expect: dict[str, Any] = {}

    def setup(self, b: Any, url: str) -> None:
        b.t = [b.tab(f"{url}/{name}") for name in "ab"]

    def steps(self, b: Any, url: str) -> Iterator[str]:
        raise NotImplementedError


class SidebarToggle(Journey):
    """Accel+S: turn Compact Mode on (sidebar closes) and off (it opens)."""

    def steps(self, b, url):
        for i in (1, 2):
            yield f"close-{i}"
            b.key("Accel+S")
            rest()
            yield f"open-{i}"
            b.key("Accel+S")
            rest()


class CompactHover(Journey):
    """Pointer to the window edge reveals the sidebar; leaving hides it."""

    def setup(self, b, url):
        super().setup(b, url)
        b.move(*CONTENT)
        b.key("Accel+S")
        rest(1.2)

    def steps(self, b, url):
        for i in (1, 2):
            yield f"reveal-{i}"
            b.move(2, 420, 150)
            rest(0.3)
            b.move(90, 420, 60)
            rest(0.7)
            yield f"hide-{i}"
            b.move(*CONTENT, 200)
            rest(1.3)


class CompactKey(Journey):
    """Accel+Alt+S shows and hides the floating sidebar."""

    def setup(self, b, url):
        super().setup(b, url)
        b.key("Accel+S")
        rest(1.2)

    def steps(self, b, url):
        for i in (1, 2):
            yield f"show-{i}"
            b.key("Accel+Alt+S")
            rest()
            yield f"hide-{i}"
            b.key("Accel+Alt+S")
            rest()


class SidebarResize(Journey):
    def steps(self, b, url):
        x, y = b.sidebar_edge()
        yield "wider"
        b.drag([(x, y), (x + 120, y)], 500)
        rest()
        x, y = b.sidebar_edge()
        yield "narrower"
        b.drag([(x, y), (x - 100, y)], 500)
        rest()


class Spaces(Journey):
    def setup(self, b, url):
        super().setup(b, url)
        b.space = b.call("space.create", window=b.window, name="Second")["space"]
        tab = b.tab(f"{url}/d", space=b.space, foreground=False)
        rest(0.5)
        b.key("Ctrl+2")  # Load and select a tab in both Spaces.
        rest(1.0)
        b.call("tab.activate", window=b.window, tab=tab)
        rest(1.0)
        b.key("Ctrl+1")
        rest(1.0)

    def steps(self, b, url):
        for i in (1, 2):
            yield f"to-second-{i}"
            b.key("Ctrl+2")
            rest(1.0)
            yield f"to-first-{i}"
            b.key("Ctrl+1")
            rest(1.0)


class Tabs(Journey):
    def steps(self, b, url):
        yield "open"
        tab = b.tab(f"{url}/c")
        rest()
        yield "select"
        b.call("input.click", window=b.window, target={"surface": "sidebar", "tab": b.t[0]})
        rest()
        yield "select-back"
        b.call("input.click", window=b.window, target={"surface": "sidebar", "tab": tab})
        rest()
        yield "close"
        b.key("Accel+W")
        rest()


class TabDrag(Journey):
    def setup(self, b, url):
        super().setup(b, url)
        b.t.append(b.tab(f"{url}/c"))

    def order(self, b):
        rows = b.call("sidebar.tree", window=b.window)["spaces"][0]["tabs"]
        return [r["tab"]["id"] for r in rows if r["type"] == "tab"]

    def steps(self, b, url):
        before = self.order(b)
        rows = [b.center(f"tab:{t}") for t in b.t]
        top, low = min(rows, key=lambda p: p[1]), max(rows, key=lambda p: p[1])
        yield "drag-down"
        b.drag([top, (top[0], top[1] + 12), (low[0], low[1] + 26)], 350)
        rest()
        if self.order(b) == before:
            raise NotDriven("dragging a tab row did not change the tab order")


class Drag(Journey):
    """Every drag that stays in the sidebar. Past its edge a system drag starts,
    and that follows the real mouse, which the virtual pointer cannot move."""

    limit = 40.0

    def setup(self, b, url):
        super().setup(b, url)
        b.t += [b.tab(f"{url}/{name}") for name in "cde"]
        extra = b.tab(f"{url}/f")
        b.folder = b.call("folder.create", tabs=[extra], name="Folder")["folder"]
        b.call("folder.set_collapsed", folder=b.folder, collapsed=True)
        b.call("space.create", window=b.window, name="Second")
        b.call("tab.activate", window=b.window, tab=b.t[0])
        rest(1.0)

    def carry(self, b, tab, *points):
        x, y = b.center(f"tab:{tab}")
        b.drag([(x, y), (x + 3, y + 12), *points], 350)
        rest()

    def steps(self, b, url):
        rows = sorted((b.center(f"tab:{t}") for t in b.t), key=lambda p: p[1])
        top, low = rows[0], rows[-1]
        tabs = sorted(b.t, key=lambda t: b.center(f"tab:{t}")[1])
        yield "down"
        self.carry(b, tabs[0], (low[0], low[1] + 8))
        yield "up"
        self.carry(b, tabs[0], (top[0], top[1] - 8))
        yield "there-and-back"
        self.carry(b, tabs[1], low, top, (top[0], rows[1][1]))
        yield "into-folder"
        folder = b.center(f"folder:{b.folder}")
        # The folder opens under a pointer that rests on it.
        self.carry(b, tabs[2], folder, folder, folder, (folder[0], folder[1] + 34))
        yield "next-space"
        area = b.layout()["sidebar"]
        edge = (area["x"] + area["width"] - 6, low[1])
        self.carry(b, tabs[3], edge, edge, edge, edge, (low[0], top[1]))


class Folder(Journey):
    def setup(self, b, url):
        super().setup(b, url)
        extra = [b.tab(f"{url}/{name}") for name in "cd"]
        b.folder = b.call("folder.create", tabs=extra, name="Folder")["folder"]
        b.call("tab.activate", window=b.window, tab=b.t[0])
        b.call("folder.set_collapsed", folder=b.folder, collapsed=True)
        rest(0.6)

    def steps(self, b, url):
        for i in (1, 2):
            yield f"expand-{i}"
            b.call("folder.set_collapsed", folder=b.folder, collapsed=False)
            rest()
            yield f"collapse-{i}"
            b.call("folder.set_collapsed", folder=b.folder, collapsed=True)
            rest()


class PinnedClose(Journey):
    def setup(self, b, url):
        super().setup(b, url)
        b.call("tab.set_kind", tab=b.t[1], kind="pinned")
        b.call("tab.activate", window=b.window, tab=b.t[1])
        rest(0.6)

    def steps(self, b, url):
        yield "close-pinned"
        b.key("Accel+W")
        rest(1.1)
        yield "reopen-pinned"
        b.call("input.click", window=b.window, target={"surface": "sidebar", "tab": b.t[1]})
        rest(1.1)


class AddressBar(Journey):
    def steps(self, b, url):
        for i in (1, 2):
            yield f"open-{i}"
            b.key("Accel+T")
            rest()
            yield f"close-{i}"
            b.key("Escape")
            rest()


EDGES = ("left", "right", "top", "bottom")


class SplitView(Journey):
    def panes(self, b):
        # The top of a pane can hold its own address row.
        return [(b.layout()[f"pane:{t}"], EDGES[:2] + EDGES[3:]) for t in b.t]

    def steps(self, b, url):
        yield "create"
        b.call("split.create", tabs=b.t, layout="vsep")
        rest(1.2)
        self.expect = {"moves": True, "fills": self.panes(b)}
        x, y = b.split_edge()
        yield "resize-right"
        b.drag([(x, y), (x + 150, y)], 400)
        rest()
        x, y = b.split_edge()
        yield "resize-left"
        b.drag([(x, y), (x - 200, y)], 400)
        rest()
        self.expect = {"fills": self.panes(b)}
        yield "close"
        b.unsplit()
        rest()
        self.expect = {"moves": True}


class Glance(Journey):
    """The link preview: Peek in Open, Glance in Zen."""

    def open(self, b):
        b.call("input.click", window=b.window, target={"surface": "page", "tab": b.t[0], "selector": "a#g"},
               modifiers=[b.glance_key])

    def setup(self, b, url):
        super().setup(b, url)
        b.call("pref.set", name="glance.activation_modifiers", value="alt")
        b.glance_key = "Alt"
        b.call("tab.activate", window=b.window, tab=b.t[0])
        rest(0.6)

    def shown(self, b):
        self.frame = b.layout()["glance"]
        self.expect = {"grows": self.frame, "fills": [(self.frame, EDGES)]}

    def steps(self, b, url):
        yield "open"
        self.open(b)
        rest(1.2)
        if not b.ui().get("glance"):
            raise NotDriven("the link did not open in a preview")
        self.shown(b)
        yield "close"
        b.key("Escape")
        rest(1.0)
        if b.ui().get("glance"):
            b.key("Escape")  # Zen asks for a second Escape when the page has focus.
            rest(1.0)
        self.expect = {"shrinks": self.frame}
        yield "open-again"
        self.open(b)
        rest(1.2)
        self.shown(b)
        yield "close-page"  # The page is gone at once here. The picture of it must hold.
        b.close_page(b.ui()["glance"]["tab"])
        rest(1.0)
        self.expect = {"shrinks": self.frame}
        yield "open-last"
        self.open(b)
        rest(1.2)
        self.shown(b)
        yield "expand"
        b.run("glance-expand")
        rest(1.2)
        self.expect = {"moves": True}


class WindowResize(Journey):
    def steps(self, b, url):
        x, y, w, h = WINDOW
        yield "smaller"
        b.frame(x, y, w - 320, h - 160, 600)
        rest()
        yield "larger"
        b.frame(x, y, w, h, 600)
        rest()


class WindowGrowth(Journey):
    """Open on the Mac. Keep a colored page under each change of size."""

    def steps(self, b, url):
        if b.name != "open":
            raise NotDriven("window-growth uses the Mac Open window delegate")
        x, y, w, h = WINDOW
        for full in (True, False):
            yield "entry" if full else "exit"
            b.key("Ctrl+Accel+F")
            rest(1.6)
            screen = b.call("ui.layout", window=b.window)["screen"]
            if screen["transitioning"] or screen["native_fullscreen"] != full:
                raise NotDriven(f"fullscreen did not settle: {screen}")
        yield "shrink"
        b.frame(x, y, w - 320, h - 160, 300)
        rest(0.4)
        yield "edge-drag"
        b.point(f"resize {w} {h} 600")
        rest(0.5)
        if b.call("ui.layout", window=b.window)["client"] != {"width": w, "height": h}:
            raise NotDriven("live resize did not reach the target size")
        yield "zoom"
        b.point("zoom")
        rest()
        yield "restore"
        b.frame(x, y, w, h, 0)
        rest(0.5)
        yield "new-window"
        b.call("window.new", synced=True)
        rest(1.2)


class Launch(Journey):
    """First launch on an empty profile, recorded from before the process starts."""

    restart = True

    def setup(self, b, url):
        pass


class Restore(Journey):
    """Quit with tabs open, then record the next launch."""

    restart = True


class Control(Journey):
    """Known faults and known clean motion, seen through the real capture.

    detect.py must fail every `bad-` step and must not fail a `good-` step."""

    SETUP = """(() => { window.play = (ms, f) => { const s = performance.now(); requestAnimationFrame(function g(t) {
      const p = Math.min(1, Math.max(0, t - s) / ms); f(p, 1 - (1 - p) ** 3); if (p < 1) requestAnimationFrame(g); }); };
      window.frames_ = (n, on, off) => requestAnimationFrame(function g() {
        if (n-- > 0) { on(); requestAnimationFrame(g); } else off(); });
      window.box = document.getElementById('box'); window.edge = document.getElementById('edge');
      const p = window.panel = document.createElement('div');
      p.style = 'position:fixed;top:120px;left:0;width:300px;height:400px;transform:translateX(-400px);' +
        'background:#f0e0c0;font-size:22px'; p.innerText = 'Row of text\\n'.repeat(12);
      const v = window.veil = document.createElement('div');
      v.style = 'position:fixed;inset:0;background:#e8e8e8;visibility:hidden'; document.body.append(p, v);
      const c = window.card = document.createElement('div'), k = window.fill = document.createElement('div');
      c.style = 'position:fixed;left:200px;top:20px;width:500px;height:500px;background:#fff;visibility:hidden;transform-origin:0 0';
      k.style = 'position:absolute;inset:0;background:#c3b1de;border:6px solid #f0f'; c.append(k); document.body.append(c);
      window.grow = (ms, from, to) => { card.style.visibility = 'visible';
        play(ms, (p, e) => card.style.transform = `scale(${from + (to - from) * e})`); }; return 1; })()"""
    STEPS = {
        "bad-flash-1-frame": "frames_(1, () => box.style.background = '#fff', () => box.style.background = '')",
        "bad-flash-3-frames": "frames_(3, () => box.style.background = '#fff', () => box.style.background = '')",
        "bad-blank-page": "frames_(5, () => veil.style.visibility = 'visible', () => veil.style.visibility = 'hidden')",
        "bad-jump": "frames_(3, () => box.style.transform = 'translateX(40px)', () => box.style.transform = '')",
        "bad-reverse": "play(300, (p, e) => edge.style.left = (p > .4 && p < .6 ? 20 : 120 * e) + 'px')",
        "good-move": "play(350, (p, e) => box.style.transform = `translateX(${500 * e}px)`)",
        "good-fade": "play(300, p => box.style.opacity = 1 - p)",
        "good-slide-in": "play(250, (p, e) => panel.style.transform = `translateX(${-400 + 400 * e}px)`)",
        "good-slide-out": "play(250, (p, e) => panel.style.transform = `translateX(${-400 * e}px)`)",
    }
    # A stand-in for a Peek, at CARD in the page. The last value is what the step must show.
    CARD = (200, 20, 500, 500)
    PEEK_STEPS = {
        "good-peek-open": ("grow(200, .1, 1)", "open"),
        "good-peek-close": ("grow(150, 1, .1); setTimeout(() => card.style.visibility = 'hidden', 170)", "close"),
        "bad-peek-plate": ("fill.style.opacity = 0; card.style.background = '#999'; card.style.transform = '';"
                           "card.style.visibility = 'visible'; play(200, p => fill.style.opacity = p)", "open"),
        "bad-peek-snap": ("card.style.visibility = 'hidden'", "close"),
        "bad-peek-band": ("card.style.background = '#fff'; fill.style.inset = '0 80px 80px 0'; grow(200, .1, 1)", "open"),
    }

    def steps(self, b, url):
        b.call("page.eval", target={"tab": b.t[1]}, js=self.SETUP)
        rest(0.4)
        for name, script in self.STEPS.items():
            yield name
            b.call("page.eval", target={"tab": b.t[1]}, js=f"(() => {{ {script}; return 1; }})()")
            rest(0.7)
        page = b.layout()[f"pane:{b.t[1]}"]
        x, y, w, h = self.CARD
        frame = {"x": page["x"] + x, "y": page["y"] + y, "width": w, "height": h}
        for name, (script, shows) in self.PEEK_STEPS.items():
            yield name
            b.call("page.eval", target={"tab": b.t[1]}, js=f"(() => {{ {script}; return 1; }})()")
            rest(0.7)
            self.expect = {"shrinks": frame} if shows == "close" else {"grows": frame, "fills": [(frame, EDGES)]}
        b.call("page.eval", target={"tab": b.t[1]}, js="(() => { card.style.visibility = 'hidden'; return 1; })()")
        rest(0.4)
        # The page's right edge stays behind while the window grows and shrinks.
        b.call("page.eval", target={"tab": b.t[1]},
               js="(() => { addEventListener('resize', () => { edge.style.right = '70px'; clearTimeout(window.late);"
                  "window.late = setTimeout(() => edge.style.right = '0', 120); }); return 1; })()")
        x, y, w, h = WINDOW
        yield "bad-lag"
        b.frame(x, y, w - 200, h, 300)
        rest()


ALL = {
    "launch": Launch, "sidebar-toggle": SidebarToggle, "compact-hover": CompactHover,
    "compact-key": CompactKey, "sidebar-resize": SidebarResize, "spaces": Spaces, "tabs": Tabs,
    "tab-drag": TabDrag, "drag": Drag, "folder": Folder, "pinned-close": PinnedClose, "address-bar": AddressBar,
    "split-view": SplitView, "glance": Glance, "window-resize": WindowResize, "restore": Restore,
}
CONTROL = {"control": Control, "window-growth": WindowGrowth}
