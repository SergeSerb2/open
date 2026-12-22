#!/usr/bin/env python3
"""Tell whether our patches still fit the newest Chromium.

Compares VERSIONS with Chrome's release history and Chromium's tags. Then it
applies the whole patch series, in order and with the options of apply-p2.sh,
to the files of each newer version. It only reports: it changes no pin, branch
or release.

usage: chromium-watch.py [--tag TAG ...] [--desktop DIR] [--mirror URL]
                         [--json FILE] [--keep DIR]

Exit status: 0 every patch applies, 1 a patch needs work, 2 the check could not
finish (for example a download failed). Status 2 says nothing about patches.
"""

import argparse
import concurrent.futures
import http.client
import json
import re
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

HISTORY = "https://versionhistory.googleapis.com/v1/chrome/platforms"
TAGS = "https://github.com/chromium/chromium"
MIRROR = "https://raw.githubusercontent.com/chromium/chromium"
HEADER = re.compile(r"^(---|\+\+\+) (\S+)")


class Inconclusive(Exception):
    """The check could not finish. This is never a statement about a patch."""


def number(version):
    return tuple(map(int, version.split(".")))


def fetch(url):
    """Return the body, or None when the server says twice that it has no such file."""
    problem = missing = None
    for attempt in range(5):
        if attempt:
            time.sleep(2 ** attempt / 2)
        try:
            request = urllib.request.Request(url, headers={"User-Agent": "chromium-watch"})
            with urllib.request.urlopen(request, timeout=60) as response:
                return response.read()
        except urllib.error.HTTPError as error:
            if error.code == 404:
                if missing:
                    return None
                missing = True
            problem = error
        except (OSError, http.client.HTTPException) as error:
            problem = error
    raise Inconclusive(f"cannot download {url}: {problem}")


def releases(platform, start):
    """Every release from the pin on, as {version: set of channels}."""
    found, page = {}, ""
    while True:
        url = (f"{HISTORY}/{platform}/channels/all/versions/all/releases"
               f"?filter=version%3E%3D{start}&pageSize=1000{page}")
        body = fetch(url)
        if body is None:
            raise Inconclusive(f"no release history at {url}")
        data = json.loads(body)
        for release in data.get("releases", []):
            channel = release["name"].split("/")[4]
            found.setdefault(release["version"], set()).add(channel)
        if not data.get("nextPageToken"):
            return found
        page = f"&pageToken={data['nextPageToken']}"


def tags(milestone):
    result = subprocess.run(["git", "ls-remote", "--tags", TAGS, f"refs/tags/{milestone}.*"],
                            capture_output=True, text=True, timeout=300)
    if result.returncode:
        raise Inconclusive(f"cannot list Chromium tags: {result.stderr.strip()}")
    found = re.findall(r"refs/tags/(\d+\.\d+\.\d+\.\d+)$", result.stdout, re.M)
    if not found:
        raise Inconclusive(f"Chromium lists no tag for milestone {milestone}")
    return found


def touched(patch):
    """The files of one patch, in order, as (path, created by this patch)."""
    old, files = None, []
    for line in patch.read_text(encoding="utf-8").splitlines():
        match = HEADER.match(line)
        if match and match[1] == "---":
            old = match[2]
        elif match and old:
            path = match[2] if match[2] != "/dev/null" else old
            files.append((path.split("/", 1)[1], old == "/dev/null"))
            old = None
    if not files:
        raise SystemExit(f"{patch} names no file")
    return files


