"""Run P1 in a private Xvfb and D-Bus session. See prototype-p1.md for setup."""

import contextlib
import ctypes
import json
import os
import signal
import subprocess as sp
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from tempfile import TemporaryDirectory

import dbus
import websocket
from PIL import Image
from Xlib import XK, X, display
from Xlib.ext import xtest

sleep = time.sleep
OUT = Path(os.environ.get("OUT", ".re/proto-p1/final")).resolve()
CFT = Path(os.environ["CFT"]).resolve()
VARIANTS = {
    "A": [],
    "B": ["--enable-features=Webium"],
    "Bplus": ["--enable-features=Webium,SurfaceEmbed"],
    "Bguest": ["--enable-features=Webium", "--disable-features=SurfaceEmbed"],
}
COLORS = {"Alpha": "#50a5ea", "Beta": "#e69b54", "Drop": "#92c974"}


class Fixture(BaseHTTPRequestHandler):
    def do_GET(self):
        name = self.path.strip("/")
        if name not in COLORS:
            return self.send_error(404)
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.end_headers()
        self.wfile.write(
            f"""<!doctype html><title>{name}</title>
<style>body{{background:{COLORS[name]};font:24px sans-serif;margin:42px}}
a{{display:inline-block;padding:16px;background:white}}</style>
<h1>{name}</h1><a href="/Drop">Drag link</a>
<script>window.logEvents=[];
for(let t of ['dragstart','dragend','resize','click','focus','blur','keydown'])
addEventListener(t,e=>logEvents.push([t,e.clientX,e.clientY,e.dataTransfer?.dropEffect,e.key,e.isTrusted]));
</script>""".encode()
        )

    def log_message(self, *args):
        pass


class CDP:
    def __init__(self, url):
        self.ws = websocket.create_connection(url, suppress_origin=True, timeout=10)
        self.n = 0
        self.events = []

    def call(self, method, session=None, **params):
        self.n += 1
        msg = {"id": self.n, "method": method, "params": params}
        if session:
            msg["sessionId"] = session
        self.ws.send(json.dumps(msg))
        while True:
            reply = json.loads(self.ws.recv())
            if "id" not in reply:
                self.events.append(reply)
                continue
            if "error" in reply:
                raise RuntimeError((method, reply["error"]))
            return reply["result"]

    def targets(self):
        return self.call("Target.getTargets", filter=[{}])["targetInfos"]

    def attach(self, target):
        return self.call("Target.attachToTarget", targetId=target, flatten=True)["sessionId"]

    def js(self, session, expression):
        result = self.call(
            "Runtime.evaluate",
            session,
            expression=expression,
            returnByValue=True,
            awaitPromise=True,
        )
        if "exceptionDetails" in result:
            raise RuntimeError(result["exceptionDetails"])
        return result["result"].get("value")


class Screen:
    def __init__(self):
        self.d = display.Display()
        self.root = self.d.screen().root

    def shot(self, file):
        data = self.root.get_image(0, 0, 1280, 900, X.ZPixmap, 0xFFFFFFFF).data
        Image.frombytes("RGB", (1280, 900), data, "raw", "BGRX").save(file)

    def pixel(self, x, y):
        data = self.root.get_image(x, y, 1, 1, X.ZPixmap, 0xFFFFFFFF).data
        return "#" + data[2::-1].hex()

    def move(self, x, y):
        xtest.fake_input(self.d, X.MotionNotify, x=x, y=y)
        self.d.sync()

    def button(self, down):
        xtest.fake_input(self.d, X.ButtonPress if down else X.ButtonRelease, 1)
        self.d.sync()

    def click(self, x, y):
        self.move(x, y)
        self.button(True)
        self.button(False)

    def key(self, *keys):
        codes = [self.d.keysym_to_keycode(XK.string_to_keysym(k)) for k in keys]
        assert all(codes)
        for c in codes:
            xtest.fake_input(self.d, X.KeyPress, c)
        for c in codes[::-1]:
            xtest.fake_input(self.d, X.KeyRelease, c)
        self.d.sync()
        sleep(0.09)


