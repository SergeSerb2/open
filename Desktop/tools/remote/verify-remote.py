"""Require a fresh remote execution record for each object in the proof."""
import json
from pathlib import Path
import sys

log = Path(sys.argv[1])
expected = set((log / "objects").read_text().splitlines())
if len(expected) != 4:
    sys.exit("expected four different proof objects")
with (log / "siso_metrics.json").open() as metrics:
    for line in metrics:
        step = json.loads(line)
        if step.get("fallback"):
            sys.exit("local fallback in proof")
        for output in step.get("outputs", []):
            obj = output.removeprefix("./").removeprefix("out/Open/")
            if obj not in expected:
                continue
            if not step.get("is_remote") or any(
                step.get(k) for k in ("cached", "is_local", "err")
            ):
                sys.exit(f"no fresh remote execution for {obj}")
            print("remote", obj, step.get("digest"))
            expected.remove(obj)
if expected:
    sys.exit(f"missing remote records for {expected}")
