"""Runs the Zen reader on real Zen files and on damaged and hostile copies.

  python check.py READER PROFILE...

READER is the output of host/build.sh, built with the address and undefined
behavior sanitizers. Each PROFILE is a snapshot from make_profile.py. The
originals are hashed before and after: the reader must not change them.
"""

import copy
import hashlib
import json
import os
import random
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import traceback
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

READER = Path(sys.argv[1]).resolve()
PROFILES = [Path(p).resolve() for p in sys.argv[2:]]
MAIN = "zen-sessions.jsonlz4"
FUZZ_RUNS = 400
# Deleted when the script ends.
COPIES = tempfile.TemporaryDirectory(prefix="zen-check-")


def unpack(data: bytes) -> bytes:
    assert data[:8] == b"mozLz40\0"
    out, at = bytearray(), 12

    def length(n):
        nonlocal at
        if n == 15:
            while True:
                at += 1
                n += data[at - 1]
                if data[at - 1] != 255:
                    break
        return n
    while at < len(data):
        token = data[at]
        at += 1
        n = length(token >> 4)
        out += data[at:at + n]
        at += n
        if at == len(data):
            break
        offset = data[at] | data[at + 1] << 8
        at += 2
        for _ in range(length(token & 15) + 4):
            out.append(out[-offset])
    assert len(out) == int.from_bytes(data[8:12], "little")
    return bytes(out)