def tree(bus, name="org.a11y.atspi.Registry", path="/org/a11y/atspi/accessible/root", depth=0):
    iface = "org.a11y.atspi.Accessible"
    obj = bus.get_object(name, path, introspect=False)
    a = dbus.Interface(obj, iface)
    role = str(a.GetRoleName())
    state = int(a.GetState()[0])
    label = str(obj.Get(iface, "Name", dbus_interface="org.freedesktop.DBus.Properties"))
    rect = None
    if role not in ("desktop frame", "application"):
        rect = list(
            map(int, obj.GetExtents(dbus.UInt32(0), dbus_interface="org.a11y.atspi.Component"))
        )
    value = None
    if role in ("entry", "combo box") and state & (1 << 12):
        with contextlib.suppress(dbus.DBusException):
            value = str(
                obj.GetText(dbus.Int32(0), dbus.Int32(-1), dbus_interface="org.a11y.atspi.Text")
            )
    yield {
        "text": value,
        "depth": depth,
        "role": role,
        "name": label,
        "rect": rect,
        "focused": bool(state & (1 << 12)),
        "selected": bool(state & (1 << 23)),
        "selectable": bool(state & (1 << 22)),
    }
    for child, p in a.GetChildren():
        yield from tree(bus, child, p, depth + 1)


DEEP = """function all(root=document){
  return Array.from(root.querySelectorAll('*')).flatMap(e=>
    [e,...e.shadowRoot ? all(e.shadowRoot) : []])
}
function rect(e){const {x,y,width,height}=e.getBoundingClientRect();
return [x,y,width,height].map(Math.round)}
function focused(root=document){
 const el=root.activeElement;
 return el?[el.localName+'#'+el.id,...el.shadowRoot ? focused(el.shadowRoot) : []]:[]
}
"""


