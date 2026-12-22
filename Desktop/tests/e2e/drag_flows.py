"""Exercise tab drags in the real sidebar of a macOS build of Open Desktop.

Build the virtual pointer with Desktop/tests/visual/build.sh BIN, then run
drag_flows.py --app /path/to/App.app --bin BIN. A window opens on screen.

The pointer moves only inside the test process. Past the edge of the sidebar
the app starts a system drag, which follows the real mouse. So these flows stay
in the sidebar, and the steps in MANUAL need a hand on the mouse. The demo page
covers the page side of those: Desktop/tests/webui/drag_flows.mjs.
"""

import argparse
import os
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "visual"))

from drivers import Open  # noqa: E402
from fixtures_server import FixtureServer  # noqa: E402
from protocol import wait_until  # noqa: E402

MANUAL = """Check by hand:
 1. Drag a tab over the left, right, top and bottom of the page: the preview
    shows that half, and the drop makes a Split View there.
 2. Drag a tab out of the window: the picture stays under the pointer, the drop
    opens a window at the pointer, and nothing slides back.
 3. The same with Escape before the release: no window, the row returns.
 4. Drag a tab from that window to the sidebar of the first one.
 5. Drag a tab over a private window: it takes nothing.
 6. Drag a link, a text and a file from another app to a place in the list.
 7. Drag the header of a pane over another pane: they swap.
 8. Compact Mode: the sidebar stays open during a drag in it."""


def exercise(browser, fixtures):
    call = browser.call
    window = browser.window
    home = next(row for row in call("window.list") if row["id"] == window)["active_space"]
    tabs = [browser.tab(fixtures.url("p/" + name)) for name in ("a", "b", "c", "d")]
    inside = browser.tab(fixtures.url("p/e"))
    folder = call("folder.create", tabs=[inside], name="Folder")["folder"]
    second = call("space.create", window=window, name="Second")["space"]
    call("space.activate", window=window, space=home)
    call("tab.activate", window=window, tab=tabs[0])

    def sidebar(js):
        return call("page.eval", target={"surface": "sidebar", "window": window}, js=js)

    def order():
        rows = sidebar("Array.from(document.querySelectorAll("
                       "'[data-open=space][active] [data-open=tab-list] [role=tab]'), row => row.dataset.id)")
        return [row for row in rows if row in tabs]

    def tab(name):
        return call("tab.get", tab=name)

    def settled():
        return sidebar("!document.querySelector('[data-open=sidebar][dragging], [dragged]')")

    def carry(name, *points):
        wait_until(settled, what="the last drag to end")
        time.sleep(0.4)
        x, y = browser.center(f"tab:{name}")
        browser.drag([(x, y), (x + 3, y + 12), *points], 300)

    def becomes(want, what):
        wait_until(lambda: order() == want, what=f"{what}: {want}, not {order()}")

    # Down past the last row, then back up.
    first = order()
    assert len(first) == 4, first
    x, low = browser.center(f"tab:{first[3]}")
    carry(first[0], (x, low + 8))
    becomes(first[1:] + first[:1], "drag down")
    top = browser.center(f"tab:{first[1]}")[1]
    carry(first[0], (x, top - 8))
    becomes(first, "drag up")

    # Control: a click with a few pixels of movement stays a click.
    x, y = browser.center(f"tab:{first[2]}")
    browser.drag([(x, y), (x + 2, y + 2)], 60)
    wait_until(lambda: next(row for row in call("window.list") if row["id"] == window)["active_tab"] == first[2],
               what="the click to select the tab")
    assert order() == first, order()

    # Control: a drop where the row was moves nothing.
    carry(first[1], (x, low), browser.center(f"tab:{first[1]}"))
    wait_until(settled, what="the drag to end")
    assert order() == first, order()

    # A closed folder opens under the pointer and takes the tab.
    call("folder.set_collapsed", folder=folder, collapsed=True)
    time.sleep(0.6)
    at = browser.center(f"folder:{folder}")
    carry(first[0], at, at, at, at, (at[0], at[1] + 34))
    wait_until(lambda: tab(first[0]).get("folder") == folder, what="the tab to be in the folder")

    # A hold at the edge switches the Space, and the drop lands there.
    area = browser.layout()["sidebar"]
    edge = (area["x"] + area["width"] - 6, low)
    carry(first[3], *[edge] * 5, (x, top))
    wait_until(lambda: tab(first[3])["space"] == second, what="the tab to be in the second Space")

    # The keyboard commands move the selected tab.
    call("space.activate", window=window, space=home)
    call("tab.activate", window=window, tab=first[1])
    wait_until(lambda: len(order()) == 2, what="two tabs in the first Space")
    browser.key("Ctrl+Shift+PageDown")
    becomes([first[2], first[1]], "move down")
    browser.key("Ctrl+Shift+PageUp")
    becomes([first[1], first[2]], "move up")

    # Control: a page cannot make up a drop. Only the browser knows what fell.
    count = sidebar("document.querySelectorAll('[role=tab]').length")
    for types in (["dragover"], ["dragover", "drop"]):
        sidebar("""(() => {
            const data = new DataTransfer();
            data.setData('text/uri-list', 'https://made-up.test/');
            const row = document.querySelector('[data-open=space][active] [data-open=tab-list] [role=tab]');
            const {left, top} = row.getBoundingClientRect();
            for (const type of %s)
                row.dispatchEvent(new DragEvent(type, {dataTransfer: data, clientX: left + 40, clientY: top + 4,
                                                       bubbles: true, cancelable: true}));
        })()""" % types)
    time.sleep(1)
    assert sidebar("document.querySelectorAll('[role=tab]').length") == count


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--app", required=True, type=Path)
    parser.add_argument("--bin", required=True, type=Path, help="folder with pointer.dylib")
    parser.add_argument("--out-dir", default=Path("out/drag"), type=Path)
    args = parser.parse_args()
    os.environ["OPEN_VISUAL_DYLIB"] = str(args.bin / "pointer.dylib")
    fixtures = FixtureServer()
    browser = Open(args.app, fixtures.origin, args.out_dir)
    try:
        browser.start()
        browser.attach()
        exercise(browser, fixtures)
        print("drag PASS")
        print(MANUAL)
    finally:
        browser.close()
        fixtures.close()


if __name__ == "__main__":
    main()