def pack(data: bytes, size: int | None = None) -> bytes:
    """One block with only literals, which is valid LZ4."""
    n = len(data)
    head = bytes([min(n, 15) << 4])
    if n >= 15:
        head += b"\xff" * ((n - 15) // 255) + bytes([(n - 15) % 255])
    return b"mozLz40\0" + (n if size is None else size).to_bytes(4, "little") + head + data


def state(folder: Path):
    return {str(p.relative_to(folder)): (p.stat().st_mtime_ns, hashlib.sha256(p.read_bytes()).hexdigest())
            for p in sorted(folder.rglob("*")) if p.is_file()}


def read(folder: Path, large=False):
    """The reader's result. A crash or a sanitizer report is a failure.

    A large file takes the address sanitizer 100 times as long with its check
    for stack use after return, so `large` leaves out that one check."""
    with tempfile.TemporaryDirectory(prefix="tmp-", dir=COPIES.name) as tmp:
        done = subprocess.run([READER, folder], capture_output=True, text=True, timeout=30,
                              env=dict(os.environ, TMPDIR=tmp,
                                       **({"ASAN_OPTIONS": "detect_stack_use_after_return=0"} if large else {})))
        left = os.listdir(tmp)
    if done.returncode or done.stderr or left:
        raise AssertionError(f"exit {done.returncode}, left {left}: {done.stderr[:600]}")
    return json.loads(done.stdout)


class Case:
    """A private copy of a profile, or of only its sidebar."""

    def __init__(self, source: Path, only_sidebar=True):
        self.dir = Path(tempfile.mkdtemp(dir=COPIES.name))
        self.doc = json.loads(unpack((source / MAIN).read_bytes()))
        for name in (MAIN, "containers.json", "prefs.js") if only_sidebar else os.listdir(source):
            item = source / name
            (shutil.copytree if item.is_dir() else shutil.copy2)(item, self.dir / name)

    def run(self, doc=None, raw=None, large=False):
        if doc is not None:
            raw = pack(json.dumps(doc).encode())
        if raw is not None:
            (self.dir / MAIN).write_bytes(raw)
        try:
            return read(self.dir, large)
        finally:
            shutil.rmtree(self.dir)


def names(result, key):
    return [r.get("name") or r.get("title") for r in result[key]]


def tab(i, **more):
    return {"zenSyncId": f"extra-{i}", "entries": [{"url": f"https://e.example/{i}", "title": f"E{i}"}],
            "index": 1, **more}


CASES = {}


def case(function):
    CASES[function.__name__] = function
    return function


@case
def real_sidebar(source):
    r = Case(source).run()
    assert [s["name"] for s in r["spaces"]] == ["Home", "Work", "Lab “日本”"]
    assert [s.get("icon") for s in r["spaces"]] == ["🏡", "💼", None]
    assert names(r, "folders") == ["Research", "Deeper", "Empty"]
    rows = {x["id"]: x for k in ("folders", "pins", "tabs") for x in r[k]}
    order = [rows[i].get("name") or rows[i]["title"] for i in r["order"]]
    assert order == ["Mail", "Calendar", "Docs", "Book", "Research", "A", "B", "Deeper", "Deep", "P1", "P2",
                     "Empty", "Last pin", "Tickets", "Two", "Left", "Right", "One", "Plan", "Lab"], order
    book = next(p for p in r["pins"] if p["title"] == "Book")
    assert book["pin"].endswith("/docs/book")
    assert next(p for p in r["pins"] if p["title"] == "Docs")["custom_title"] == "My docs"
    assert r["essentials"] == 1 and r["splits"] == 2 and len(r["containers"]) == 2
    assert r["spaces"][1]["container"] and json.loads(r["spaces"][0]["theme"])["gradientColors"][0]["c"] == [82, 121, 102]


@case
def real_places(source):
    r = Case(source, only_sidebar=False).run()
    assert r["history"] == 3 and r["bookmarks"] == 8 and r["icons"] == 1, (r["history"], r["bookmarks"], r["icons"])
    assert r["skipped_history"] and r["skipped_bookmarks"]


@case
def same_ids_each_time(source):
    assert Case(source).run() == Case(source).run()


@case
def damaged_lz4(source):
    good = (source / MAIN).read_bytes()
    size = int.from_bytes(good[8:12], "little")
    for raw in (b"", good[:7], good[:12], b"mozLz4a\0" + good[8:], good[:len(good) // 2], good[:-1],
                good[:8] + (size + 1).to_bytes(4, "little") + good[12:],
                good[:8] + (size - 1).to_bytes(4, "little") + good[12:],
                good[:8] + b"\xff\xff\xff\xff" + good[12:],
                b"mozLz40\0" + (100).to_bytes(4, "little") + b"\x10a\x00\x00",   # offset 0
                b"mozLz40\0" + (100).to_bytes(4, "little") + b"\x10a\x09\x00",   # before the start
                b"mozLz40\0" + (100).to_bytes(4, "little") + b"\xf0" + b"\xff" * 90):
        assert Case(source).run(raw=raw) is None, raw[:20]


@case
def fuzzed_file(source):
    rng = random.Random(7)
    good = (source / MAIN).read_bytes()
    text = unpack(good)

    def one(seed):
        r = random.Random(seed)
        packed = seed % 2
        data = bytearray(good if packed else text)
        for _ in range(r.randint(1, 6)):
            data[r.randrange(12 if packed else 0, len(data))] = r.randrange(256)
        result = Case(source).run(raw=bytes(data) if packed else pack(bytes(data)))
        return result is not None
    with ThreadPoolExecutor(12) as pool:
        read_ok = sum(pool.map(one, [rng.randrange(1 << 30) for _ in range(FUZZ_RUNS)]))
    assert 0 < read_ok < FUZZ_RUNS, read_ok


@case
def bad_json(source):
    for text in (b"", b"[]", b"{", b'{"tabs":[],"spaces":[]}', b"[" * 100000, b'{"a":' * 5000, b"\xff\xfe{}",
                 b'{"spaces":[{"uuid":"a","name":"A"}]}', b'{"spaces":[{"uuid":"a"}],"tabs":{}}',
                 b'{"spaces":[{"uuid":"a"}],"tabs":[1]}', b'{"spaces":[{"uuid":"a"}],"folders":3,"tabs":[]}',
                 b'{"spaces":[{"name":"no id"}],"tabs":[]}'):
        assert Case(source).run(raw=pack(text)) is None, text[:40]


@case
def wrong_types_everywhere(source):
    c = Case(source)
    for junk in (None, 7, -1.5, True, "x", [], {}, [[]], "\0", "🏡" * 150):
        doc = copy.deepcopy(c.doc)
        for key in ("spaces", "folders", "splitViewData", "tabs"):
            for row in doc[key]:
                for field in row:
                    if field not in ("uuid", "id") and random.Random(str(junk) + field).random() < 0.7:
                        row[field] = junk
        Case(source).run(doc)


@case
def unsafe_pages(source):
    c = Case(source)
    bad = ["javascript:alert(1)", "data:text/html,x", "chrome://settings/", "about:config", "view-source:https://a.example/",
           "moz-extension://x/y", "resource://gre/", "blob:https://a.example/1", "ftp://a.example/", "ms-msdt:/id",
           " javascript:alert(1)", "https://", "https://" + "a" * 70000]
    c.doc["tabs"] = [tab(i, pinned=i % 2 == 0, entries=[{"url": u}], _zenPinnedInitialState={"entry": {"url": u}})
                     for i, u in enumerate(bad)] + [tab("ok")]
    c.doc["folders"] = c.doc["splitViewData"] = []
    r = c.run(c.doc)
    assert names(r, "tabs") == ["Eok"] and not r["pins"], (r["tabs"], r["pins"])
    assert sum(r["skipped_tabs"].values()) == len(bad)


@case
def folder_loops_and_depth(source):
    c = Case(source)
    space = c.doc["spaces"][0]["uuid"]
    folder = lambda i, parent: {"id": f"f{i}", "name": f"F{i}", "parentId": parent, "workspaceId": space}
    c.doc["folders"] = [folder(i, f"f{i - 1}" if i else None) for i in range(12)] + [
        folder("a", "fb"), folder("b", "fa"), folder("self", "fself"), folder("orphan", "gone")]
    c.doc["splitViewData"] = []
    c.doc["tabs"] = [tab(i, pinned=True, groupId=f["id"]) for i, f in enumerate(c.doc["folders"])]
    r = c.run(c.doc)
    by_id = {f["id"]: f for f in r["folders"]}
    seen = set()
    for f in r["folders"]:
        depth, at = 1, f
        assert f.get("parent") is None or f["parent"] in seen, "parent after child"
        seen.add(f["id"])
        while at.get("parent"):
            at, depth = by_id[at["parent"]], depth + 1
        assert depth <= 5
    assert len(r["folders"]) == 16 and len(r["pins"]) == 16


@case
def bad_splits(source):
    c = Case(source)
    space = c.doc["spaces"][0]["uuid"]
    c.doc["folders"] = []
    leaf = lambda i: {"type": "leaf", "tabId": f"extra-{i}", "sizeInParent": 50}
    split = lambda g, ids: {"groupId": g, "gridType": "x", "layoutTree": {"type": "splitter", "children": [leaf(i) for i in ids]}}
    c.doc["splitViewData"] = [split("five", range(5)), split("mixed", (5, 6)), split("ess", (7, 8)), split("one", (9,)),
                              split("twice", (10, 10)), split("good", (12, 11)), split("good", (11, 12))]
    c.doc["tabs"] = ([tab(i, groupId="five", zenWorkspace=space) for i in range(5)] +
                     [tab(5, groupId="mixed", pinned=True), tab(6, groupId="mixed")] +
                     [tab(i, groupId="ess", zenEssential=True) for i in (7, 8)] +
                     [tab(9, groupId="one"), tab(10, groupId="twice"), tab(11, groupId="good"), tab("x"), tab(12, groupId="good")])
    r = c.run(c.doc)
    assert r["splits"] == 1
    assert [t["title"] for t in r["tabs"] if t.get("split")] == ["E12", "E11"]
    assert names(r, "tabs")[-3:] == ["E12", "E11", "Ex"], names(r, "tabs")
    assert len(r["pins"]) + len(r["tabs"]) == 14


@case
def limits(source):
    c = Case(source)
    c.doc["folders"] = c.doc["splitViewData"] = []
    c.doc["tabs"] = [tab(i) for i in range(5001)]
    assert c.run(c.doc) is None
    c = Case(source)
    c.doc["spaces"] = [{"uuid": str(i), "name": "S"} for i in range(101)]
    assert c.run(c.doc) is None


@case
def hostile_space(source):
    c = Case(source)
    c.doc["spaces"][0].update(name="  ", icon="https://track.example/x.svg", containerTabId=999, theme={
        "gradientColors": [{"c": [1e9, -5, 3], "algorithm": "</style>" * 50, "lightness": 1e300}, {"c": "url(x)"}],
        "opacity": 99, "textureType": "url(https://x)"})
    r = c.run(c.doc)
    space = r["spaces"][0]
    theme = json.loads(space["theme"])
    assert space["name"] == "Space 1" and "icon" not in space and "container" not in space
    assert theme["gradientColors"][0]["c"] == [255, 0, 3] and len(theme["gradientColors"]) == 1
    assert theme["opacity"] == 1 and theme["textureType"] == "grain"


@case
def older_copy_and_sync_off(source):
    c = Case(source)
    (c.dir / "zen-sessions-backup").mkdir()
    shutil.copy(c.dir / MAIN, c.dir / "zen-sessions-backup" / "zen-sessions-2026-12-01-03.jsonlz4")
    r = c.run(raw=b"broken")
    assert r["older"] and len(r["spaces"]) == 3
    window = lambda **more: {"spaces": Case(source).doc["spaces"], "folders": [], "tabs": [tab("w")], **more}
    session = {"version": ["sessionrestore", 1], "windows": [window(), window(isPrivate=True, tabs=[tab("private")])]}
    c = Case(source)
    with open(c.dir / "prefs.js", "a") as prefs:
        prefs.write('user_pref("zen.window-sync.enabled", false);\n')
    (c.dir / "sessionstore.jsonlz4").write_bytes(pack(json.dumps(session).encode()))
    r = c.run()
    assert names(r, "tabs") == ["Ew"] and not r["older"]
    c = Case(source)
    session["version"] = ["sessionrestore", 2]
    (c.dir / MAIN).unlink()
    (c.dir / "sessionstore.jsonlz4").write_bytes(pack(json.dumps(session).encode()))
    assert c.run() is None


@case
def windows_that_repeat_everything(source):
    """Each window of a session has a copy of the Spaces, folders and synced tabs."""
    def run(spaces=30, folders=300, tabs=2000, windows=4):
        window = {"spaces": [{"uuid": f"s{i}", "name": f"S{i}"} for i in range(spaces)],
                  "folders": [{"id": f"f{i}", "name": f"F{i}", "workspaceId": "s0", "isLiveFolder": i == 0}
                              for i in range(folders)],
                  "tabs": [tab(f"empty-{i}", zenIsEmpty=True, groupId=f"f{i}") for i in range(folders)] +
                          [tab(i, zenWorkspace="s1") for i in range(tabs)]}
        session = {"version": ["sessionrestore", 1],
                   "windows": [{**window, "tabs": window["tabs"] + [tab(f"own-{i}")]} for i in range(windows)]}
        c = Case(source)
        (c.dir / MAIN).unlink()
        (c.dir / "sessionstore.jsonlz4").write_bytes(pack(json.dumps(session).encode()))
        return c.run(large=True)
    r = run()
    assert (len(r["spaces"]), len(r["folders"]), len(r["tabs"])) == (30, 300, 2004), r and len(r["tabs"])
    assert list(r["skipped_tabs"].values()) == [1], r["skipped_tabs"]
    # The limits count what is left: at the limit, and one over it.
    assert run(spaces=100, folders=1000, tabs=4998, windows=2)
    for over in ({"spaces": 101}, {"folders": 1001}, {"tabs": 4999, "windows": 2}):
        assert run(**over) is None, over


@case
def hostile_icons(source):
    """Small rows that name large icons again and again do not fill the memory."""
    png = b"\x89PNG\r\n\x1a\n"

    def run(tabs, fill):
        c = Case(source, only_sidebar=False)
        c.doc["tabs"], c.doc["folders"], c.doc["splitViewData"] = [tab(i) for i in range(tabs)], [], []
        for old in c.dir.glob("favicons.sqlite*"):
            old.unlink()
        shutil.copy(source.parent / "closed" / "favicons.sqlite", c.dir)
        db = sqlite3.connect(c.dir / "favicons.sqlite")
        for table in ("moz_icons_to_pages", "moz_pages_w_icons", "moz_icons"):
            db.execute(f"DELETE FROM {table}")
        fill(db)
        db.commit()
        db.close()
        return c.run(c.doc)

    def icon(db, key, data, url="https://e.example/i"):
        db.execute("INSERT INTO moz_icons(id,icon_url,fixed_icon_url_hash,width,data) VALUES(?,?,?,32,?)",
                   (key, f"{url}{key}", key, data))

    def pages(db, rows):
        db.executemany("INSERT INTO moz_pages_w_icons(id,page_url,page_url_hash) VALUES(?,?,?)",
                       [(key, f"https://e.example/{page}", key) for key, page in rows])

    def links(db, rows):
        db.executemany("INSERT INTO moz_icons_to_pages(page_id,icon_id) VALUES(?,?)", rows)

    def one_page_many_rows(db):
        icon(db, 1, png.ljust(65536, b"x"))
        pages(db, [(i, 0) for i in range(1, 100001)])
        links(db, [(i, 1) for i in range(1, 100001)])
    r = run(1, one_page_many_rows)
    assert r["icons"] == 1 and len(r["tabs"]) == 1, r["icons"]

    def many_pages_one_icon(db):
        icon(db, 1, png.ljust(65536, b"x"))
        pages(db, [(i + 1, i) for i in range(2000)])
        links(db, [(i + 1, 1) for i in range(2000)])
    r = run(2000, many_pages_one_icon)
    assert 0 < r["icon_bytes"] <= 32 << 20 and len(r["tabs"]) == 2000, r["icon_bytes"]

    def unusable(db):
        icon(db, 1, png.ljust(65537, b"x"))
        icon(db, 2, b"<svg>" * 9)
        icon(db, 3, png + b"x", "https://e.example/" + "i" * 65536)
        icon(db, 4, png + b"good")
        pages(db, [(1, 0)])
        links(db, [(1, i) for i in range(1, 5)])
    r = run(1, unusable)
    assert (r["icons"], r["icon_bytes"]) == (1, len("https://e.example/i4") + 12), (r["icons"], r["icon_bytes"])


@case
def damaged_places(source):
    for change in ("garbage", "truncated", "schema", "loop"):
        c = Case(source, only_sidebar=False)
        path = c.dir / "places.sqlite"
        (c.dir / "places.sqlite-wal").unlink(missing_ok=True)
        if change == "garbage":
            path.write_bytes(b"not a database" * 1000)
        elif change == "truncated":
            path.write_bytes(path.read_bytes()[:20000])
        else:
            shutil.copy(source.parent / "closed" / "places.sqlite", path)
            db = sqlite3.connect(path)
            if change == "schema":
                db.execute("ALTER TABLE moz_places RENAME COLUMN url TO address")
            else:
                db.execute("UPDATE moz_bookmarks SET parent=id WHERE type=2 AND parent>5")
            db.commit()
            db.close()
        r = c.run()
        assert len(r["spaces"]) == 3
        assert ("bar" in r) == (change == "loop") and ("history" in r) == (change == "loop"), change


@case
def nothing_there(_):
    with tempfile.TemporaryDirectory() as empty:
        assert read(Path(empty)) is None


def main():
    failed = ran = 0
    before = {p: state(p) for p in PROFILES}
    jobs = [(name, p) for p in PROFILES for name in CASES]
    with ThreadPoolExecutor(6) as pool:
        futures = [(name, p, pool.submit(CASES[name], p)) for name, p in jobs]
        for name, profile, future in futures:
            ran += 1
            try:
                future.result()
                print(f"PASS {'/'.join(profile.parts[-2:])} {name}")
            except Exception as error:  # Report every case.
                failed += 1
                print(f"FAIL {'/'.join(profile.parts[-2:])} {name}: {type(error).__name__} "
                      f"line {traceback.extract_tb(error.__traceback__)[-1].lineno} {str(error)[:700]}")
    for profile, old in before.items():
        read(profile)
        same = bool(old) and state(profile) == old
        failed += not same
        ran += 1
        print(f"{'PASS' if same else 'FAIL'} {'/'.join(profile.parts[-2:])} originals_unchanged ({len(old)} files)")
    print(f"{ran - failed} of {ran} passed")
    sys.exit(bool(failed or not ran))


if __name__ == "__main__":
    main()
