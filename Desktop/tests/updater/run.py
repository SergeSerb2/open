#!/usr/bin/env python3
"""Update a small signed app for real, with throwaway keys and local feeds.

The app contains the browser's own updater_sparkle.mm, and Sparkle is embedded
and signed with embed-sparkle.sh, in the same nested place as in the browser.
Runs on macOS, also over ssh to a logged-in session. It opens no window, reads
no real key and removes everything that it made.

usage: run.py --sparkle Sparkle-2.10.1.tar.xz [--keep] [CASE ...]
"""

import argparse
import concurrent.futures
import hashlib
import http.server
import json
import os
import plistlib
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
import traceback
from pathlib import Path

HERE = Path(__file__).resolve().parent
DESKTOP = HERE.parent.parent
TOOLS = DESKTOP / "tools/installers/mac"
(OFF, IDLE, CHECKING, AVAILABLE, DOWNLOADING, PREPARING, READY, UP_TO_DATE, OFFLINE, FAILED,
 NEEDS_MOVE, DAMAGED) = range(12)
INNER = "Contents/Frameworks/Core.framework/Versions/A/Frameworks/Sparkle.framework"


def run(*command, **options):
    result = subprocess.run([str(part) for part in command], capture_output=True, text=True, **options)
    if result.returncode:
        raise RuntimeError(f"{' '.join(map(str, command))}\n{result.stdout}{result.stderr}")
    return result.stdout


# macOS refuses some disk image commands while another one runs. The lock orders
# ours. Sparkle's installers in the other cases mount images too, so repeat.
IMAGES = threading.Lock()


def run_image(*command):
    for attempt in range(10):
        try:
            return run(*command)
        except RuntimeError as error:
            if attempt == 9 or "hdiutil" not in str(error):
                raise
            print(f"  macOS refused a disk image command: {str(error).strip().splitlines()[-1][:300]}")
            time.sleep(1)


def signature_ok(app):
    return subprocess.run(["codesign", "--verify", "--deep", "--strict", str(app)],
                          capture_output=True).returncode == 0


def manifest(root):
    entries = {}
    for base, folders, files in os.walk(root):
        for name in folders + files:
            path = Path(base, name)
            if path.is_symlink():
                value = os.readlink(path)
            elif path.is_dir():
                value = "folder"
            else:
                value = hashlib.sha256(path.read_bytes()).hexdigest() + oct(path.stat().st_mode & 0o777)
            entries[str(path.relative_to(root))] = value
    return entries


