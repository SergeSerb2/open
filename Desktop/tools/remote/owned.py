"""Select Open's objects and generated resources without linking Chromium."""
from pathlib import Path
import re
import sys

out = Path("out/Open")
desktop = Path(__file__).resolve().parents[1] / "Desktop"
log = Path(sys.argv[1])
extensions = (".c", ".cc", ".cpp", ".m", ".mm")
patched = set()
for patch in (desktop / "patches").glob("[0-9]*-p2-*.patch"):
    for path in re.findall(r"^\+\+\+ b/(\S+)", patch.read_text(), re.M):
        if path.endswith(extensions):
            patched.add(path)
if not patched:
    sys.exit("missing patch inputs")

# GN's source_set aliases include all transitive linkdeps. Selecting the
# individual .o edges retains their generated headers and skips those links.
aliases = set()
for line in (out / "build.ninja").open():
    if line.startswith(("build open/", "build open$:")):
        name = line.split()[1].removesuffix(":").replace("$:", ":")
        if name.startswith(("open/webui/", "open/webui:", "open/agent:", "open/agents:")):
            aliases.add(name)

# C++ objects need the CXX header but do not compile the underlying Rust.
# Request the Rust library edge as well, without adding a link target.
rust_libraries = set()
objects = {}
edge = re.compile(rb"build (\S+\.o): (?:cc|cxx|objc|objcxx) (\S+)")
manifests = [out / "toolchain.ninja"]
with manifests[0].open("rb") as toolchain:
    for line in toolchain:
        if line.startswith(b"subninja "):
            manifests.append(out / line.split(None, 1)[1].strip().decode().replace("$ ", " "))
for manifest in manifests:
    with manifest.open("rb") as stream:
        for line in stream:
            if line.startswith(b"build obj/open/") and b": rust_rlib " in line:
                rust_libraries.add(line.split()[1].decode())
                continue
            match = edge.match(line)
            if not match:
                continue
            src = match[2].decode().removeprefix("../../")
            if src.startswith(("open/", "gen/open/")) or src in patched:
                objects[match[1].decode()] = src

missing = patched - set(objects.values())
for path in sorted(missing):
    print("no Mac compile edge", path, file=sys.stderr)
print(len(patched), "patched sources,", len(objects), "Mac objects,",
      len(rust_libraries), "Rust libraries,", len(aliases), "Open generator and resource targets", file=sys.stderr)
if not aliases or not any(s.startswith("open/") for s in objects.values()) or missing == patched:
    sys.exit("incomplete Mac manifest")
with (log / "source-map").open("w") as inventory:
    for obj, source in sorted(objects.items()):
        print(obj, source, file=inventory)
print(*sorted(aliases | objects.keys() | rust_libraries), sep="\n")
