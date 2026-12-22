#!/usr/bin/env python3
"""Layer a Desktop WebUI change onto the WebUI sources of an existing build.

An existing build was compiled from particular WebUI sources and Mojo
bindings. Copying a newer Desktop/webui wholesale into its resources.pak can
call Mojo methods that its browser code does not have. This script instead
starts from the exact sources that the build preprocessed
(<out>/gen/open/webui/preprocessed) and three-way merges only the change
between two Desktop/webui trees into them (git merge-file; any conflict
fails). It then typechecks and emits the whole module graph with tsrs using
the build's own tsconfig_build_ts.json (real generated Mojo bindings and
Chromium WebUI typings), and writes each changed resource under its
resource_path. JS is minified with the build's own minify_js.py (Terser).
Every unchanged module must come out byte-identical to the build's
tsc and minified output, which proves the toolchain matches.

Export the two trees from a Git checkout, for example:
  git archive e1f7a5a8^ Desktop/webui | tar xf - -C before
  git archive e1f7a5a8 Desktop/webui | tar xf - -C after

usage: stage-webui.py --out-dir CHROMIUM_OUT --before DIR --after DIR
                      --tsrs PATH --dest DIR
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

# Mirrors the copy rules in Desktop/tools/apply-p2.sh.
SIDEBAR_MODULES = {"sidebar", "calendar", "cloths", "media", "model", "render", "reveal", "favicon", "folder-icon",
                   "space-pager", "drag-layout", "drag"}
SIDEBAR_ROOT = {"page.html", "page.ts", "page.css", "panels.html", "panels.css",
                "panels.ts", "overlay.html", "overlay.ts", "sidebar.html",
                "sidebar.css", "tokens.css", "mark.png"}


def resource_source(repo_path):
    """Return the preprocessed path of a Desktop/webui file, or None."""
    rel = repo_path.removeprefix("Desktop/webui/")
    parts = rel.split("/")
    if parts[0] == "sidebar" and len(parts) == 2:
        name = parts[1]
        if name.endswith(".ts") and name[:-3] in SIDEBAR_MODULES:
            return "sidebar/" + name
        return name if name in SIDEBAR_ROOT else None
    if parts[0] in {"lift", "overlays", "welcome"} and Path(rel).suffix in {".ts", ".css", ".html", ".jpg"}:
        return rel
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out-dir", type=Path, required=True)
    parser.add_argument("--before", type=Path, required=True)
    parser.add_argument("--after", type=Path, required=True)
    parser.add_argument("--tsrs", type=Path, required=True)
    parser.add_argument("--dest", type=Path, required=True)
    args = parser.parse_args()
    if args.dest.exists():
        sys.exit(f"{args.dest} already exists")
    webui = (args.out_dir / "gen/open/webui").resolve(strict=True)
    work = args.dest / "work"
    tree = work / "preprocessed"
    shutil.copytree(webui / "preprocessed", tree, ignore=shutil.ignore_patterns("._*"))

    changed = []
    before, after = args.before / "Desktop/webui", args.after / "Desktop/webui"
    names = {p.relative_to(root).as_posix() for root in (before, after)
             for p in root.rglob("*") if p.is_file()}
    for rel in sorted(names):
        old, new = before / rel, after / rel
        if old.is_file() and new.is_file() and old.read_bytes() == new.read_bytes():
            continue
        target = resource_source("Desktop/webui/" + rel)
        if target is None:
            print(f"skip {rel}: not a source of the open_desktop WebUI build")
            continue
        if not (old.is_file() and new.is_file()):
            sys.exit(f"{rel} was added or removed; this needs a browser build")
        # Merge in place: ours = build source, base = before, theirs = after.
        subprocess.run(["git", "merge-file", "-q", str(tree / target), str(old), str(new)],
                       check=True)
        changed.append(target)
        print(f"merged {rel} -> {target}")
    if not changed:
        sys.exit("The change touches no WebUI resource")

    # Reuse the build's tsconfig with every relative path made absolute.
    config = json.loads((webui / "tsconfig_build_ts.json").read_text())
    absolute = lambda p: os.path.normpath(webui / p)
    options = config["compilerOptions"]
    config["extends"] = absolute(config["extends"])
    options["paths"] = {k: [absolute(v) for v in vs] for k, vs in options["paths"].items()}
    config["files"] = [f if f.startswith("preprocessed/") else absolute(f)
                       for f in config["files"]]
    options["rootDir"] = "preprocessed"
    options["outDir"] = "tsc"
    options["noEmitOnError"] = True
    # Referenced projects are already built; their declarations resolve via paths.
    config.pop("references", None)
    (work / "tsconfig.json").write_text(json.dumps(config, indent=1))
    # Like <out>/package.json: NodeNext emits ES modules only under "type": "module".
    shutil.copyfile(args.out_dir / "package.json", work / "package.json")
    subprocess.run([str(args.tsrs), "-p", str(work / "tsconfig.json")], check=True)

    # Minify with the build's own Terser step, then prove that the toolchain
    # reproduces every unchanged module byte for byte.
    modules = sorted(p.relative_to(work / "tsc").as_posix() for p in (work / "tsc").rglob("*.js"))
    src = (args.out_dir / "../..").resolve()
    for module in modules:  # minify_js.js writes into existing folders only
        (work / "minified" / module).parent.mkdir(parents=True, exist_ok=True)
    subprocess.run([sys.executable, str(src / "ui/webui/resources/tools/minify_js.py"),
                    "--in_folder", str(work / "tsc"), "--out_folder", str(work / "minified"),
                    "--out_manifest", str(work / "minified.json"), "--in_files", *modules],
                   check=True)
    edited = {t[:-3] + ".js" for t in changed if t.endswith(".ts")}
    for stage in ("tsc", "minified"):
        same = [m for m in modules if m not in edited
                and (work / stage / m).read_bytes() == (webui / stage / m).read_bytes()]
        if len(same) != len(modules) - len(edited) or not same:
            sys.exit(f"{stage} output of unchanged modules differs from the build")
        print(f"{stage}: {len(same)} unchanged modules match the build byte for byte")

    for target in changed:
        if target.endswith(".ts"):
            source, resource = work / "minified" / (target[:-3] + ".js"), target[:-3] + ".js"
        else:
            source, resource = tree / target, target
        dest = args.dest / "resources" / resource
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, dest)
        print(f"resource {resource} {dest.stat().st_size} bytes")


if __name__ == "__main__":
    main()