class Shared:
    """Built once: the two code signers, the keys and the unsigned app."""

    def __init__(self, root, sparkle):
        self.root, self.sparkle = root, sparkle
        self.bin = root / "sparkle"
        self.bin.mkdir()
        run("tar", "-xf", sparkle, "-C", self.bin)
        self.public = {}
        for name in ("ours", "other"):
            self.public[name] = run("xcrun", "swift", TOOLS / "ed25519.swift", "new",
                                    root / f"{name}.seed").strip()
        self.keychain = root / "test.keychain-db"
        self.search = [line.strip().strip('"') for line in
                       run("security", "list-keychains", "-d", "user").splitlines()]
        run("security", "create-keychain", "-p", "test", self.keychain)
        run("security", "set-keychain-settings", self.keychain)
        run("security", "unlock-keychain", "-p", "test", self.keychain)
        self.identity = {}
        for name in ("ours", "other"):
            config = root / f"{name}.cnf"
            config.write_text("[req]\ndistinguished_name=dn\nx509_extensions=ext\nprompt=no\n"
                              f"[dn]\nCN=Open update test {name}\n[ext]\n"
                              "keyUsage=critical,digitalSignature\nextendedKeyUsage=critical,codeSigning\n")
            pem, cert, p12 = (root / f"{name}.{kind}" for kind in ("pem", "crt", "p12"))
            run("/usr/bin/openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "2",
                "-config", config, "-keyout", pem, "-out", cert)
            run("/usr/bin/openssl", "pkcs12", "-export", "-inkey", pem, "-in", cert,
                "-out", p12, "-passout", "pass:test")
            run("security", "import", p12, "-k", self.keychain, "-P", "test", "-T", "/usr/bin/codesign")
            der = subprocess.run(["/usr/bin/openssl", "x509", "-in", cert, "-outform", "DER"],
                                 capture_output=True, check=True).stdout
            self.identity[name] = hashlib.sha1(der).hexdigest().upper()
        run("security", "set-key-partition-list", "-S", "apple-tool:,apple:", "-s", "-k", "test", self.keychain)

        # Only an Apple certificate has a team, and library validation wants one.
        self.entitlements = root / "entitlements.plist"
        self.entitlements.write_bytes(plistlib.dumps({"com.apple.security.cs.disable-library-validation": True}))
        self.template = root / "template.app"
        core = self.template / "Contents/Frameworks/Core.framework"
        (core / "Versions/A/Resources").mkdir(parents=True)
        (self.template / "Contents/MacOS").mkdir()
        include = root / "include"
        include.mkdir()
        (include / "open").symlink_to(DESKTOP / "src/open")
        # The warnings that Chromium's build turns into errors.
        run("xcrun", "clang++", "-std=c++20", "-fobjc-arc", "-Wall", "-Wextra", "-Werror",
            "-Wno-unused-parameter", "-Wshadow", "-Wimplicit-retain-self",
            "-Wobjc-missing-property-synthesis", "-Wobjc-property-assign-on-object-type",
            "-Wunsafe-buffer-usage", "-Wshorten-64-to-32", "-Wextra-semi", "-Wimplicit-fallthrough",
            "-Wunreachable-code-aggressive", "-Wthread-safety", "-mmacosx-version-min=13.0", "-dynamiclib",
            f"-I{include}", f"-I{DESKTOP / 'src/open/third_party'}",
            DESKTOP / "src/open/updater_sparkle.mm", HERE / "app.mm",
            "-framework", "AppKit", "-framework", "Security", "-framework", "ServiceManagement",
            "-install_name", "@rpath/Core.framework/Versions/A/Core", "-o", core / "Versions/A/Core")
        (core / "Versions/Current").symlink_to("A")
        for name in ("Core", "Resources"):  # Like Chromium, no link for Frameworks.
            (core / name).symlink_to(f"Versions/Current/{name}")
        (core / "Versions/A/Resources/Info.plist").write_bytes(plistlib.dumps(
            {"CFBundleIdentifier": "io.github.sergeserb2.opendesktop.test.core",
             "CFBundleExecutable": "Core", "CFBundlePackageType": "FMWK", "CFBundleVersion": "1"}))
        main = root / "main.c"
        main.write_text("int TestMain(void);\nint main(void) { return TestMain(); }\n")
        run("xcrun", "clang", "-mmacosx-version-min=13.0", main, core / "Versions/A/Core",
            "-rpath", "@executable_path/../Frameworks", "-o", self.template / "Contents/MacOS/Test")
        # codesign finds an identity only on the search list. close() restores it.
        run("security", "list-keychains", "-d", "user", "-s", *self.search, self.keychain)

    def close(self):
        run("security", "list-keychains", "-d", "user", "-s", *self.search)
        run("security", "delete-keychain", self.keychain)


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, folder):
        self.folder, self.slow, self.requests = folder, False, []
        super().__init__(("127.0.0.1", 0), Handler)
        threading.Thread(target=self.serve_forever, daemon=True).start()


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def do_GET(self):
        self.server.requests.append((self.path, dict(self.headers)))
        file = self.server.folder / self.path.lstrip("/")
        if not file.is_file():
            return self.send_error(404)
        body = file.read_bytes()
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        try:
            step = 65536 if self.server.slow else len(body)
            for start in range(0, len(body), step):
                self.wfile.write(body[start:start + step])
                if self.server.slow:
                    time.sleep(0.2)
        except OSError:
            pass


