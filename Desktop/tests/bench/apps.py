"""Stage pinned vendor downloads in brand-new private directories."""
import hashlib
import json
import os
import subprocess
import sys
from pathlib import Path

BASE = Path.home() / "Developer/open-desktop-bench"
PINS = json.loads(Path(__file__).with_name("downloads.json").read_text())
OPEN = Path.home() / "Developer/open-desktop-builds/68a72401a657-1797987857003546016/src/out/Open/Chromium.app"
INSTALLED = {"open": OPEN, "chrome": Path("/Applications/Google Chrome.app")}


def signature_digest(app):
    digest = hashlib.sha256()
    for rel in ("Contents/Info.plist", "Contents/_CodeSignature/CodeResources"):
        digest.update((app / rel).read_bytes())
    return digest.hexdigest()


def verify(app):
    # Not --strict: that also refuses a Finder tag that several vendor images carry.
    signature = subprocess.run(["codesign", "--verify", "--deep", "--verbose=4", app])
    gatekeeper = subprocess.run(["spctl", "-a", "-vv", app])
    signature.check_returncode()
    gatekeeper.check_returncode()


def bundle(browser):
    if browser == "open" and os.environ.get("BENCH_OPEN_APP"):
        return Path(os.environ["BENCH_OPEN_APP"]).expanduser().resolve(strict=True)
    if browser in INSTALLED:
        return INSTALLED[browser]
    folder = BASE / "apps" / browser
    path, = folder.glob("*.app")
    receipt = json.loads((folder / "verified.json").read_text())
    url, _, digest = PINS[browser]
    if path.is_symlink() or receipt["url"] != url or (digest and receipt["sha256"] != digest):
        raise RuntimeError("Missing verified app")
    return path


def stage(name):
    url, size, sha = PINS[name]
    folder = BASE / "apps" / name
    folder.mkdir(parents=True, exist_ok=False)
    file = folder / url.split("/")[-1]
    subprocess.run(["curl", "-fsSL", "--proto", "=https", "--proto-redir", "=https",
                    "--retry", "2", "--max-time", "600", "-o", file, url], check=True)
    with file.open("rb") as f:
        digest = hashlib.file_digest(f, "sha256").hexdigest()
    if file.stat().st_size != size or (sha and sha != digest):
        raise ValueError(f"Unexpected installer size or digest {digest}")
    if file.suffix == ".zip":
        subprocess.run(["ditto", "-x", "-k", file, folder], check=True)
    else:
        mount = folder / "image"
        subprocess.run(["hdiutil", "attach", "-readonly", "-nobrowse", "-noautoopen",
                        "-mountpoint", mount, file], check=True, stdin=subprocess.DEVNULL)
        try:
            src, = mount.glob("*.app")
            if src.is_symlink():
                raise ValueError("App is a symbolic link")
            try:
                verify(src)
            finally:
                # Keep both diagnostics even for a failed image. Only issue a
                # receipt if both checks passed in both locations.
                subprocess.run(["ditto", src, folder / src.name], check=True)
                verify(folder / src.name)
        finally:
            subprocess.run(["hdiutil", "detach", mount], check=True)
    app, = folder.glob("*.app")
    if file.suffix == ".zip":
        verify(app)
    (folder / "verified.json").write_text(json.dumps(dict(url=url, sha256=digest)))
    print(name, app.name, digest, "verified", flush=True)


if __name__ == "__main__":
    failed = []
    for browser in sys.argv[1:] or PINS:
        try:
            stage(browser)
        except Exception as e:
            print(browser, e, getattr(e, "stderr", None), flush=True)
            failed.append(browser)
    sys.exit(bool(failed))
