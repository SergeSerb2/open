"""Exercise pinned tab close, undo and reset through the Open Desktop socket.

Run pin_flows.py --open-binary /path/to/chrome [modes split essential reset inactive].
"""

import argparse
import json
import traceback
from pathlib import Path

from backend_open import OpenBackend
from fixtures_server import FixtureServer
from protocol import ProtocolError, wait_until
from scenarios.p0 import bootstrap_start, find_space, flatten_nodes_tabs, flatten_tree_tabs, follow_link
from scenarios.p1 import active_tab_id, panel_read


# Mode, reset history, keep loaded, keep selected.
RETAINED_MODES = (
    ("switch", False, True, False),
    ("unload-switch", False, False, False),
    ("reset-switch", True, True, False),
    ("reset", True, True, True),
    ("reset-unload-switch", True, False, False),
)


class Pins:
    def __init__(self, browser, fixtures):
        self.browser = browser
        self.call = browser.call
        self.window, self.space, self.other = bootstrap_start(browser, fixtures)
        self.original = fixtures.url("p/pin")
        self.changed = fixtures.url("p/pin-2")

    def open_pin(self, url=None, **options):
        url = url or self.original
        tab = self.call("tab.open", window=self.window, space=self.space,
                        url=url, foreground=True, **options)["tab"]
        self.browser.wait_for_load(tab, expected_url=url)
        self.call("tab.set_kind", tab=tab, kind="pinned")
        self.check_pin(tab, [url], loaded=True, selected=True)
        return tab

    def tree(self):
        tree = self.call("sidebar.tree", window=self.window)
        assert tree["active_space"] == self.space, tree
        return tree

    def ids(self):
        return [t["id"] for t in flatten_tree_tabs(self.tree())]

    def sidebar(self, js):
        return panel_read(self.browser, self.window, "sidebar", js)

    def selected(self, tab):
        wait_until(lambda: active_tab_id(self.browser, self.window) == tab, what=f"active tab {tab}")
        active = [t["id"] for t in flatten_tree_tabs(self.tree()) if t["active"]]
        assert active == [tab], active
        wait_until(lambda: self.sidebar(
            "Array.from(document.querySelectorAll('[role=tab][selected]'), r => r.dataset.id)"
        ) == [tab], what=f"selected sidebar row {tab}")

    def check_pin(self, tab, urls, *, loaded, selected, kind="pinned"):
        if loaded:
            self.browser.wait_for_load(tab, expected_url=urls[-1])
            assert self.call("page.eval", target={"tab": tab}, js="location.href") == urls[-1]
        else:
            try:
                self.call("page.nonce.get", tab=tab)
            except ProtocolError as error:
                assert error.code == "not_loaded", error
            else:
                raise AssertionError("Unloaded tab still has a document")

        tree = self.tree()
        essential = kind == "essential"
        section = tree["essentials"] if essential else flatten_nodes_tabs(find_space(tree, self.space)["pinned"])
        rows = [t for t in section if t["id"] == tab]
        assert len(rows) == 1, tree
        info = self.call("tab.get", tab=tab, history=True)
        changed = not essential and urls[-1] != urls[0]
        for state in (rows[0], info):
            assert state["kind"] == kind and state["space"] == (None if essential else self.space), state
            assert state["pinned_url"] == urls[0] and state["url"] == urls[-1], state
            assert state["loaded"] == loaded and state["pinned_changed"] == changed, state
            assert state["active"] == selected, state
        history = info["history"]
        assert [e["url"] for e in history["entries"]] == urls, history
        assert history["index"] == len(urls) - 1, history

        section_name = "essentials" if essential else "pinned-list"
        selector = f'[data-open="{section_name}"] [role=tab][data-id="{tab}"]'
        wait_until(lambda: self.sidebar(f"""(() => {{
          const row = document.querySelector({json.dumps(selector)});
          return row?.checkVisibility() && ['selected', 'unloaded', 'changed-url'].map(
            name => row.hasAttribute(name));
        }})()""") == [selected, not loaded, changed], what=f"rendered {kind} {tab} at {urls[-1]}")

    def close_and_undo(self, tab, kind):
        before = self.ids()
        self.call("pref.set", name="pinned.close_behavior", value="close")
        self.call("input.key", window=self.window, chord="Accel+W")
        wait_until(lambda: self.ids() == [self.other], what=f"{kind} removed")
        self.selected(self.other)
        wait_until(lambda: self.sidebar(f"""!document.querySelector('[role=tab][data-id="{tab}"]')"""),
                   what=f"{kind} row removed")
        self.call("input.key", window=self.window, chord="Accel+Shift+T")
        wait_until(lambda: self.ids() == before, what=f"{kind} restored in original section")
        self.selected(tab)
        self.check_pin(tab, [self.original, self.changed], loaded=True, selected=True, kind=kind)

    def modes(self):
        tab = self.open_pin()
        try:
            self.call("pref.set", name="pinned.close_behavior", value="invalid")
        except ProtocolError as error:
            assert error.code == "invalid_args", error
        else:
            raise AssertionError("Invalid close behavior accepted")

        # Exercise the same pin. The first two modes retain its navigation.
        for mode, reset, loaded, selected in RETAINED_MODES:
            self.call("pref.set", name="pinned.close_behavior", value=mode)
            if self.call("tab.get", tab=tab)["url"] == self.original:
                follow_link(self.browser, self.window, tab, self.changed)
            self.check_pin(tab, [self.original, self.changed], loaded=True, selected=True)
            nonce = self.call("page.nonce.set", tab=tab)
            self.call("input.key", window=self.window, chord="Accel+W")
            self.selected(tab if selected else self.other)
            assert self.ids() == [tab, self.other], self.tree()
            urls = [self.original] if reset else [self.original, self.changed]
            self.check_pin(tab, urls, loaded=loaded, selected=selected)
            if not selected:
                self.call("tab.activate", window=self.window, tab=tab)
            self.browser.wait_for_load(tab, expected_url=urls[-1])
            expected = nonce if mode == "switch" else None
            assert self.call("page.nonce.get", tab=tab) == expected, mode
            print(mode, "PASS", flush=True)

        follow_link(self.browser, self.window, tab, self.changed)
        self.close_and_undo(tab, "pinned")

    def split(self):
        # Close from the unchanged pane. Only its sibling has Back history.
        unmoved = self.original + "-unmoved"
        current, sibling = self.open_pin(unmoved), self.open_pin()
        panes = [current, sibling]
        split = self.call("split.create", tabs=panes, layout="vsep")["split"]
        for mode, reset, loaded, selected in RETAINED_MODES:
            self.call("pref.set", name="pinned.close_behavior", value=mode)
            self.call("tab.activate", window=self.window, tab=sibling)
            self.browser.wait_for_load(sibling)
            if self.call("tab.get", tab=sibling)["url"] == self.original:
                follow_link(self.browser, self.window, sibling, self.changed)
            self.call("tab.activate", window=self.window, tab=current)
            self.selected(current)
            self.check_pin(current, [unmoved], loaded=True, selected=True)
            self.check_pin(sibling, [self.original, self.changed], loaded=True, selected=False)
            nonces = [self.call("page.nonce.set", tab=t) for t in panes]
            self.call("input.key", window=self.window, chord="Accel+W")
            self.selected(current if selected else self.other)
            assert self.ids() == [*panes, self.other], self.tree()
            urls = [self.original] if reset else [self.original, self.changed]
            self.check_pin(current, [unmoved], loaded=loaded, selected=selected)
            self.check_pin(sibling, urls, loaded=loaded, selected=False)
            for index, pane in enumerate(panes):
                assert self.call("tab.get", tab=pane)["split"] == {"id": split, "index": index}
            if loaded:
                expected = nonces if mode == "switch" else [None, None]
                assert [self.call("page.nonce.get", tab=t) for t in panes] == expected, mode

        # Explicit close must bypass Chromium's single-pane shortcut.
        self.call("tab.activate", window=self.window, tab=sibling)
        self.browser.wait_for_load(sibling, expected_url=self.original)
        self.call("pref.set", name="pinned.close_behavior", value="close")
        self.call("input.key", window=self.window, chord="Accel+W")
        wait_until(lambda: self.ids() == [self.other], what="whole pinned split removed")
        self.selected(self.other)

        # An ordinary split still loses just its active pane.
        tab = self.call("tab.open", window=self.window, url=self.original)["tab"]
        self.browser.wait_for_load(tab, expected_url=self.original)
        self.call("split.create", tabs=[self.other, tab], layout="vsep")
        self.call("tab.activate", window=self.window, tab=tab)
        self.call("input.key", window=self.window, chord="Accel+W")
        wait_until(lambda: self.ids() == [self.other], what="single ordinary pane removed")
        self.selected(self.other)
        assert self.call("tab.get", tab=self.other)["split"] is None

        # A row action can target a non-active member of a larger split.
        panes = [self.open_pin() for _ in range(3)]
        self.call("split.create", tabs=panes, layout="vsep")
        self.call("tab.activate", window=self.window, tab=panes[0])
        self.call("pref.set", name="pinned.close_behavior", value="reset-unload-switch")
        self.call("tab.close", tab=panes[1])
        self.selected(self.other)
        for pane in panes:
            self.check_pin(pane, [self.original], loaded=False, selected=False)
        self.call("tab.close", tab=panes[2])
        wait_until(lambda: self.ids() == [self.other], what="pending split removed together")
        self.selected(self.other)

    def essential(self):
        tab = self.open_pin()
        self.call("tab.set_kind", tab=tab, kind="essential")
        self.check_pin(tab, [self.original], loaded=True, selected=True, kind="essential")
        self.call("tab.set_kind", tab=tab, kind="pinned")
        self.check_pin(tab, [self.original], loaded=True, selected=True)
        follow_link(self.browser, self.window, tab, self.changed)
        folder = self.call("folder.create", tabs=[tab], name="Work")["folder"]
        assert self.call("tab.get", tab=tab)["folder"] == folder
        menu = self.call("ui.context_menu", window=self.window, tab=tab)
        assert any(i["id"] == "add-essential" and i["enabled"] for i in menu["items"]), menu
        self.call("ui.context_menu", window=self.window, action="close")
        self.call("tab.set_kind", tab=tab, kind="essential")
        assert self.call("tab.get", tab=tab)["folder"] is None
        assert self.ids() == [tab, self.other], self.tree()
        self.check_pin(tab, [self.original, self.changed], loaded=True, selected=True, kind="essential")
        self.close_and_undo(tab, "essential")

    def reset(self):
        container = self.call("container.create", name="Reading")["container"]
        tab = self.open_pin(container=container)
        selector = f'[role=tab][data-id="{tab}"] [data-open=tab-reset-pin]'
        for duplicate in (False, True):
            follow_link(self.browser, self.window, tab, self.changed)
            if not duplicate:
                self.call("tab.activate", window=self.window, tab=self.other)
            self.check_pin(tab, [self.original, self.changed], loaded=True, selected=duplicate)
            if not duplicate:
                # Exercise the actual sidebar listeners while the pointer stays
                # over the same button. The primary click below uses native input.
                hints = self.sidebar(f"""(() => {{
                  const button = document.querySelector({json.dumps(selector)});
                  const label = button.closest('[role=tab]').querySelector('[data-open=tab-sublabel]');
                  const mac = navigator.platform.includes('Mac');
                  button.dispatchEvent(new MouseEvent('mouseover', {{bubbles: true}}));
                  const values = [label.textContent];
                  window.dispatchEvent(new KeyboardEvent('keydown', {{ctrlKey: !mac, metaKey: mac}}));
                  values.push(label.textContent);
                  window.dispatchEvent(new KeyboardEvent('keyup'));
                  values.push(label.textContent);
                  button.dispatchEvent(new MouseEvent('mouseout', {{bubbles: true}}));
                  return values;
                }})()""")
                assert hints == ["Back to pinned url", "Separate from pinned tab", "Back to pinned url"], hints
            self.call("input.click", window=self.window, modifiers=["Accel"] if duplicate else [],
                      target={"surface": "sidebar", "selector": selector})
            self.check_pin(tab, [self.original], loaded=True, selected=True)
            self.selected(tab)
            assert self.call("tab.get", tab=tab)["container"] == container
            assert len(self.ids()) == (3 if duplicate else 2), self.tree()

        copy, = set(self.ids()) - {tab, self.other}
        info = self.browser.wait_for_load(copy, expected_url=self.changed)
        assert info["kind"] == "normal" and info["pinned_url"] is None and not info["active"], info
        assert info["container"] == container and info["space"] == self.space, info
        history = self.call("tab.get", tab=copy, history=True)["history"]
        assert [e["url"] for e in history["entries"]] == [self.original, self.changed], history
        assert self.call("page.eval", target={"tab": copy}, js="location.href") == self.changed
        self.selected(tab)

    def inactive(self):
        tab = self.open_pin()
        nonce = self.call("page.nonce.set", tab=tab)
        self.call("tab.activate", window=self.window, tab=self.other)
        self.call("tab.activate", window=self.window, tab=tab)
        self.call("tab.close", tab=self.other)
        wait_until(lambda: self.ids() == [tab], what="last background normal tab removed")
        self.selected(tab)
        background = self.open_pin()
        follow_link(self.browser, self.window, background, self.changed)
        self.call("tab.activate", window=self.window, tab=tab)
        self.call("pref.set", name="pinned.close_behavior", value="reset")
        self.call("tab.close", tab=background)
        self.check_pin(background, [self.original], loaded=True, selected=False)
        self.selected(tab)
        self.call("pref.set", name="pinned.close_behavior", value="close")
        self.call("tab.close", tab=background)
        wait_until(lambda: self.ids() == [tab], what="background pin removed")
        self.selected(tab)
        assert self.call("page.nonce.get", tab=tab) == nonce


def main():
    flows = {"modes": Pins.modes, "split": Pins.split, "essential": Pins.essential,
             "reset": Pins.reset, "inactive": Pins.inactive}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--open-binary", required=True, type=Path)
    parser.add_argument("--out-dir", type=Path, default=Path(".re/pin-flows"))
    parser.add_argument("flows", nargs="*", help=", ".join(flows))
    args = parser.parse_args()
    if not __debug__ or set(args.flows) - flows.keys():
        parser.error("Enable assertions and select only named flows")
    failed = False
    for name in args.flows or flows:
        fixtures = FixtureServer()
        browser = OpenBackend(
            args.open_binary, fixture_origin=fixtures.origin, log_dir=args.out_dir / name,
            extra_args=["--headless", "--screen-info={3200x2000}"],
        )
        try:
            browser.launch()
            flows[name](Pins(browser, fixtures))
            print(name, "PASS", flush=True)
        except Exception:
            failed = True
            print(name, "FAIL", flush=True)
            traceback.print_exc()
        finally:
            browser.close()
            fixtures.close()
    raise SystemExit(int(failed))


if __name__ == "__main__":
    main()
