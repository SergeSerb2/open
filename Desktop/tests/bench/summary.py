"""Summarize only matched rounds in a single immutable run directory."""
import collections
import json
import statistics
import sys
from pathlib import Path


def stats(values):
    q1, median, q3 = statistics.quantiles(values, n=4, method="inclusive")
    return median, q3 - q1


def controls(arms):
    a, b, delay = (arms[key] for key in ("A", "B", "delay"))
    difference = abs(a[0] - b[0])
    shift = delay[0] - (a[0] + b[0]) / 2
    return dict(repeat_ms=round(difference, 3), repeat_ok=difference <= min(a[1], b[1]),
                shift_ms=round(shift, 3), delay_ok=abs(shift - 200) <= 1000 / 60)


def summarize(folder):
    plan = json.loads((folder / "plan.json").read_text())
    rows = collections.defaultdict(list)
    missing = collections.Counter()
    excluded = set()
    for index, job in enumerate(plan["jobs"]):
        file = folder / f"sample-{index:04}.json"
        key = job["browser"], job["arm"]
        if not file.exists():
            missing[key] += 1
            excluded.add(job["round"])
            continue
        record = json.loads(file.read_text())
        if any(record[k] != v for k, v in job.items()):
            raise ValueError(f"Schedule mismatch {file}")
        rows[key].append(record)
        if record["status"] != "VALID" or record["invalid"]:
            excluded.add(job["round"])
    all_rows = [r for group in rows.values() for r in group]
    if not all_rows:
        raise ValueError("No samples")
    states = [r[k] for r in all_rows for k in ("before", "after")]
    states.extend(s for r in all_rows for s in r.get("during", []))
    print(folder, plan["jobs"][0]["metric"], "seed", plan["seed"], "rounds", plan["rounds"],
          "excluded", sorted(excluded))
    for field in ("model", "macOS", "os_build", "commit"):
        print(field, sorted({r[field] for r in all_rows if field in r}))
    for key in ("power", "load", "pressure", "thermal"):
        values = [s[key] for s in states]
        print(key, min(values), "to", max(values))
    kept = [r for r in all_rows if r["round"] not in excluded]
    conditions = {(r["model"], r["os_build"], r["before"]["power"], r.get("commit"),
                   tuple(r.get("os_display", r.get("display", []))),
                   r.get("displayed_score", "").partition("@")[2]) for r in kept}
    if len(conditions) > 1:
        raise ValueError("Incompatible machine, power or suite conditions")
    for browser in {r["browser"] for r in kept}:
        if len({(r["app"], r["version"], r["build"]) for r in kept if r["browser"] == browser}) != 1:
            raise ValueError(f"Different versions of {browser}")
    results = collections.defaultdict(dict)
    enough = plan["rounds"] - len(excluded) >= 5
    for key in sorted(set(rows) | set(missing)):
        browser, arm = key
        group = rows[key]
        valid = [r for r in group if r["round"] not in excluded]
        versions = sorted({r.get("version", "?") for r in group})
        invalid = sum(r["status"] != "VALID" for r in group)
        reasons = collections.Counter(reason for r in group for reason in r["invalid"])
        print(browser, versions, arm, "matched", len(valid), "INVALID", invalid,
              "missing", missing[key], dict(reasons),
              "NOT PUBLISHABLE" if browser == "open" else "UNREVIEWED")
        if not enough:
            continue
        for field in valid[0]["values"]:
            med, spread = stats([r["values"][field] for r in valid])
            print(f"  {field} median {med:.3f} IQR {spread:.3f}")
            if arm != "main":
                results[browser][arm] = med, spread
    for browser, arms in results.items():
        outcome = controls(arms)
        print(browser, outcome)
        if not outcome["repeat_ok"] or not outcome["delay_ok"]:
            enough = False
    return enough


if __name__ == "__main__":
    outcomes = [summarize(Path(name)) for name in sys.argv[1:]]
    sys.exit(0 if outcomes and all(outcomes) else 1)
