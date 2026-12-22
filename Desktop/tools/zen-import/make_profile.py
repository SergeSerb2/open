"""Makes synthetic Zen profiles with a real Zen binary, for the Zen import.

Starts Zen under Xvfb with a disposable profile, builds Spaces, Essentials,
pins, folders, splits and Containers through Zen's own code, and copies the
files that Zen wrote: once while Zen runs (<out>/running) and once after it quit
(<out>/closed). It never opens another profile.

  python make_profile.py --zen DIR --out DIR [--tabs N] [--history N]
"""

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "zen-capture"))
import capture  # noqa: E402
from marionette_driver.marionette import Marionette  # noqa: E402

FILES = ("zen-sessions.jsonlz4", "sessionstore.jsonlz4", "containers.json", "prefs.js",
         "places.sqlite", "places.sqlite-wal", "favicons.sqlite", "favicons.sqlite-wal",
         "zen-live-folders.jsonlz4")
FOLDERS = ("sessionstore-backups", "zen-sessions-backup")

BUILD = r"""
const [base, extraTabs, visits] = args;
const W = gZenWorkspaces;
const { ContextualIdentityService } = ChromeUtils.importESModule(
  "moz-src:///toolkit/components/contextualidentity/ContextualIdentityService.sys.mjs");
const { PlacesUtils } = ChromeUtils.importESModule(
  "resource://gre/modules/PlacesUtils.sys.mjs");
const wait = ms => new Promise(r => setTimeout(r, ms));
const banking = ContextualIdentityService.create("Banking", "green", "dollar").userContextId;
const lab = ContextualIdentityService.create("Lab & Co", "purple", "tree").userContextId;

const [first] = W.getWorkspaces();
first.name = "Home"; first.icon = "🏡";
first.theme = { type: "gradient", opacity: 0.6, texture: 0.25, gradientColors: [
  { c: [82, 121, 102], isCustom: false, algorithm: "complementary", isPrimary: true,
    lightness: 40, position: { x: 120, y: 80 }, type: "explicit-lightness" },
  { c: [121, 82, 101], isCustom: false, algorithm: "complementary", isPrimary: false,
    lightness: 40, position: { x: 60, y: 200 }, type: "explicit-lightness" }] };
await W.saveWorkspace(first);
const work = await W.createAndSaveWorkspace("Work",
  "chrome://browser/skin/zen-icons/selectable/briefcase.svg", true, banking);
const labSpace = await W.createAndSaveWorkspace("Lab “日本”", undefined, true, lab);
const spaces = { home: first.uuid, work: work.uuid, lab: labSpace.uuid };

function add(path, space, { title, container = 0, pinned = false } = {}) {
  const url = path.includes(":") ? path : base + path;
  const tab = gBrowser.addTrustedTab(url, {
    createLazyBrowser: true, skipAnimation: true, userContextId: container, pinned,
    lazyTabTitle: title || path, skipRoute: true });
  if (space) {
    W.moveTabToWorkspace(tab, space);
    tab.setAttribute("zen-workspace-id", space);
  }
  if (pinned) { gBrowser.pinTab(tab); }
  return tab;
}
function pin(path, space, options = {}) {
  const tab = add(path, space, { ...options, pinned: true });
  const entry = { url: path.includes(":") ? path : base + path, title: options.title || path };
  tab._zenPinnedInitialState = { entry };
  if (options.renamed) { tab.zenStaticLabel = options.renamed; }
  return tab;
}
// Essentials, one of them in a Container.
for (const [path, options] of [["/mail", { title: "Mail" }],
                               ["/calendar", { title: "Calendar", container: banking }]]) {
  gZenPinnedTabManager.addToEssentials(pin(path, spaces.home, options));
}
// A renamed pin, a pin that moved on from its saved page, and one that must not open.
pin("/docs", spaces.home, { title: "Docs", renamed: "My docs" });
const book = pin("/docs/chapter-2", spaces.home, { title: "Book" });
pin("about:config", spaces.home, { title: "Settings" });
const folder = gZenFolders.createFolder(
  [pin("/a", spaces.home, { title: "A" }), pin("/b", spaces.home, { title: "B" })],
  { label: "Research", workspaceId: spaces.home });
const nested = gZenFolders.createFolder([pin("/deep", spaces.home, { title: "Deep" })],
  { label: "Deeper", workspaceId: spaces.home, insertAfter: folder.querySelector(".tab-group-container")?.lastElementChild });
gZenFolders.createFolder([], { label: "Empty", workspaceId: spaces.home, collapsed: true });
pin("/last", spaces.home, { title: "Last pin" });
pin("/tickets", spaces.work, { title: "Tickets", container: banking });
// Normal tabs, a split, and a split of pins in a folder.
add("/one", spaces.home, { title: "One" });
const panes = [add("/left", spaces.home, { title: "Left" }), add("/right", spaces.home, { title: "Right" })];
add("/two", spaces.home, { title: "Two" });
add("/plan", spaces.work, { title: "Plan", container: banking });
add("/lab", spaces.lab, { title: "Lab", container: lab });
gZenViewSplitter.splitTabs(panes, "hsep", -1, { activate: false });
const pinnedPanes = [pin("/p1", spaces.home, { title: "P1" }), pin("/p2", spaces.home, { title: "P2" })];
folder.addTabs(pinnedPanes);
gZenViewSplitter.splitTabs(pinnedPanes, "vsep", -1, { activate: false });
for (let i = 0; i < extraTabs; ++i) {
  const space = [spaces.home, spaces.work, spaces.lab][i % 3];
  const page = "https://site" + (i % 97) + ".example/page/" + i;
  (i % 4 ? add : pin)(page, space, { title: "Page " + i });
}
// Bookmarks and history.
await PlacesUtils.history.insert({ url: base + "/docs", visits: [{ date: new Date() }] });
const B = PlacesUtils.bookmarks;
await B.insertTree({ guid: B.toolbarGuid, children: [
  { title: "Open source", url: "https://opensource.example/" },
  { title: "Reading", type: B.TYPE_FOLDER, children: [
    { title: "Paper", url: "https://paper.example/1" },
    { title: "Script", url: "javascript:alert(1)" },
    { title: "More", type: B.TYPE_FOLDER, children: [{ title: "Inner", url: "https://inner.example/" }] }] }] });
await B.insertTree({ guid: B.unfiledGuid, children: [{ title: "Loose", url: "https://loose.example/" }] });
const day = 86400000, now = Date.now();
const pages = [["https://recent.example/", 1], ["https://older.example/", 30], ["https://ancient.example/", 200]]
  .map(([url, age]) => ({ url, title: "Visit " + age, visits: [{ date: new Date(now - age * day) }] }));
for (let i = 0; i < visits; ++i) {
  pages.push({ url: "https://h" + (i % 499) + ".example/" + i, title: "History " + i,
               visits: [{ date: new Date(now - (i % 80) * day - i) }] });
}
for (let i = 0; i < pages.length; i += 10000) {
  await PlacesUtils.history.insertMany(pages.slice(i, i + 10000));
}
// One page with a PNG icon.
const canvas = new OffscreenCanvas(32, 32);
const pen = canvas.getContext("2d");
pen.fillStyle = "#556aac"; pen.fillRect(4, 4, 24, 24);
const png = new Uint8Array(await (await canvas.convertToBlob({ type: "image/png" })).arrayBuffer());
await PlacesUtils.favicons.setFaviconForPage(Services.io.newURI(base + "/docs"),
  Services.io.newURI(base + "/icon.png"), Services.io.newURI("data:image/png;base64," + png.toBase64()));
await wait(500);
// Zen saves the page when it pins a tab, so the pin moves on only now.
book._zenPinnedInitialState = { entry: { url: base + "/docs/book", title: "Book" } };
return { spaces, tabs: gBrowser.tabs.length, nested: nested?.parentElement?.closest("zen-folder")?.label ?? null };
"""

