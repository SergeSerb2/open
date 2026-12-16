#!/usr/bin/env python3
"""Replace Open Desktop WebUI resources inside a copied resources.pak.

Resources are found by resource_path in <out>/gen/open/webui/resources.grd and
by ID in <out>/gen/chrome/grit/open_desktop_resources.h. Before replacing an
entry, the script proves that it holds exactly the build's own input for that
resource (the preprocessed or minified file), so a wrong ID fails. New data is
zstd-compressed when the original entry was. The V8 WebUI code cache must not
hold any replaced ID.

Runs on the Mac with a Python that has compression.zstd (3.14 or later) and
the grit package of the build's Chromium tree.

usage: repack-pak.py --out-dir CHROMIUM_OUT --resources DIR --pak PATH
"""
import argparse
from pathlib import Path
import re
import sys
import xml.etree.ElementTree as ET

from compression import zstd

ZSTD_MAGIC = b"\x28\xb5\x2f\xfd"


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out-dir", type=Path, required=True)
    parser.add_argument("--resources", type=Path, required=True)
    parser.add_argument("--pak", type=Path, required=True,
                        help="resources.pak inside the staged app; rewritten in place")
    args = parser.parse_args()
    out = args.out_dir.resolve(strict=True)
    sys.path.insert(0, str(out.parent.parent / "tools/grit"))
    from grit.format import data_pack

    gen = out / "gen"
    ids = dict(re.findall(r"^#define (IDR_OPEN_DESKTOP_\w+) (\d+)$",
                          (gen / "chrome/grit/open_desktop_resources.h").read_text(), re.M))
    by_path = {}
    for include in ET.parse(gen / "open/webui/resources.grd").iter("include"):
        source = Path(include.get("file").replace("${root_gen_dir}", str(gen)))
        by_path[include.get("resource_path")] = (int(ids[include.get("name")]), source)

    pak = data_pack.ReadDataPack(str(args.pak))
    cache = data_pack.ReadDataPack(str(args.pak.parent / "webui_code_cache.arm64.pak"))
    files = sorted(p for p in args.resources.rglob("*") if p.is_file())
    if not files:
        sys.exit("No resources to replace")
    for path in files:
        resource_path = path.relative_to(args.resources).as_posix()
        rid, build_input = by_path[resource_path]
        old = pak.resources[rid]
        compressed = old.startswith(ZSTD_MAGIC)
        current = zstd.decompress(old) if compressed else old
        if current != build_input.read_bytes():
            sys.exit(f"{resource_path} ({rid}) does not hold the build input {build_input}")
        if rid in cache.resources:
            sys.exit(f"{resource_path} ({rid}) has a V8 code cache entry")
        new = path.read_bytes()
        if new == current:
            sys.exit(f"{resource_path} is unchanged")
        pak.resources[rid] = zstd.compress(new) if compressed else new
        print(f"replaced {resource_path} id={rid} {len(current)} -> {len(new)} bytes"
              f"{' (zstd)' if compressed else ''}")
    data_pack.WriteDataPack(pak.resources, str(args.pak), pak.encoding)
    check = data_pack.ReadDataPack(str(args.pak))
    for path in files:
        rid = by_path[path.relative_to(args.resources).as_posix()][0]
        data = check.resources[rid]
        if (zstd.decompress(data) if data.startswith(ZSTD_MAGIC) else data) != path.read_bytes():
            sys.exit(f"read-back mismatch for {rid}")
    print(f"wrote {args.pak} with {len(files)} replaced of {len(check.resources)} entries")


if __name__ == "__main__":
    main()
