"""Update a real packaged browser through a local feed, on macOS.

usage: update_flows.py --app "PATH/Open Desktop.app" --sparkle Sparkle-2.10.1.tar.xz
                       [--with-negative] [flow ...]

--app is a package made with --sparkle and any update key. Each flow signs
copies of it with throwaway keys, gives them their own bundle ID, profile and
feed, and removes them. Desktop/tests/updater tests the updater core without
the browser; this file tests what only the browser can show.
"""

import argparse
import json
import os
import plistlib
import re
import shutil
import subprocess
import sys
import tempfile
import time
import traceback
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "updater"))

import run as updater
from backend_open import OpenSocketClient
from fixtures_server import FixtureServer
from protocol import wait_until
from scenarios.p0 import bootstrap_start, flatten_tree_tabs
from scenarios.p1 import panel_click, panel_read
from state_store_flows import outline

run = updater.run
FRAMEWORK = "Contents/Frameworks/Chromium Framework.framework"
SPARKLE = f"{FRAMEWORK}/Versions/Current/Frameworks/Sparkle.framework"
ROW = '[data-open="update-ready"]'


def sign(app, identity):
    """Sign every part again, inside out. Without a team the hardened runtime
    would refuse our own framework, so the copies run without it."""
    # The release signature may hold keys that macOS grants only to our team.
    (app / "Contents/embedded.provisionprofile").unlink(missing_ok=True)
    entitlements = plistlib.loads(run("codesign", "-d", "--entitlements", "-", "--xml", app).encode())
    allowed = {key: value for key, value in entitlements.items()
               if key != "keychain-access-groups" and key != "com.apple.application-identifier"
               and not key.startswith("com.apple.developer.")}
    plist = app.with_suffix(".entitlements")
    plist.write_bytes(plistlib.dumps(allowed))
    parts = []
    for path in app.rglob("*"):
        if path.is_symlink():
            continue
        if path.is_dir():
            if path.suffix in (".app", ".xpc", ".framework"):
                parts.append(path)
        elif path.open("rb").read(4) in (b"\xcf\xfa\xed\xfe", b"\xca\xfe\xba\xbe"):
            parts.append(path)
    for path in sorted(parts, key=lambda part: -len(part.parts)):
        run("codesign", "--force", "--sign", identity, "--timestamp=none",
            "--preserve-metadata=identifier,entitlements", path)
    run("codesign", "--force", "--sign", identity, "--timestamp=none", "--entitlements", plist, app)
    plist.unlink()


class Browser(updater.Case):
    """Two packages of one browser, a feed, and the running copy."""

    source = None  # The package under test.

    def __init__(self, name, shared):
        super().__init__(name, shared)
        self.profile = self.root / "profile"
        # A socket path must be short.
        self.socket = Path(tempfile.mkdtemp(prefix="ou-", dir="/tmp")) / "s"
        self.client = None
        self.fixtures = FixtureServer()

    def build(self, build, folder, signer="ours", before_archive=None):
        app = self.root / folder / self.app.name
        app.parent.mkdir(exist_ok=True)
        run("ditto", self.source, app)
        info = plistlib.loads((app / "Contents/Info.plist").read_bytes())
        info |= {
            "CFBundleIdentifier": self.id, "CFBundleVersion": str(build), "OpenDesktopVersion": f"0.{build}.0",
            "CrProductDirName": f"Open Update Test/{self.name}",
            "NSAppTransportSecurity": {"NSAllowsLocalNetworking": True},
            "SUFeedURL": f"http://127.0.0.1:{self.server.server_port}/appcast.xml",
            "SUPublicEDKey": self.shared.public["ours"]}
        (app / "Contents/Info.plist").write_bytes(plistlib.dumps(info))
        # An update starts the app without arguments, so the test copy carries
        # the ones that keep it away from the real profile.
        main = app / "Contents/MacOS" / info["CFBundleExecutable"]
        main.rename(main.with_name("Real"))
        arguments = [
            f"--user-data-dir={self.profile}", f"--automation-socket={self.socket}", "--headless",
            # Not --test-type: it turns the updater off.
            "--host-resolver-rules=MAP fixture.test 127.0.0.1",
            "--no-first-run", "--no-default-browser-check", "--use-mock-keychain",
            "--disable-search-engine-choice-screen", "--force-prefers-reduced-motion", "--window-size=1440,900"]
        source = self.root / "main.c"
        source.write_text(
            "#include <libgen.h>\n#include <mach-o/dyld.h>\n#include <stdio.h>\n#include <unistd.h>\n"
            "int main(void) {\n  char self[4096], real[4200];\n  uint32_t size = sizeof(self);\n"
            "  _NSGetExecutablePath(self, &size);\n"
            '  snprintf(real, sizeof(real), "%s/Real", dirname(self));\n'
            f"  char* args[] = {{real, {', '.join(json.dumps(a) for a in arguments)}, 0}};\n"
            "  return execv(real, args);\n}\n")
        run("xcrun", "clang", "-arch", "arm64", source, "-o", main)
        sign(app, self.shared.identity[signer])
        assert updater.signature_ok(app)
        return app

    # The running browser.

    def open(self, app=None):
        self.socket.unlink(missing_ok=True)
        run("open", "-g", "-n", app or self.app)
        self.connect()

    def connect(self):
        self.client = OpenSocketClient.wait_for(str(self.socket), deadline_s=60)
        self.client.call("hello")
        self.window = wait_until(lambda: self.call("window.list"), timeout=30, what="a window")[0]["id"]
        self.pid = int(run("lsof", "-t", self.socket).split()[0])
        self.pids.add(self.pid)

    def call(self, command, **args):
        return self.client.call(command, **args)

    def wait_for_load(self, tab, *, expected_url):
        """For bootstrap_start, which takes a browser of backend_open."""
        wait_until(lambda: self.call("tab.get", tab=tab)["url"] == expected_url, timeout=15, what=expected_url)

    def quit(self):
        self.call("app.quit")
        self.gone(self.pid)

    def about(self, state, timeout=60):
        """Open About, which checks, and wait for this state."""
        self.call("about.open")
        read = "document.querySelector('.update')?.dataset.state ?? ''"
        wait_until(lambda: panel_read(self, self.window, "about", read) == state,
                   timeout=timeout, what=f"About shows {state}")

    def row(self):
        return panel_read(self, self.window, "sidebar",
                          f"document.querySelector({json.dumps(ROW)}).checkVisibility()")

    def ready(self):
        self.about("ready", timeout=180)
        wait_until(self.row, what="the sidebar row")
        self.call("about.close")

    def same_as(self, app):
        assert updater.signature_ok(self.app)
        for part in ("Autoupdate", "Updater.app", "XPCServices/Downloader.xpc", "XPCServices/Installer.xpc"):
            run("codesign", "--verify", "--strict", self.app / SPARKLE / "Versions/B" / part)
        assert updater.manifest(self.app) == updater.manifest(app)

    def old_app_works(self):
        self.wait_no_installer()
        assert self.installed() == "100" and updater.signature_ok(self.app)
        self.open()
        assert not self.row()
        self.quit()

    def close(self, keep):
        self.fixtures.close()
        super().close(keep)
        shutil.rmtree(self.socket.parent, ignore_errors=True)


