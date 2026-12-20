"""Check the installed desktop entry and real windows on an isolated X server."""
from pathlib import Path
import re
import struct
import subprocess
import sys

import gi

gi.require_version("GdkPixbuf", "2.0")
from gi.repository import GdkPixbuf, GioUnix

from backend_open import OpenSocketClient
from protocol import PROTOCOL_VERSION, ProtocolError, wait_until


def check_window(entry, root):
    tree = subprocess.check_output(["xwininfo", "-root", "-tree"], text=True)
    window = re.search(r'^\s*(0x[\da-f]+) .*"open-desktop"\)', tree, re.M)
    if not window:
        raise RuntimeError(tree)
    props = subprocess.check_output([
        "xprop", "-id", window[1], "-notype", "-f", "_NET_WM_ICON", "32c",
        "WM_CLASS", "_NET_WM_ICON"], text=True)
    wm_class, icon = props.split("\n", 1)
    if not wm_class.endswith(f', "{entry.get_startup_wm_class()}"'):
        raise RuntimeError(wm_class)
    # X11 stores ARGB words. Compare opaque pixels to avoid alpha rounding.
    words = list(map(int, icon.split(" = ", 1)[1].split(", ")))
    png = root / "usr/share/icons/hicolor/128x128/apps/open-desktop.png"
    image = GdkPixbuf.Pixbuf.new_from_file(str(png))
    if words[:2] != [128, 128] or len(words) < 2 + 128 ** 2:
        raise RuntimeError(f"Unexpected window icon size {words[:2]}")
    rgba = struct.iter_unpack("4B", image.get_pixels())
    opaque = 0
    for pixel, (red, green, blue, alpha) in zip(words[2:], rgba):
        if alpha != 255:
            continue
        opaque += 1
        if pixel != (0xff000000 | red << 16 | green << 8 | blue):
            raise RuntimeError("Window icon does not match the installed artwork")
    if not opaque:
        raise RuntimeError("Empty window icon")
    print(wm_class, "PASS 128px window icon", opaque, "opaque pixels")


def check_actions(client, entry):
    for action in ("new-window", "new-private-window"):
        before = {w["id"] for w in client.call("window.list")}
        entry.launch_action(action, None)
        window = wait_until(lambda: next((w for w in client.call("window.list")
                                          if w["id"] not in before), None), what=action)
        try:
            client.call("share.serialize_space", window=window["id"], space=window["active_space"])
        except ProtocolError as error:
            if action != "new-private-window" or error.data != {"reason": "private-window"}:
                raise
        else:
            if action == "new-private-window":
                raise RuntimeError("Private window action opened a regular window")
        print("PASS", action)


def verify_browser(root, mode):
    path = str(Path.home() / f"verify-{mode}.sock")
    browser = subprocess.Popen(["open-desktop", mode, "--no-first-run",
                                "--disable-background-networking", "--password-store=basic",
                                "--automation-socket=" + path])
    try:
        client = OpenSocketClient.wait_for(path, deadline_s=30)
        try:
            if client.call("hello").get("protocol") != PROTOCOL_VERSION:
                raise RuntimeError("Unexpected automation protocol")
            print("PASS installed launcher and socket", mode, PROTOCOL_VERSION)
            if mode == "--ozone-platform=x11":
                entry = GioUnix.DesktopAppInfo.new("open-desktop.desktop")
                if not entry or Path(entry.get_filename()) != root / "usr/share/applications/open-desktop.desktop":
                    raise RuntimeError("Installed desktop entry missing")
                wait_until(lambda: client.call("window.list"), what="first browser window")
                check_window(entry, root)
                check_actions(client, entry)
            client.call("app.quit")
        finally:
            client.close()
        if browser.wait(timeout=15):
            raise RuntimeError("Browser did not exit cleanly")
    finally:
        if browser.poll() is None:
            browser.terminate()
            browser.wait(timeout=10)


if __name__ == "__main__":
    for mode in ("--headless", "--ozone-platform=x11"):
        verify_browser(Path(sys.argv[1]), mode)
