"""Resource policy for sharing the M5 with another memory-intensive job."""
from pathlib import Path
import os
import re
import shutil
import subprocess
import sys
import time


def free_percent():
    report = subprocess.check_output(["/usr/bin/memory_pressure", "-Q"], text=True)
    match = re.search(r"System-wide memory free percentage:\s*(\d+)%", report)
    if not match:
        raise RuntimeError("could not read memory_pressure -Q")
    return int(match[1])


def link():
    # This runs in the actual solink edge, after all its dependencies.
    while True:
        free = free_percent()
        pressure = int(subprocess.check_output(
            ["/usr/sbin/sysctl", "-n", "kern.memorystatus_vm_pressure_level"]))
        load = os.getloadavg()[0]
        ready = free >= 40 and pressure == 1 and load <= 20
        with open("open-link.log", "a") as log:
            print(time.time(), sys.argv[2], "start" if ready else "wait",
                  "free", free, "pressure", pressure, "load", load, file=log)
        if ready:
            return
        time.sleep(5)


def prepare():
    # GN regenerates the manifests in the private output directory on each
    # prepare. Pool declarations remain for the pinned-graph check. Without
    # bindings every local edge uses the same one-slot Siso semaphore.
    out = Path("out/Open")
    shutil.copyfile(__file__, out / "open-link.py")
    (out / "open-link.log").write_text("")
    # A blank line would end the rule before its remaining bindings.
    binding = re.compile(rb"(?m)^[ \t]+pool[ \t]*=[ \t]*([^\n]+)\n")
    pools = {b"console", b"build_toolchain_action_pool",
             b"build_toolchain_apple_bundle_pool", b"build_toolchain_link_pool"}
    changed = links = 0
    for path in out.rglob("*.ninja"):
        if path.is_symlink():
            raise RuntimeError(f"unexpected manifest symlink {path}")
        data = path.read_bytes()
        if b"pool" not in data and path != out / "toolchain.ninja":
            continue
        for name in binding.findall(data):
            if name.strip() not in pools:
                raise RuntimeError(f"unexpected pool in {path}: {name!r}")
        updated = binding.sub(b"", data)
        if path == out / "toolchain.ninja":
            prefix = b"rule solink\n  command = "
            if updated.count(prefix) != 1:
                raise RuntimeError("missing Mac solink rule")
            updated = updated.replace(prefix, prefix +
                b'/opt/homebrew/bin/python3 open-link.py link "${label_name}" && ')
            links += 1
        if path == out / "build.ninja":
            # A mid-build GN regeneration could restore independent pools.
            updated, count = re.subn(rb"(?m)^rule gn\n  command = .*",
                                     b"rule gn\n  command = echo Rerun-prepare && exit 1", updated)
            if count != 1:
                raise RuntimeError("missing GN rule")
        if updated != data:
            tmp = path.with_suffix(".open-tmp")
            tmp.write_bytes(updated)
            tmp.replace(path)
            changed += 1
    if not changed or links != 1:
        raise RuntimeError("incomplete shared M5 graph")
    subprocess.run(["third_party/ninja/ninja", "-C", out, "-t", "rules"],
                   stdout=subprocess.DEVNULL, check=True)
    print("shared M5 manifests", changed, "local slots 1 + scanner 1")


if __name__ == "__main__":
    if sys.argv[1] == "link":
        link()
    elif sys.argv[1] == "prepare":
        prepare()
    else:
        print(free_percent())