def start(case):
    case.build(100, "install")
    new = case.build(200, "new")
    case.publish(new)
    return new


def fill(case):
    """50 tabs, two of them in Split View, and a scrolled page."""
    _, _, first = bootstrap_start(case, case.fixtures)
    tabs = [first] + [case.call("tab.open", window=case.window, url=case.fixtures.url(f"p/tab-{i}"),
                                foreground=False)["tab"] for i in range(49)]
    case.call("split.create", tabs=tabs[1:3], layout="vsep")
    (case.web / "tall.html").write_text("<!doctype html><title>Tall</title><body style='height: 5000px'>")
    tall = f"http://127.0.0.1:{case.server.server_port}/tall.html"
    case.call("tab.activate", tab=tabs[5])
    case.call("tab.navigate", tab=tabs[5], url=tall)
    case.wait_for_load(tabs[5], expected_url=tall)
    case.call("page.eval", target={"surface": "page", "tab": tabs[5]},
              js="scrollTo(0, 1200), scrollY")
    time.sleep(3)  # The session file is written 2.5 s after a change.
    return tabs


def shape(case):
    tree = case.call("sidebar.tree", window=case.window)
    return ([tab["url"] for tab in flatten_tree_tabs(tree)],
            [(space["name"], outline(space["pinned"]), outline(space["tabs"])) for space in tree["spaces"]])


def restarted(case, before, new, scrolled):
    old = case.pid
    case.gone(old)
    case.connect()
    assert case.pid != old and case.installed() == "200"
    wait_until(lambda: shape(case) == before, timeout=30, what="the same tabs, Spaces and Split View")
    case.call("tab.activate", tab=scrolled)
    wait_until(lambda: case.call("page.eval", target={"surface": "page", "tab": scrolled}, js="scrollY") == 1200,
               timeout=15, what="the old scroll position")
    case.about("up-to-date")
    case.same_as(new)
    case.quit()


def restart(case):
    """The row restarts into the new version with the whole session."""
    new = start(case)
    case.open()
    tabs = fill(case)
    case.ready()
    before = shape(case)
    panel_click(case, case.window, "sidebar", ROW)
    restarted(case, before, new, tabs[5])


def restart_from_about(case):
    new = start(case)
    case.open()
    tabs = fill(case)
    before = shape(case)
    case.about("ready", timeout=180)
    panel_click(case, case.window, "about", ".update .update-primary")
    restarted(case, before, new, tabs[5])