def probe(c, bus, x, out, url, variant, mode):
    sleep(1)
    targets = c.targets()
    from measure import drag, focus, memory, overlay, repeat_edit, switches

    ids = {t["title"]: t["targetId"] for t in targets if t["type"] == "page"}
    sessions = {k: c.attach(v) for k, v in ids.items()}
    shell = next(
        (
            c.attach(t["targetId"])
            for t in targets
            if t["type"] == "browser_ui" and t["url"] == "chrome://webui-browser/"
        ),
        None,
    )

    def native():
        for retry in range(4):
            try:
                return list(tree(bus))
            except dbus.DBusException:
                if retry == 3:
                    raise
                sleep(0.1)

    def save(name, data):
        (out / (name + ".json")).write_text(json.dumps(data, indent=2))

    print(variant, ids, shell)
    save("info", {"version": c.call("Browser.getVersion"), "targets": targets})
    x.shot(out / "initial.png")
    ax = native()
    save("native", ax)
    for k, s in {**sessions, "shell": shell}.items():
        if s:
            save(k, c.call("Accessibility.getFullAXTree", s))
    src = next(a["rect"] for a in ax if a["role"] == "link" and a["name"] == "Drag link")
    if shell:
        dom = c.js(
            shell,
            "(()=>{"
            + DEEP
            + """return all().filter(e=>e.localName.includes('tab') ||
            ['embed','iframe','content-region'].includes(e.localName)).map(e=>[e.localName,e.id,rect(e),e.getAttribute('type'),e.tabIndex,e.tabData?.title])})()""",
        )
        save("dom", dom)
        dest = next(a[2] for a in dom if a[0] == "webui-browser-tab" and a[5] == "Beta")
    else:
        dest = next(a["rect"] for a in ax if a["role"] == "page tab" and a["name"] == "Beta")
    assert (shell is None) == (variant == "A"), "Unexpected UI host"
    if shell:
        tag = "iframe" if variant == "Bguest" else "embed"
        assert (
            len(
                [
                    d
                    for d in dom
                    if d[0] == tag
                    and (tag == "iframe" or d[3] == "application/x-chromium-surface-embed")
                ]
            )
            == 2
        )
    else:
        tabs = [a["rect"] for a in ax if a["role"] == "page tab"]
        assert len(tabs) == 2 and tabs[0][0] == tabs[1][0] and tabs[0][1] != tabs[1][1]
    if mode.startswith("flows/drop-"):
        save("drag", [drag(c, x, out, sessions, src, dest, True)])
        return
    if mode == "pss":
        for count in (1, 3):
            if count == 3:
                for _ in range(2):
                    c.call("Target.createTarget", url=url + "Alpha", newWindow=True)
                    sleep(0.7)
            m = memory(c, out, count)
            save("memory-" + str(count), m)
            print(m)
            assert len(set(m["windows"])) == count
            assert len(m["markers"]) == (count if shell else 0)
        return
    if mode == "switch":
        times = switches(c, x, out, ids, COLORS)
        save("times", times)
        print(times["n"], times["percentiles"])
        return
    c.call("Target.activateTarget", targetId=ids["Beta"])
    sleep(0.4)
    save("beta-native", native())
    x.shot(out / "beta.png")
    c.call("Target.activateTarget", targetId=ids["Alpha"])
    sleep(0.3)
    save("focus", focus(c, x, out, sessions, shell, native, DEEP))
    c.call("Target.activateTarget", targetId=ids["Alpha"])
    sleep(0.3)
    x.click(800, 500)
    sleep(0.2)
    edits = repeat_edit(c, x, sessions["Alpha"], shell, native, DEEP)
    save("edits", edits)
    print("address edits", sum(e["value"] == "z" for e in edits))
    x.click(800, 500)
    sleep(0.25)
    if shell:
        hits = overlay(c, x, out, shell, sessions["Alpha"])
        print("overlay", len(hits["shell"]), sum(e[0] == "click" for e in hits["page"]))
        save("overlay", hits)
    trials = []
    for i in range(20):
        dragged = drag(c, x, out, sessions, src, dest, i == 0)
        trials.append(dragged)
        save("drag", trials)
        # Closing the new tab can disconnect CDP with guest contents.
        # Repeat in fresh two-tab windows rather than relying on that reset.
        if variant == "Bguest":
            return
        pages = dragged["targets"]
        if pages.get(ids["Alpha"]) != url + "Alpha":
            raise RuntimeError("Source tab navigated")
        for target in pages.keys() - set(ids.values()):
            c.call("Target.closeTarget", targetId=target)
        if pages.get(ids["Beta"]) != url + "Beta":
            c.call("Page.navigate", sessions["Beta"], url=url + "Beta")
        # Target.closeTarget acknowledges the request before the old selection settles.
        for attempt in range(10):
            live = {t["targetId"]: t["url"] for t in c.targets() if t["type"] == "page"}
            if live == {v: url + k for k, v in ids.items()}:
                c.call("Target.activateTarget", targetId=ids["Alpha"])
                sleep(0.35)
                if x.pixel(800, 500) == COLORS["Alpha"]:
                    break
            sleep(0.1)
        else:
            x.shot(out / "reset-failed.png")
            raise RuntimeError(f"Could not restore Alpha after drag {i + 1}: {live}")
    print("drops on Beta", sum(t["targets"].get(ids["Beta"]) == url + "Drop" for t in trials))


@contextlib.contextmanager
def process(args, **kw):
    proc = sp.Popen(args, **kw)
    try:
        yield proc
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(4)
            except sp.TimeoutExpired:
                proc.kill()
                proc.wait()