def check(tag, patches, mirror, tree):
    """Apply the series to `tag`. Return one entry for each patch that fails."""
    body = fetch(f"{mirror}/{tag}/chrome/VERSION")
    if body is None:
        raise Inconclusive(f"{mirror} does not have the tag {tag} yet")
    version = ".".join(re.findall(rb"^[A-Z]+=(\d+)", body, re.M)[i].decode() for i in range(4))
    if version != tag:
        raise Inconclusive(f"{mirror}/{tag} says it is {version}")

    paths = {path for patch in patches for path, _ in touched(patch)}
    with concurrent.futures.ThreadPoolExecutor(16) as pool:
        bodies = dict(zip(paths, pool.map(lambda path: fetch(f"{mirror}/{tag}/{path}"), paths)))
    for path, content in bodies.items():
        if content is not None:
            target = tree / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(content)

    problems, broken = [], {}
    for patch in patches:
        failed = {}
        for path, creates in touched(patch):
            if creates and (tree / path).exists():
                failed[path] = "Chromium now has a file with this name"
            elif not creates and not (tree / path).exists():
                failed[path] = "this file is gone (moved or deleted)"
        # The same options as apply-p2.sh. -t never asks a question.
        with patch.open("rb") as series:
            run = subprocess.run(["patch", "-p1", "-F0", "-t", "-N"], cwd=tree, stdin=series,
                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        output = run.stdout.decode(errors="replace")
        current = None
        for line in output.splitlines():
            if match := re.match(r"(?:patching|checking) file '?([^']+?)'?(?: \(.*\))?$", line):
                current = match[1]
            elif match := re.match(r"Hunk #(\d+) (?:FAILED|ignored|failed) at (\d+)", line):
                if isinstance(failed.setdefault(current, []), list):
                    failed[current].append(f"hunk {match[1]} at line {match[2]}")
            elif current and "previously applied" in line:
                failed.setdefault(current, "Chromium already contains this change")
        if run.returncode and not failed:
            raise Inconclusive(f"patch stopped on {patch.name}: {output.strip()[-400:]}")
        if not failed:
            continue
        problems.append({"patch": patch.name, "files": [
            {"file": path,
             "problem": why if isinstance(why, str) else ", ".join(why),
             # A later patch can fail only because an earlier one did.
             "after": broken.get(path)} for path, why in failed.items()]})
        for path in failed:
            broken.setdefault(path, patch.name)
    return problems


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--tag", action="append", help="check this version instead of the newest")
    parser.add_argument("--desktop", type=Path, default=Path(__file__).resolve().parent.parent)
    parser.add_argument("--mirror", default=MIRROR)
    parser.add_argument("--json", type=Path)
    parser.add_argument("--keep", type=Path, help="keep the patched files and .rej files here")
    args = parser.parse_args()

    pin = re.search(r"^CHROMIUM_TAG=(\S+)$", (args.desktop / "VERSIONS").read_text(), re.M)[1]
    patches = sorted((args.desktop / "patches").glob("[0-9]*-p2-*.patch"))
    if not patches:
        raise SystemExit("no patches found")
    report = {"pin": pin, "patches": len(patches), "targets": {}, "inconclusive": []}
    print(f"pin {pin}, {len(patches)} patches")

    targets = dict.fromkeys(args.tag or [], "requested")
    if not targets:
        milestone = pin.split(".")[0]
        try:
            newest = max(tags(milestone), key=number)
            if number(newest) > number(pin):
                targets[newest] = f"newest tag of milestone {milestone}"
            for platform in ("mac", "win", "linux"):
                found = releases(platform, pin)
                for label, choice in (
                        (f"newest {milestone} release",
                         [v for v in found if v.split(".")[0] == milestone]),
                        ("newest stable", [v for v, channels in found.items() if "stable" in channels])):
                    if choice:
                        version = max(choice, key=number)
                        if number(version) > number(pin):
                            text = f"{label} on {platform}"
                            targets[version] = f"{targets[version]}, {text}" if version in targets else text
        except (Inconclusive, subprocess.TimeoutExpired) as error:
            report["inconclusive"].append(str(error))
            print(f"INCONCLUSIVE: {error}")
        if not targets and not report["inconclusive"]:
            print("the pin is the newest version")

    needs_work = False
    for tag, why in sorted(targets.items(), key=lambda item: number(item[0])):
        with tempfile.TemporaryDirectory(prefix="chromium-watch-") as temporary:
            tree = args.keep / tag if args.keep else Path(temporary)
            tree.mkdir(parents=True, exist_ok=not args.keep)
            try:
                problems = check(tag, patches, args.mirror, tree)
            except Inconclusive as error:
                report["inconclusive"].append(f"{tag}: {error}")
                print(f"\n{tag} ({why})\n  INCONCLUSIVE: {error}")
                continue
        report["targets"][tag] = {"why": why, "problems": problems}
        needs_work |= bool(problems)
        print(f"\n{tag} ({why})")
        if not problems:
            print(f"  CLEAN: all {len(patches)} patches apply with zero fuzz")
        for problem in problems:
            print(f"  NEEDS WORK: {problem['patch']}")
            for file in problem["files"]:
                after = f" (follows the failure of {file['after']})" if file["after"] else ""
                print(f"    {file['file']}: {file['problem']}{after}")
    if args.json:
        args.json.write_text(json.dumps(report, indent=2) + "\n")
    if report["inconclusive"]:
        return 2
    return 1 if needs_work else 0


if __name__ == "__main__":
    sys.exit(main())
