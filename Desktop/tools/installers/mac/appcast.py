#!/usr/bin/env python3
"""Write and sign desktop/appcast.xml for one packaged DMG. Uploads nothing.

usage: appcast.py --archive X.dmg --url DOWNLOAD_URL --notes-url URL --out NEW.xml
                  [--previous LIVE.xml] [--security] --sparkle-bin DIR
                  (--account KEYCHAIN_ACCOUNT | --ed-key-file FILE)

The feed holds one item: the newest version. Runs on macOS.
"""

import argparse
import base64
import email.utils
import plistlib
import re
import subprocess
import tempfile
import time
import xml.etree.ElementTree as ET
from pathlib import Path

NS = "http://www.andymatuschak.org/xml-namespaces/sparkle"
S = f"{{{NS}}}"
SIGNATURE = re.compile(rb"<!-- sparkle-signatures:\nedSignature: (\S+)\nlength: (\d+)\n-->\n\Z")


def run(*command):
    return subprocess.run([str(part) for part in command], check=True,
                          capture_output=True, text=True).stdout


def verified(public, signature, data, what):
    """Check with CryptoKit and only the public key, not with Sparkle's tool."""
    with tempfile.NamedTemporaryFile() as file:
        if isinstance(data, Path):
            path = data
        else:
            file.write(data)
            file.flush()
            path = file.name
        tool = Path(__file__).with_name("ed25519.swift")
        if subprocess.run(["xcrun", "swift", tool, "verify", public, signature, path]).returncode:
            raise SystemExit(f"{what} is not signed with the key of the app")


def read_feed(path, public):
    data = path.read_bytes()
    match = SIGNATURE.search(data)
    if not match or int(match[2]) != match.start():
        raise SystemExit(f"{path} has no signature at its end")
    verified(public, match[1].decode(), data[:match.start()], path)
    return ET.fromstring(data)


def inspect(archive, work):
    """Read the identity from the app inside the archive, not from our inputs."""
    mount = work / "mount"
    mount.mkdir()
    run("hdiutil", "attach", "-readonly", "-nobrowse", "-noautoopen", "-mountpoint", mount, archive)
    try:
        apps = list(mount.glob("*.app"))
        if len(apps) != 1:
            raise SystemExit(f"{archive} holds {len(apps)} apps")
        run("codesign", "--verify", "--deep", "--strict", apps[0])
        return plistlib.loads((apps[0] / "Contents/Info.plist").read_bytes())
    finally:
        # macOS can still scan the image for a few seconds and calls it busy.
        for _ in range(20):
            if not subprocess.run(["hdiutil", "detach", mount], capture_output=True).returncode:
                break
            time.sleep(0.5)
        else:
            raise SystemExit(f"cannot unmount {mount}")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--archive", type=Path, required=True)
    parser.add_argument("--url", required=True)
    parser.add_argument("--notes-url", required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--previous", type=Path, help="the live feed; omit it only for the first release")
    parser.add_argument("--security", action="store_true", help="this version fixes a security problem")
    parser.add_argument("--sparkle-bin", type=Path, required=True)
    key = parser.add_mutually_exclusive_group(required=True)
    key.add_argument("--account")
    key.add_argument("--ed-key-file", type=Path)
    args = parser.parse_args()
    signer = [args.sparkle_bin / "sign_update",
              *(["--account", args.account] if args.account else ["--ed-key-file", args.ed_key_file])]

    with tempfile.TemporaryDirectory() as temporary:
        info = inspect(args.archive, Path(temporary))
    public = info.get("SUPublicEDKey", "")
    if not public or len(base64.b64decode(public)) != 32:
        raise SystemExit("the app has no update key, so it could never update again")
    build = info["CFBundleVersion"]

    security = build if args.security else None
    if args.previous:
        item = read_feed(args.previous, public).find("channel/item")
        last = item.findtext(f"{S}version")
        if int(build) <= int(last):
            raise SystemExit(f"build {build} is not above the published build {last}")
        # Someone who skipped the last security update still gets one now.
        critical = item.find(f"{S}criticalUpdate")
        if critical is not None and not security:
            security = critical.get(f"{S}version")

    signature = run(*signer, "-p", args.archive).strip()
    verified(public, signature, args.archive, args.archive)

    ET.register_namespace("sparkle", NS)
    feed = ET.Element("rss", version="2.0")
    channel = ET.SubElement(feed, "channel")
    ET.SubElement(channel, "title").text = info["CFBundleName"]
    item = ET.SubElement(channel, "item")
    ET.SubElement(item, "title").text = f"{info['CFBundleName']} {info['OpenDesktopVersion']}"
    ET.SubElement(item, "pubDate").text = email.utils.formatdate(usegmt=True)
    ET.SubElement(item, "link").text = args.notes_url
    ET.SubElement(item, f"{S}version").text = build
    ET.SubElement(item, f"{S}shortVersionString").text = info["OpenDesktopVersion"]
    ET.SubElement(item, f"{S}minimumSystemVersion").text = info["LSMinimumSystemVersion"]
    if security:
        ET.SubElement(item, f"{S}criticalUpdate", {f"{S}version": security})
    ET.SubElement(item, "enclosure", {
        "url": args.url, "length": str(args.archive.stat().st_size),
        "type": "application/octet-stream", f"{S}edSignature": signature})
    ET.indent(feed)
    args.out.write_bytes(ET.tostring(feed, encoding="utf-8", xml_declaration=True) + b"\n")
    run(*signer, args.out)
    read_feed(args.out, public)
    print(f"{args.out}: build {build}, version {info['OpenDesktopVersion']}, "
          f"security {security or 'no'}, archive and feed signatures valid")


if __name__ == "__main__":
    main()