def run(variant, mode):
    out = OUT / variant / mode
    out.mkdir(parents=True, exist_ok=True)
    with contextlib.ExitStack() as stack:
        home = Path(stack.enter_context(TemporaryDirectory(prefix="p1-")))
        stack.callback(reap)
        os.environ.update(HOME=str(home), XDG_RUNTIME_DIR=str(home), ACCESSIBILITY_ENABLED="1")
        log = stack.enter_context((out / "launch.log").open("wb"))

        def start(*args):
            return stack.enter_context(process(args, stdout=sp.PIPE, stderr=log))

        xvfb = start(
            "Xvfb", "-displayfd", "1", "-screen", "0", "1280x900x24", "-nolisten", "tcp", "-noreset"
        )
        os.environ["DISPLAY"] = ":" + str(int(xvfb.stdout.readline()))
        daemon = start("dbus-daemon", "--session", "--nofork", "--print-address=1")
        address = daemon.stdout.readline().strip().decode()
        os.environ.update(DBUS_SESSION_BUS_ADDRESS=address, AT_SPI_BUS_ADDRESS=address)
        bus = dbus.bus.BusConnection(address)
        stack.callback(bus.close)
        start(os.environ.get("REGISTRY", "/usr/libexec/at-spi2-registryd"))
        x = Screen()
        stack.callback(x.d.close)
        server = stack.enter_context(HTTPServer(("127.0.0.1", 0), Fixture))
        thread = threading.Thread(target=server.serve_forever)
        thread.start()
        stack.callback(thread.join)
        stack.callback(server.shutdown)
        url = f"http://127.0.0.1:{server.server_port}/"
        profile = home / "profile"
        (profile / "Default").mkdir(parents=True)
        prefs = (
            {"vertical_tabs": {"enabled": True, "collapsed_state": False}} if variant == "A" else {}
        )
        (profile / "Default" / "Preferences").write_text(json.dumps(prefs))
        p = start(
            str(CFT),
            "--user-data-dir=" + str(profile),
            "--no-first-run",
            "--no-default-browser-check",
            "--remote-debugging-port=0",
            "--disable-background-networking",
            "--disable-sync",
            "--force-renderer-accessibility=complete",
            "--window-position=0,0",
            "--window-size=1200,840",
            "--ozone-platform=x11",
            *VARIANTS[variant],
            url + "Alpha",
            url + "Beta",
        )
        port = profile / "DevToolsActivePort"
        for _ in range(200):
            if port.exists() and len(port.read_text().splitlines()) == 2:
                break
            if p.poll() is not None:
                raise RuntimeError("Launch failed, see " + str(out / "launch.log"))
            sleep(0.05)
        num, path = port.read_text().splitlines()
        c = CDP("ws://127.0.0.1:" + num + path)
        try:
            probe(c, bus, x, out, url, variant, mode)
        finally:
            with contextlib.suppress(Exception):
                c.call("Browser.close")
                p.wait(4)
            c.ws.close()


def reap():
    for attempt in range(60):
        try:
            while os.waitpid(-1, os.WNOHANG)[0]:
                pass
        except ChildProcessError:
            break
        if attempt in (20, 40):
            children = Path("/proc/thread-self/children").read_text().split()
            for pid in children:
                with contextlib.suppress(ProcessLookupError):
                    os.kill(int(pid), signal.SIGTERM if attempt == 20 else signal.SIGKILL)
        sleep(0.05)
    else:
        raise RuntimeError("Unreaped child")


if __name__ == "__main__":
    # Reap helpers that double-fork, including Crashpad.
    if ctypes.CDLL(None).prctl(36, 1, 0, 0, 0) != 0:
        raise RuntimeError("Unable to set child subreaper")
    for mode in os.environ.get("MODES", "pss switch flows").split():
        assert mode in ("pss", "switch", "flows")
        for variant in sys.argv[1:] or VARIANTS:
            run(variant, mode)
            if variant == "Bguest" and mode == "flows":
                for trial in range(2, 21):
                    run(variant, f"flows/drop-{trial:02}")