SAVE = r"""
const { SessionStore } = ChromeUtils.importESModule(
  "moz-src:///browser/components/sessionstore/SessionStore.sys.mjs");
const { SessionSaver } = ChromeUtils.importESModule(
  "moz-src:///browser/components/sessionstore/SessionSaver.sys.mjs");
await SessionSaver.run();
await new Promise(r => setTimeout(r, 2500));
return true;
"""


def run(client: Marionette, body: str, *args):
    client.timeout.script = 120
    result = client.execute_async_script(
        "const done = arguments[arguments.length - 1];"
        "const args = Array.from(arguments).slice(0, -1);"
        "(async () => {" + body + "})().then(v => done({ok: v}), e => done({error: String(e) + e.stack}));",
        script_args=list(args), sandbox="system", new_sandbox=False)
    if "error" in result:
        raise RuntimeError(result["error"])
    return result["ok"]


def snapshot(profile: Path, out: Path) -> None:
    out.mkdir(parents=True)
    for name in FILES:
        if (profile / name).exists():
            shutil.copy2(profile / name, out / name)
    for name in FOLDERS:
        if (profile / name).exists():
            shutil.copytree(profile / name, out / name)


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--zen", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--tabs", type=int, default=0)
    parser.add_argument("--history", type=int, default=0)
    options = parser.parse_args()
    options.out.mkdir(parents=True)

    display, port = capture.find_free_display(), capture.find_free_port()
    profile = Path(tempfile.mkdtemp(prefix="zen-import-profile-"))
    xvfb = zen = None
    try:
        capture.write_profile_prefs(profile, port, 1)
        xvfb = capture.start_xvfb(display, 1280, 900, 1)
        env = dict(os.environ, DISPLAY=display, MOZ_ENABLE_WAYLAND="0", GDK_BACKEND="x11",
                   MOZ_REMOTE_ALLOW_SYSTEM_ACCESS="1", HOME=str(profile / "home"))
        for kind in ("CONFIG", "CACHE", "DATA"):
            env[f"XDG_{kind}_HOME"] = str(profile / "xdg" / kind.lower())
        zen = subprocess.Popen([str(options.zen / "zen"), "--profile", str(profile), "--marionette",
                                "--no-remote", "--new-instance"],
                               env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        client = Marionette(host="127.0.0.1", port=port)
        client.raise_for_port(timeout=45)
        client.start_session()
        client.set_context(client.CONTEXT_CHROME)
        capture.wait_for_zen_ready(client)
        print(run(client, BUILD, "https://work.example", options.tabs, options.history))
        run(client, SAVE)
        snapshot(profile, options.out / "running")
        run(client, "setTimeout(() => Services.startup.quit(Ci.nsIAppStartup.eForceQuit), 100);")
        zen.wait(timeout=60)
        snapshot(profile, options.out / "closed")
    finally:
        for process in (zen, xvfb):
            if process and process.poll() is None:
                process.kill()
                process.wait()
        shutil.rmtree(profile, ignore_errors=True)


if __name__ == "__main__":
    main()