def leave_prompt(case):
    """A page can stop the restart. The update still waits, and quitting installs it."""
    new = start(case)
    case.open()
    _, _, tab = bootstrap_start(case, case.fixtures)
    case.ready()
    case.call("page.eval", target={"surface": "page", "tab": tab},
              js="addEventListener('beforeunload', event => event.preventDefault())")
    # Chromium shows the prompt only after a click in the page.
    case.call("input.click", window=case.window, target={"surface": "page", "tab": tab, "selector": "body"})
    old = case.pid
    panel_click(case, case.window, "sidebar", ROW)
    time.sleep(5)
    assert case.alive(old) and case.installed() == "100", "the page could not stop the restart"
    assert case.call("dialog.list", window=case.window), "no leave prompt"
    case.call("input.key", window=case.window, chord="Escape")
    wait_until(lambda: not case.call("dialog.list", window=case.window), what="the closed prompt")
    assert case.row(), "the update no longer waits"
    case.call("tab.navigate", tab=tab, url=case.fixtures.url("p/other"))
    case.quit()
    case.wait_installed(200)
    time.sleep(3)
    assert not case.socket.exists() or not run("ps", "-axo", "command=").count(str(case.app)), "it started again"
    case.same_as(new)


def quit_during_download(case):
    new = start(case)
    case.server.slow = True
    case.open()
    case.about("downloading")
    case.quit()
    case.old_app_works()
    case.server.slow = False
    case.open()
    case.ready()
    case.quit()
    case.wait_installed(200)
    case.same_as(new)


def refused(case, state="failed"):
    case.open()
    case.about(state, timeout=180)
    assert not case.row()
    case.quit()
    case.old_app_works()


def damaged_archive(case):
    start(case)
    dmg = case.web / "update.dmg"
    with dmg.open("r+b") as file:
        file.seek(dmg.stat().st_size // 2)
        byte = file.read(1)[0]
        file.seek(-1, os.SEEK_CUR)
        file.write(bytes([byte ^ 1]))
    refused(case)


def wrong_key(case):
    start(case)
    case.resign_feed(seed="other")
    refused(case)


def wrong_signer(case):
    case.build(100, "install")
    case.publish(case.build(200, "new", signer="other"))
    refused(case)


def downgrade(case):
    case.build(100, "install")
    case.publish(case.build(50, "new"))
    refused(case, "up-to-date")
    case.resign_feed(lambda text: re.sub(">50<", ">200<", text))
    refused(case)


def read_only(case):
    """From a disk image About offers to move the app, and moves it."""
    app = case.build(100, "install")
    image, mount = case.root / "image.dmg", case.root / "mount"
    mount.mkdir()
    run("hdiutil", "create", "-volname", case.name, "-srcfolder", app.parent, "-format", "UDZO", image)
    run("hdiutil", "attach", "-readonly", "-nobrowse", "-noautoopen", "-mountpoint", mount, image)
    targets = [folder / app.name for folder in (Path("/Applications"), Path.home() / "Applications")]
    assert not any(target.exists() for target in targets)
    try:
        case.open(mount / app.name)
        case.about("move")
        old = case.pid
        panel_click(case, case.window, "about", ".update .update-primary")
        case.gone(old)
        case.connect()
        [target] = [target for target in targets if target.exists()]
        assert updater.manifest(target) == updater.manifest(app) and updater.signature_ok(target)
        assert str(target) in run("ps", "-p", str(case.pid), "-o", "command=")
        case.quit()
    finally:
        for target in targets:
            if target.exists():
                shutil.rmtree(target)
        subprocess.run(["hdiutil", "detach", "-force", str(mount)], capture_output=True)


FLOWS = [restart, restart_from_about, leave_prompt, quit_during_download, damaged_archive,
         wrong_key, wrong_signer, downgrade, read_only]


def no_update(case):
    """Control: the row and the ready state must not show without an update."""
    case.build(100, "install")
    case.publish(case.build(100, "new"))
    case.open()
    case.about("up-to-date")
    assert not case.row(), "the row shows without an update"
    case.quit()


def broken_refusal(case):
    """Control: the check behind every refusal must fail for a good update."""
    start(case)
    try:
        refused(case)
    except Exception:
        return
    raise AssertionError("`refused` passed for a good update")


CONTROLS = [no_update, broken_refusal]


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--app", type=Path, required=True)
    parser.add_argument("--sparkle", type=Path, required=True)
    parser.add_argument("--with-negative", action="store_true")
    parser.add_argument("flows", nargs="*")
    args = parser.parse_args()
    Browser.source = args.app.resolve()
    assert (Browser.source / SPARKLE).is_dir(), "package the app with --sparkle and --update-key"
    root = Path(tempfile.mkdtemp(prefix="open-update-flows-")).resolve()
    shared = updater.Shared(root, args.sparkle.resolve())
    failed = []
    try:
        for flow in FLOWS + (CONTROLS if args.with_negative else []):
            if args.flows and flow.__name__ not in args.flows:
                continue
            case = Browser(flow.__name__.replace("_", "-"), shared)
            try:
                flow(case)
                print(f"PASS {flow.__name__}", flush=True)
            except Exception:  # Report every flow.
                failed.append(flow.__name__)
                print(f"FAIL {flow.__name__}\n{traceback.format_exc()}", flush=True)
            finally:
                case.close(False)
    finally:
        shared.close()
        shutil.rmtree(root, ignore_errors=True)
        shutil.rmtree(Path.home() / "Library/Application Support/Open Update Test", ignore_errors=True)
    print(f"failed: {failed}" if failed else "all passed")
    return bool(failed)


if __name__ == "__main__":
    sys.exit(main())
