#!/usr/bin/env python3
"""Give staged Open Desktop builds their in-browser identity using the build's GRIT maps."""

import argparse
from pathlib import Path
import re
import struct
import sys

HERE = Path(__file__).resolve().parent
PRODUCT = b"Open Desktop"
CREDITS = {"IDS_ABOUT_VERSION_COPYRIGHT", "IDS_ABOUT_VERSION_COMPANY_NAME",
           "IDS_VERSION_UI_LICENSE", "IDS_ABOUT_TERMS_OF_SERVICE",
           "IDS_SETTINGS_GLIC_INLINE_CUE_MENU_PREVIEW_TEXT"}
# Non-English locales inflect or compound their words for Incognito (for
# example "Inkognitofenster", "シークレット", "navigation privée"), so only
# English locale packs are rewritten mechanically to "Private".
PRIVATE_RULES = (
    (re.compile(r"You['’]ve gone Incognito"), "Private browsing"),
    (re.compile(r"You['’]re Incognito"), "Private"),
    (re.compile(r"Going Incognito"), "Private browsing"),
    (re.compile(r"\b([Aa])n (?=&?[Ii]ncognito\b)"), r"\1 "),
    (re.compile(r"\b(?=[A-Za-z]*&[A-Za-z]*\b)I&?n&?c&?o&?g&?n&?i&?t&?o\b"), "&Private"),
    (re.compile(r"&Incognito\b"), "&Private"),
    (re.compile(r"\bIncognito\b"), "Private"),
    (re.compile(r"\bincognito\b"), "private"),
)


def is_english_pack(path):
    name = path.parent.name[:-6] if path.parent.name.endswith(".lproj") else path.stem
    return (name == "en" or name.startswith(("en-", "en_"))) and not name.startswith(("en-XA", "en_XA"))


def replace_incognito(raw):
    text = raw.decode("utf-8")
    for pattern, replacement in PRIVATE_RULES:
        text = pattern.sub(replacement, text)
    return text.encode("utf-8")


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
    synonyms = set()
    for line in info.splitlines():
        name, number, _ = line.split(",", 2)
        key = int(number)
        if name not in CREDITS and b"Chromium" in reference.get(key, b""):
            names[name] = key
        if "_SYNONYMS_" in name:
            synonyms.add(key)

    paths = sorted((stage / "locales").glob("*.pak")) + sorted(stage.glob("*.lproj/locale.pak"))
    count = 0
    private_count = 0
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
        if is_english_pack(path):
            rewrote = False
            for key, value in list(strings.items()):
                if key in synonyms or b"incognito" not in value.lower().replace(b"&", b""):
                    continue
                updated = replace_incognito(value)
                if b"incognito" in updated.lower().replace(b"&", b""):
                    raise ValueError(f"Unreplaced Incognito text in {path} (id={key})")
                strings[key] = updated
                rewrote = True
                changed = True
            if rewrote:
                private_count += 1
        if changed:
            write_pack(grit, path, pack)
    if not count:
        raise ValueError("No base locale packs found")
    if not private_count:
        raise ValueError("No English locale packs rewritten for Private wording")
    print(f"Branded {count} locales ({private_count} English packs rewritten to Private)")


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
