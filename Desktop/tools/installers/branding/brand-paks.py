#!/usr/bin/env python3
"""Give staged Open Desktop builds their in-browser identity using the build's GRIT maps."""

import argparse
from pathlib import Path
import struct
import sys

HERE = Path(__file__).resolve().parent
PRODUCT = b"Open Desktop"
CREDITS = {"IDS_ABOUT_VERSION_COPYRIGHT", "IDS_ABOUT_VERSION_COMPANY_NAME",
           "IDS_VERSION_UI_LICENSE", "IDS_ABOUT_TERMS_OF_SERVICE",
           "IDS_SETTINGS_GLIC_INLINE_CUE_MENU_PREVIEW_TEXT"}


def write_pack(grit, path, pack):
    # Replace the directory entry, never write through a hard link to the build.
    temporary = path.with_suffix(".brand.tmp")
    grit.WriteDataPack(pack.resources, str(temporary), pack.encoding)
    check = grit.ReadDataPack(str(temporary))
    if check.encoding != pack.encoding or check.resources != pack.resources:
        raise ValueError(f"GRIT read-back mismatch for {path}")
    temporary.replace(path)


def brand_locales(grit, maps, stage):
    # Some product messages live in feature-specific GRDs, e.g. extension
    # prompts. Only change translations of strings naming the app in English.
    english = maps / "locales" / ("en.pak" if (stage / "en.lproj").is_dir() else "en-US.pak")
    reference = grit.ReadDataPack(str(english)).resources
    info = Path(str(english) + ".info").read_text(encoding="utf-8")
    names = {}
    for line in info.splitlines():
        name, number, _ = line.split(",", 2)
        if name not in CREDITS and b"Chromium" in reference.get(int(number), b""):
            names[name] = int(number)

    paths = sorted((stage / "locales").glob("*.pak")) + sorted(stage.glob("*.lproj/locale.pak"))
    count = 0
    for path in paths:
        pack = grit.ReadDataPack(str(path))
        strings = pack.resources
        if names["IDS_PRODUCT_NAME"] not in strings:
            # Sparse grammatical gender overrides do not include a product name.
            if not any(f"_{suffix}." in path.as_posix()
                       for suffix in ("FEMININE", "MASCULINE", "NEUTER")):
                raise ValueError(f"Missing product name in {path}")
        else:
            if strings[names["IDS_PRODUCT_NAME"]] != b"Chromium":
                raise ValueError(f"Unexpected product name in {path}")
            count += 1
        changed = False
        for key in names.values():
            if key in strings and b"Chromium" in strings[key]:
                strings[key] = strings[key].replace(b"Chromium", PRODUCT)
                changed = True
        if changed:
            write_pack(grit, path, pack)
    if not count:
        raise ValueError("No base locale packs found")
    print(f"Branded {count} locales")


def brand_logos(grit, maps, path):
    pack = grit.ReadDataPack(str(path))
    info = (maps / (path.name + ".info")).read_text(encoding="utf-8")
    changed = 0
    for line in info.splitlines():
        name, number, _ = line.split(",", 2)
        if not name.startswith("IDR_PRODUCT_LOGO"):
            continue
        key = int(number)
        old = pack.resources[key]
        if name.endswith("_SVG"):
            # ResourceBundle detects compressed resources by their magic bytes.
            artwork = HERE / "open-desktop.svg"
        elif old.startswith(b"\x89PNG\r\n\x1a\n"):
            width, height = struct.unpack_from(">II", old, 16)
            if width == height:
                artwork = HERE / "linux" / f"{width}.png"
            else:
                suffix = "-white" if name.endswith("_WHITE") else ""
                artwork = HERE / f"{width}x{height}{suffix}.png"
        else:
            raise ValueError(f"Unexpected {name} format in {path}")
        pack.resources[key] = artwork.read_bytes()
        changed += 1
    if not changed:
        raise ValueError(f"No product logos in {path}")
    write_pack(grit, path, pack)
    print(f"Branded {changed} logos in {path.name}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out-dir", type=Path, required=True, help="Original Chromium output")
    parser.add_argument("--src-dir", type=Path, help="Chromium source root")
    parser.add_argument("--stage", type=Path, required=True, help="Staged runtime resource directory")
    args = parser.parse_args()
    out = args.out_dir.resolve(strict=True)
    stage = args.stage.resolve(strict=True)
    if out == stage or out in stage.parents:
        parser.error("Use a separate staging area outside the Chromium output")
    src = args.src_dir or out.parent.parent
    sys.path.insert(0, str(src / "tools/grit"))
    from grit.format import data_pack

    maps = out / "gen/repack" if (stage / "en.lproj").is_dir() else out
    brand_locales(data_pack, maps, stage)
    for filename in ("chrome_100_percent.pak", "chrome_200_percent.pak", "resources.pak"):
        brand_logos(data_pack, maps, stage / filename)


if __name__ == "__main__":
    main()