class Case:
    def __init__(self, name, shared):
        self.name, self.shared = name, shared
        self.root = shared.root / name
        self.web = self.root / "web"
        self.web.mkdir(parents=True)
        self.server = Server(self.web)
        self.id = f"io.github.sergeserb2.opendesktop.test.{name}"
        self.app = self.root / "install" / f"Open Update Test {name}.app"
        self.pids = set()

    def build(self, build, folder, signer="ours", before_archive=None):
        app = self.root / folder / self.app.name
        app.parent.mkdir(exist_ok=True)
        run("ditto", self.shared.template, app)
        (app / "Contents/Info.plist").write_bytes(plistlib.dumps({
            "CFBundleIdentifier": self.id, "CFBundleName": self.app.stem, "CFBundleExecutable": "Test",
            "CFBundlePackageType": "APPL", "CFBundleVersion": str(build),
            "CFBundleShortVersionString": "160.0.8195.19", "OpenDesktopVersion": f"0.{build}.0",
            "LSMinimumSystemVersion": "13.0", "LSUIElement": True, "TestDir": str(self.root),
            "NSAppTransportSecurity": {"NSAllowsLocalNetworking": True},
            "SUFeedURL": f"http://127.0.0.1:{self.server.server_port}/appcast.xml",
            "SUPublicEDKey": self.shared.public["ours"], "SUEnableAutomaticChecks": True,
            "SURequireSignedFeed": True, "SUVerifyUpdateBeforeExtraction": True}))
        identity = self.shared.identity[signer]
        run(TOOLS / "embed-sparkle.sh", self.shared.sparkle,
            app / "Contents/Frameworks/Core.framework/Versions/A/Frameworks", identity, "--timestamp=none")
        run("codesign", "--force", "--sign", identity, "--timestamp=none", "--options", "runtime",
            app / "Contents/Frameworks/Core.framework")
        run("codesign", "--force", "--sign", identity, "--timestamp=none", "--options", "runtime",
            "--entitlements", self.shared.entitlements, app)
        assert signature_ok(app)
        return app

    def publish(self, app, security=False, feed_signer="ours"):
        folder = self.root / "dmg"
        shutil.rmtree(folder, ignore_errors=True)
        folder.mkdir()
        run("ditto", app, folder / app.name)
        dmg = self.web / "update.dmg"
        dmg.unlink(missing_ok=True)
        with IMAGES:
            run_image("hdiutil", "create", "-volname", self.name, "-srcfolder", folder, "-format", "UDZO", dmg)
            run_image(sys.executable, TOOLS / "appcast.py", "--archive", dmg,
                "--url", f"http://127.0.0.1:{self.server.server_port}/update.dmg",
                "--notes-url", "https://example.com/notes", "--out", self.web / "appcast.xml",
                "--sparkle-bin", self.shared.bin / "bin", "--ed-key-file", self.shared.root / "ours.seed",
                *(["--security"] if security else []))

    def resign_feed(self, change=lambda text: text, seed="ours"):
        """Edit a signed feed and sign it again, as an attacker or a mistake could."""
        feed = self.web / "appcast.xml"
        old = re.sub(r"<!-- sparkle-sign.*?-->", "", feed.read_text(), flags=re.S)
        new = change(old)
        assert "<enclosure" in new and (seed != "ours" or new != old), "the feed did not change as planned"
        feed.write_text(new)
        run(self.shared.bin / "bin/sign_update", "--ed-key-file", self.shared.root / f"{seed}.seed", feed)

    def log(self):
        file = self.root / "log"
        lines = file.read_text().splitlines() if file.exists() else []
        entries = [json.loads(line) for line in lines]
        self.pids |= {entry["pid"] for entry in entries}
        return entries

    def wait(self, accept, what, timeout=30):
        limit = time.monotonic() + timeout
        while time.monotonic() < limit:
            for entry in self.log():
                if accept(entry):
                    return entry
            time.sleep(0.05)
        raise AssertionError(f"no {what}; log: {self.log()[-6:]}")

    def phase(self, phase, build=100, **options):
        return self.wait(lambda e: e.get("phase") == phase and e["build"] == str(build),
                         f"phase {phase} in build {build}", **options)

    def open(self, app=None):
        (self.root / "log").unlink(missing_ok=True)
        run("open", "-g", "-n", app or self.app)
        self.wait(lambda e: e.get("started"), "start", timeout=20)

    def command(self, text):
        temporary = self.root / "command.new"
        temporary.write_text(text)
        temporary.rename(self.root / "command")

    def trigger(self, phase, count, command):
        """Run `command` when the app gets into `phase` for the `count`-th time."""
        (self.root / "trigger").write_text(json.dumps({"phase": phase, "count": count, "command": command}))

    def starts(self):
        """The builds that started since open(), after a time for one start too many."""
        self.wait_no_installer()
        time.sleep(3)
        return [entry["build"] for entry in self.log() if entry.get("started")]

    def locked(self):
        return "group:everyone deny delete" in run("ls", "-lde", self.app)

    def exit(self, text):
        self.command(text)
        return self.exited()

    def exited(self):
        entry = self.wait(lambda e: "exit" in e, "exit")
        self.gone(entry["pid"])
        return entry

    @staticmethod
    def alive(pid):
        return subprocess.run(["ps", "-p", str(pid)], capture_output=True).returncode == 0

    def gone(self, pid):
        limit = time.monotonic() + 15
        while self.alive(pid):
            assert time.monotonic() < limit, f"process {pid} stays"
            time.sleep(0.05)

    def installed(self):
        return plistlib.loads((self.app / "Contents/Info.plist").read_bytes())["CFBundleVersion"]

    def wait_installed(self, build):
        limit = time.monotonic() + 30
        while self.installed() != str(build):
            assert time.monotonic() < limit, f"build {self.installed()} stays"
            time.sleep(0.1)

    def installers(self):
        """The Autoupdate processes of this case."""
        return [int(line.split()[0]) for line in run("ps", "-axo", "pid=,command=").splitlines()
                if "Autoupdate" in line and self.id in line]

    def wait_no_installer(self):
        limit = time.monotonic() + 30
        while self.installers():
            assert time.monotonic() < limit, self.installers()
            time.sleep(0.1)

    def same_as(self, app):
        """The installed app is valid at every depth and equals the published one."""
        assert signature_ok(self.app)
        for part in ("Autoupdate", "Updater.app", "XPCServices/Downloader.xpc", "XPCServices/Installer.xpc"):
            run("codesign", "--verify", "--strict", self.app / INNER / "Versions/B" / part)
        assert manifest(self.app) == manifest(app)

    def old_app_works(self):
        self.wait_no_installer()
        assert self.installed() == "100"
        assert signature_ok(self.app)
        self.open()
        self.exit("quit")

    def staged(self):
        cache = Path.home() / "Library/Caches" / self.id / "org.sparkle-project.Sparkle/Installation"
        [app] = cache.glob("*/*/*.app")
        return app

    def kill_apps(self):
        self.log()
        for pid in self.pids:
            if self.alive(pid):
                os.kill(pid, signal.SIGKILL)

    def close(self, keep):
        self.kill_apps()
        for pid in self.installers():
            os.kill(pid, signal.SIGKILL)
        self.server.shutdown()
        subprocess.run(["defaults", "delete", self.id], capture_output=True)
        # That leaves an empty file.
        (Path.home() / "Library/Preferences" / f"{self.id}.plist").unlink(missing_ok=True)
        for folder in ("Caches", "HTTPStorages"):
            shutil.rmtree(Path.home() / "Library" / folder / self.id, ignore_errors=True)
        if not keep:
            if self.app.exists():
                run("chmod", "-N", self.app)  # Nobody can delete a locked app.
            shutil.rmtree(self.root)


def start(case, **publish):
    case.build(100, "install")
    new = case.build(200, "new")
    case.publish(new, **publish)
    return new


def restart(case):
    new = start(case, security=True)
    case.open()
    ready = case.phase(READY)
    assert ready["version"] == "0.200.0" and ready["security"] and ready["readySince"] > 0, ready
    old = ready["pid"]
    assert case.exit("restart")["handedOver"], "Sparkle did not take over"
    fresh = case.wait(lambda e: e.get("started") and e["build"] == "200", "relaunch")
    assert fresh["pid"] != old and Path(fresh["path"]).samefile(case.app)
    case.phase(UP_TO_DATE, 200)
    case.same_as(new)
    case.exit("quit")
    for path, headers in case.server.requests:
        assert "?" not in path and headers["User-Agent"] == "Open Desktop", (path, headers)


def quit_installs(case):
    new = start(case)
    case.open()
    case.phase(READY)
    assert not case.exit("quit")["handedOver"]
    case.wait_installed(200)
    case.wait_no_installer()
    case.same_as(new)
    assert all(entry["build"] == "100" for entry in case.log()), "it started again by itself"


def quit_during_download(case):
    new = start(case)
    case.server.slow = True
    case.open()
    case.phase(DOWNLOADING)
    case.exit("quit")
    case.old_app_works()
    case.server.slow = False
    case.open()
    case.phase(READY)
    case.exit("quit")
    case.wait_installed(200)
    case.same_as(new)


def crash_when_ready(case):
    new = start(case)
    case.open()
    os.kill(case.phase(READY)["pid"], signal.SIGKILL)
    case.wait_installed(200)
    case.same_as(new)


def damaged_archive(case):
    start(case)
    dmg = case.web / "update.dmg"
    data = bytearray(dmg.read_bytes())
    data[len(data) // 2] ^= 1
    dmg.write_bytes(data)
    case.open()
    case.phase(DOWNLOADING)
    case.phase(FAILED)
    case.exit("quit")
    case.old_app_works()


def wrong_archive_key(case):
    start(case)
    signature = run(case.shared.bin / "bin/sign_update", "--ed-key-file",
                    case.shared.root / "other.seed", "-p", case.web / "update.dmg").strip()
    case.resign_feed(lambda text: re.sub(r'edSignature="[^"]+"', f'edSignature="{signature}"', text))
    case.open()
    case.phase(DOWNLOADING)
    case.phase(FAILED)
    case.exit("quit")
    case.old_app_works()


def wrong_feed_key(case):
    start(case)
    case.resign_feed(seed="other")
    case.open()
    case.phase(FAILED)
    assert [path for path, _ in case.server.requests] == ["/appcast.xml"], "it downloaded the archive"
    case.exit("quit")
    case.old_app_works()


def wrong_signer(case):
    """The right update keys, but the app belongs to another signing identity."""
    case.build(100, "install")
    case.publish(case.build(200, "new", signer="other"))
    case.open()
    case.phase(PREPARING)
    case.phase(FAILED)
    case.exit("quit")
    case.old_app_works()


def downgrade(case):
    case.build(100, "install")
    case.publish(case.build(50, "new"))
    case.open()
    case.phase(UP_TO_DATE)
    # A feed that claims build 200 for the old app.
    case.resign_feed(lambda text: text.replace(">50<", ">200<"))
    case.command("check")
    case.phase(DOWNLOADING)
    case.phase(FAILED)
    case.exit("quit")
    case.old_app_works()


def break_updater_app(app):
    """The damage of imputnet/helium-macos issue 339: the seal of Updater.app."""
    folder = app / INNER / "Versions/B/Updater.app/Contents/Resources"
    folder.mkdir()
    (folder / "extra").write_text("x")


def tamper_while_waiting(case):
    """Something cleans the cache folder while the update waits for the exit."""
    start(case)
    case.open()
    case.phase(READY)
    break_updater_app(case.staged())
    case.exit("quit")
    case.old_app_works()


def start_damaged(case):
    """A validly signed archive whose nested Updater.app was already broken."""
    case.build(100, "install")
    new = case.build(200, "new")
    case.publish(new)
    break_updater_app(new)
    with IMAGES:
        folder = case.root / "dmg"
        shutil.rmtree(folder)
        folder.mkdir()
        run("ditto", new, folder / new.name)
        dmg = case.web / "update.dmg"
        dmg.unlink()
        run_image("hdiutil", "create", "-volname", case.name, "-srcfolder", folder, "-format", "UDZO", dmg)
    signature = run(case.shared.bin / "bin/sign_update", "--ed-key-file",
                    case.shared.root / "ours.seed", "-p", dmg).strip()
    case.resign_feed(lambda text: re.sub(r'length="[0-9]+"', f'length="{dmg.stat().st_size}"', re.sub(
        r'edSignature="[^"]+"', f'edSignature="{signature}"', text)))


def damaged_inside(case):
    start_damaged(case)
    case.open()
    case.phase(PREPARING)
    case.phase(FAILED)
    case.exit("quit")
    case.old_app_works()


def refused_for_good(case):
    """The old app stays, and the next check opens the lock but skips the update."""
    case.wait_no_installer()
    assert case.installed() == "100", "the refused update is installed"
    assert case.locked()
    old = manifest(case.app)
    case.open()
    limit = time.monotonic() + 30
    while case.locked():
        assert time.monotonic() < limit, "the app stays locked"
        time.sleep(0.1)
    case.exit("quit")
    case.old_app_works()
    assert manifest(case.app) == old


def quit_verifying_damaged(case):
    """The second PREPARING: Sparkle's installer is armed, our check starts."""
    start_damaged(case)
    case.trigger(PREPARING, 2, "quit")
    case.open()
    case.exited()
    refused_for_good(case)


def restart_verifying_damaged(case):
    start_damaged(case)
    case.trigger(PREPARING, 2, "restart")
    case.open()
    assert not case.exited()["handedOver"]
    assert case.starts() == ["100", "100"], case.log()
    case.exit("quit")
    case.old_app_works()


def crash_verifying_damaged(case):
    start_damaged(case)
    case.trigger(PREPARING, 2, "crash")
    case.open()
    case.exited()
    case.wait_no_installer()
    assert case.installed() == "100", "an update that nobody verified is installed"
    assert case.locked()
    case.open()  # It tries once more and then refuses.
    case.phase(PREPARING)
    case.phase(FAILED)
    case.exit("quit")
    refused_for_good(case)


def quit_verifying(case):
    """A good update installs also if the person quits during the check."""
    new = start(case)
    case.trigger(PREPARING, 2, "quit")
    case.open()
    case.exited()
    case.wait_installed(200)
    case.wait_no_installer()
    case.same_as(new)
    assert not case.locked()


def crash_verifying(case):
    """Nobody verified it, so it must not install. The next start gets it."""
    new = start(case)
    case.trigger(PREPARING, 2, "crash")
    case.open()
    case.exited()
    case.wait_no_installer()
    assert case.installed() == "100", "an update that nobody verified is installed"
    assert case.locked()
    case.open()
    case.phase(READY)
    assert not case.locked()
    case.exit("quit")
    case.wait_installed(200)
    case.same_as(new)


def quit_refusing(case):
    start_damaged(case)
    case.trigger(FAILED, 1, "quit")
    case.open()
    case.exited()
    refused_for_good(case)


def crash_refusing(case):
    start_damaged(case)
    case.trigger(FAILED, 1, "crash")
    case.open()
    case.exited()
    refused_for_good(case)


def restart_tampered(case):
    start(case)
    case.open()
    case.phase(READY)
    break_updater_app(case.staged())
    assert not case.exit("restart")["handedOver"]
    assert case.starts() == ["100", "100"], case.log()
    case.exit("quit")
    case.old_app_works()


def slow_answer(case):
    """Sparkle's installer answers after 4 seconds: Sparkle starts the app."""
    new = start(case)
    case.open()
    case.phase(READY)
    [installer] = case.installers()
    os.kill(installer, signal.SIGSTOP)
    case.command("restart")
    time.sleep(4)
    os.kill(installer, signal.SIGCONT)
    assert case.exited()["handedOver"]
    case.wait(lambda e: e.get("started") and e["build"] == "200", "relaunch")
    assert case.starts() == ["100", "200"], case.log()
    case.same_as(new)
    case.exit("quit")


def no_answer(case):
    """Sparkle's installer hangs: the caller starts the old app, once."""
    new = start(case)
    case.open()
    first = case.phase(READY)["pid"]
    [installer] = case.installers()
    os.kill(installer, signal.SIGSTOP)
    assert not case.exit("restart")["handedOver"]
    assert case.starts() == ["100", "100"], case.log()
    [second] = {entry["pid"] for entry in case.log()} - {first}
    assert case.alive(second) and case.installed() == "100"
    # The old app gets the update again, and this time all goes well.
    case.wait(lambda e: e.get("phase") == READY and e["pid"] == second, "the update once more")
    case.command("restart")
    assert case.wait(lambda e: "exit" in e and e["pid"] == second, "second exit")["handedOver"]
    case.phase(UP_TO_DATE, 200)
    case.same_as(new)
    case.exit("quit")


def reopen_at_once(case):
    """The person quits with a ready update and opens the app during the swap."""
    new = start(case)
    case.open()
    old = manifest(case.app)
    case.phase(READY)
    case.exit("quit")
    case.open()
    case.wait_no_installer()
    assert signature_ok(case.app)
    if case.installed() == "100":  # The new process was first. Nothing swaps under it.
        assert manifest(case.app) == old
        assert {entry["build"] for entry in case.log()} == {"100"}
        case.wait(lambda e: e.get("phase") in (FAILED, READY), "end of the first check")
        case.command("check")
        case.phase(READY)
        assert case.exit("restart")["handedOver"]
    case.phase(UP_TO_DATE, 200)
    case.same_as(new)
    case.exit("quit")


def ready_date(case):
    """The stored date can be absent or damaged. A ready update has a date."""
    start(case)
    for value in ("{build = 200;}", '{build = 200; since = "soon";}'):
        run("defaults", "write", case.id, "OpenUpdateReady", value)
        before = time.time() - 1
        case.open()
        assert case.phase(READY)["readySince"] >= before
        [installer] = case.installers()
        os.kill(installer, signal.SIGKILL)  # So that it gets ready once more.
        case.exit("crash")
    case.old_app_works()


def tamper_without_our_check(case):
    """Negative control: plain Sparkle installs the same damaged update."""
    start(case)
    case.open()
    case.phase(READY)
    break_updater_app(case.staged())
    case.exit("crash")
    case.wait_installed(200)
    result = subprocess.run(["codesign", "--verify", "--deep", "--strict", str(case.app)],
                            capture_output=True, text=True)
    assert result.returncode and "Updater.app" in result.stderr, result.stderr
    print(f"  plain Sparkle left: {result.stderr.strip()}")
    # The new app then finds the damage itself at its first start.
    case.open()
    case.phase(DAMAGED, 200)
    case.exit("quit")


def automatic_off(case):
    start(case)
    case.server.slow = True
    case.open()
    case.phase(DOWNLOADING)
    case.command("manual")
    time.sleep(0.5)
    case.exit("quit")
    case.server.slow = False
    before = len(case.server.requests)
    case.open()
    time.sleep(3)
    assert len(case.server.requests) == before, "it checked although updates are off"
    case.command("check")
    case.phase(AVAILABLE)
    assert case.server.requests[-1][0] == "/appcast.xml"
    case.command("download")
    case.phase(READY)
    case.exit("quit")
    case.wait_installed(200)


def offline(case):
    case.build(100, "install")
    case.server.shutdown()
    case.server.server_close()
    case.open()
    case.wait(lambda e: e.get("phase") in (OFFLINE, FAILED), "failed check")
    case.exit("quit")
    case.old_app_works()


def move_from_image(case, applications):
    """Moves the app from a read-only disk image. It must arrive in `applications`."""
    app = case.build(100, "install")
    dmg = case.root / "image.dmg"
    mount = case.root / "mount"
    mount.mkdir()
    with IMAGES:
        run_image("hdiutil", "create", "-volname", case.name, "-srcfolder", app.parent, "-format", "UDZO", dmg)
        run_image("hdiutil", "attach", "-readonly", "-nobrowse", "-noautoopen", "-mountpoint", mount, dmg)
    target = applications / app.name
    assert not target.exists()
    try:
        case.open(mount / app.name)
        case.phase(NEEDS_MOVE)
        case.command("check")  # About always asks for a check.
        case.command("move")
        moved = case.wait(lambda e: "moved" in e, "move")["moved"]
        assert moved == str(target), moved
        assert not [e for e in case.log() if e.get("phase") == CHECKING], "the check hid the move"
        assert manifest(target) == manifest(app) and signature_ok(target)
        case.exit("quit")
        case.open(target)
        case.wait(lambda e: e.get("phase") == IDLE, "working updater")
        case.exit("quit")
    finally:
        case.kill_apps()  # An app on the image keeps it mounted.
        shutil.rmtree(target, ignore_errors=True)
        with IMAGES:
            for _ in range(20):
                if subprocess.run(["hdiutil", "detach", str(mount)], capture_output=True).returncode == 0:
                    break
                time.sleep(0.5)
            else:
                raise AssertionError(f"cannot unmount {mount}")


def read_only(case):
    move_from_image(case, Path("/Applications"))


def move_past_other_app(case):
    """/Applications holds a damaged app of the same name. We never touch it."""
    other = Path("/Applications") / case.app.name
    assert not other.exists()
    try:
        run("ditto", case.build(300, "other"), other)
        break_updater_app(other)
        before = manifest(other)
        move_from_image(case, Path.home() / "Applications")
        assert manifest(other) == before
    finally:
        shutil.rmtree(other)


CASES = [restart, quit_installs, quit_during_download, crash_when_ready, damaged_archive,
         wrong_archive_key, wrong_feed_key, wrong_signer, downgrade, tamper_while_waiting,
         damaged_inside, tamper_without_our_check, automatic_off, offline, read_only,
         quit_verifying, crash_verifying, quit_verifying_damaged, restart_verifying_damaged,
         crash_verifying_damaged, quit_refusing, crash_refusing, restart_tampered,
         slow_answer, no_answer, reopen_at_once, ready_date, move_past_other_app]


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--sparkle", type=Path, required=True)
    parser.add_argument("--keep", action="store_true")
    parser.add_argument("cases", nargs="*")
    args = parser.parse_args()
    cases = [case for case in CASES if not args.cases or case.__name__ in args.cases]
    root = Path(tempfile.mkdtemp(prefix="open-update-test-")).resolve()
    failures = 0
    shared = Shared(root, args.sparkle.resolve())
    try:
        def attempt(function):
            case = Case(function.__name__.replace("_", "-"), shared)
            try:
                function(case)
                return None
            except Exception as error:  # Report every case.
                line = traceback.extract_tb(error.__traceback__)[-1]
                return f"{type(error).__name__} at line {line.lineno}: {error}"
            finally:
                case.close(args.keep)

        with concurrent.futures.ThreadPoolExecutor(7) as pool:
            for function, error in zip(cases, pool.map(attempt, cases)):
                failures += bool(error)
                print(f"{'FAIL' if error else 'PASS'} {function.__name__} {error or ''}", flush=True)
    finally:
        shared.close()
        if args.keep:
            print(root)
        else:
            shutil.rmtree(root)
    print(f"{len(cases) - failures} of {len(cases)} passed")
    return bool(failures)


if __name__ == "__main__":
    sys.exit(main())
